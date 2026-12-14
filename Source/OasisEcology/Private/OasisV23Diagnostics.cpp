#include "OasisEcologyActor.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "OasisVegetationCoverage.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Math/RandomStream.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "UObject/Class.h"
#include <algorithm>

namespace OasisV23Diagnostics
{
    using namespace OasisVegetationCoverage;
    constexpr int32 NoHabitat = OasisHabitatCount;
    constexpr int32 AllHabitats = OasisHabitatCount + 1;
    constexpr int32 MaxHopkinsSamples = 256;
    const TCHAR* const Habitats[] = { TEXT("Wetland"), TEXT("MoistTransition"), TEXT("OasisCore"),
        TEXT("SalineTransition"), TEXT("AridFringe"), TEXT("None"), TEXT("All") };
    const TCHAR* const LayerNames[] = { TEXT("Canopy"), TEXT("Shrub"), TEXT("Ground"), TEXT("Total") };
    const FColor WaterColor(16, 41, 72), LandColor(28, 25, 22), MissingColor(90, 90, 90);
    const FColor LayerColors[] = { FColor(66, 198, 111), FColor(236, 159, 63), FColor(100, 198, 242), FColor(239, 235, 106) };

    FString Quote(FString Value)
    {
        Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
        Value.ReplaceInline(TEXT("\r"), TEXT(" "));
        Value.ReplaceInline(TEXT("\n"), TEXT(" "));
        return FString::Printf(TEXT("\"%s\""), *Value);
    }

    FString Number(double Value) { return FString::Printf(TEXT("%.9g"), Value); }
    FString Ratio(double Numerator, double Denominator) { return Denominator > 0. ? Number(Numerator / Denominator) : FString(); }
    FString Count(bool bAvailable, int32 Value) { return bAvailable ? FString::FromInt(Value) : FString(); }

    class FCsv
    {
    public:
        FCsv(const FString& Dir, const TCHAR* Name, const TCHAR* Header)
            : File(IFileManager::Get().CreateFileWriter(*FPaths::Combine(Dir, Name))), Buffer(Header) {}

        explicit operator bool() const { return File.IsValid(); }
        void Add(const FString& Row)
        {
            Buffer += Row;
            if (Buffer.Len() >= 65536) Flush();
        }
        bool Finish()
        {
            if (!File) return false;
            Flush();
            const bool bOk = File->Close() && !File->IsError();
            File.Reset();
            return bOk;
        }

    private:
        void Flush()
        {
            if (File && Buffer.Len())
            {
                const FTCHARToUTF8 UTF8(*Buffer);
                File->Serialize(const_cast<ANSICHAR*>(UTF8.Get()), UTF8.Length());
            }
            Buffer.Reset();
        }
        TUniquePtr<FArchive> File;
        FString Buffer;
    };

    // Balanced deterministic XY tree. Query can exclude the observed point itself for Hopkins.
    class FNearest
    {
    public:
        void Build(const TArray<FVector2D>& In)
        {
            Entries.Reset(In.Num());
            for (int32 I = 0; I < In.Num(); ++I) Entries.Add(FEntry{In[I], I});
            Partition(0, Entries.Num(), 0);
        }
        double DistanceSquared(const FVector2D& P, int32 Ignore = INDEX_NONE) const
        {
            double Best = TNumericLimits<double>::Max();
            Visit(P, Ignore, 0, Entries.Num(), 0, Best);
            return Best;
        }
    private:
        struct FEntry { FVector2D P; int32 Id; };
        TArray<FEntry> Entries;
        static float Coord(const FVector2D& P, int32 Axis) { return Axis ? P.Y : P.X; }
        void Partition(int32 First, int32 Last, int32 Axis)
        {
            if (Last - First <= 1) return;
            const int32 Mid = (First + Last) / 2;
            FEntry* Data = Entries.GetData();
            std::nth_element(Data + First, Data + Mid, Data + Last, [Axis](const FEntry& A, const FEntry& B)
            {
                const float CA = Coord(A.P, Axis), CB = Coord(B.P, Axis);
                return CA == CB ? A.Id < B.Id : CA < CB;
            });
            Partition(First, Mid, 1 - Axis);
            Partition(Mid + 1, Last, 1 - Axis);
        }
        void Visit(const FVector2D& P, int32 Ignore, int32 First, int32 Last, int32 Axis, double& Best) const
        {
            if (First >= Last) return;
            const int32 Mid = (First + Last) / 2;
            const FEntry& E = Entries[Mid];
            if (E.Id != Ignore)
            {
                const double DX = double(P.X) - E.P.X, DY = double(P.Y) - E.P.Y;
                Best = FMath::Min(Best, DX * DX + DY * DY);
            }
            const double Delta = double(Coord(P, Axis)) - Coord(E.P, Axis);
            if (Delta <= 0.) Visit(P, Ignore, First, Mid, 1 - Axis, Best);
            else Visit(P, Ignore, Mid + 1, Last, 1 - Axis, Best);
            if (Delta * Delta >= Best) return;
            if (Delta <= 0.) Visit(P, Ignore, Mid + 1, Last, 1 - Axis, Best);
            else Visit(P, Ignore, First, Mid, 1 - Axis, Best);
        }
    };

    struct FPopulation
    {
        TArray<FVector2D> Points;
        TSet<int32> Origins;
        FNearest Nearest;
        int32 InstanceCount = 0, WaterHits = 0, DisallowedWaterHits = 0, OutsideLand = 0;
        uint32 Habitats = 0;
    };

    struct FHabitatCoverage
    {
        int32 LandPixels = 0, ProjectedPixels = 0, OriginPixels = 0;
        double LandArea = 0., ProjectedArea = 0.;
    };

    int32 HabitatAt(const FOasisEcologyCache& C, int32 Cell)
    {
        return C.Habitat.Cells.IsValidIndex(Cell) ? FMath::Min(int32(C.Habitat.Cells[Cell].Primary), NoHabitat) : NoHabitat;
    }

    bool SavePNG(const FString& Dir, const FString& Name, int32 W, int32 H, const TArray<FColor>& Pixels)
    {
        TArray<uint8> Bytes;
        FImageUtils::CompressImageArray(W, H, Pixels, Bytes);
        return Bytes.Num() && FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Dir, Name));
    }

    FColor Heat(float V, bool bSigned)
    {
        if (bSigned)
        {
            const FColor Endpoint = V < 0.f ? FColor(84, 163, 255) : FColor(252, 115, 50);
            return FMath::Lerp(FLinearColor(LandColor), FLinearColor(Endpoint), FMath::Clamp(FMath::Abs(V), 0.f, 1.f)).ToFColor(true);
        }
        return FMath::Lerp(FLinearColor(FColor(35, 27, 70)), FLinearColor(FColor(255, 215, 86)), FMath::Clamp(V, 0.f, 1.f)).ToFColor(true);
    }

    bool FieldPNG(const FString& Dir, const FString& Name, const FOasisTerrainData& T, const TArray<float>& Values,
        bool bSigned = false, float Min = 0.f, float Max = 1.f, const TArray<float>* Difference = nullptr, bool bInvert = false)
    {
        const int32 W = FMath::Min(T.Width, 1024), H = FMath::Min(T.Height, 1024);
        const int32 N = T.ValidMask.Num();
        const bool bAvailable = Values.Num() == N && (!Difference || Difference->Num() == N);
        TArray<FColor> Pixels;
        Pixels.Init(FColor::Black, W * H);
        for (int32 Y = 0; Y < H; ++Y)
            for (int32 X = 0; X < W; ++X)
            {
                const int32 I = FMath::RoundToInt(double(H - 1 - Y) * (T.Height - 1) / (H - 1)) * T.Width
                    + FMath::RoundToInt(double(X) * (T.Width - 1) / (W - 1));
                if (!T.ValidMask[I]) continue;
                FColor& Color = Pixels[Y * W + X];
                if (T.WaterMask[I]) { Color = WaterColor; continue; }
                if (!bAvailable || !FMath::IsFinite(Values[I])) { Color = MissingColor; continue; }
                float V = Values[I];
                if (Difference) V -= (*Difference)[I];
                if (bInvert) V = 1.f - V;
                Color = FMath::IsFinite(V) ? Heat((V - Min) / (Max - Min), bSigned) : MissingColor;
            }
        return SavePNG(Dir, Name, W, H, Pixels);
    }

    template <typename FMask>
    bool ProjectionPNG(const FString& Dir, const FString& Name, const FGrid& G, bool bAvailable, int32 Layer, FMask IsCovered)
    {
        TArray<FColor> Pixels;
        Pixels.Init(FColor::Black, G.Width * G.Height);
        for (int32 I = 0; I < G.Surface.Num(); ++I)
        {
            FColor& Color = Pixels[(G.Height - 1 - I / G.Width) * G.Width + I % G.Width];
            if (G.Surface[I] == OasisVegetationCoverage::Water) Color = WaterColor;
            else if (G.Surface[I] == Land) Color = !bAvailable ? MissingColor : IsCovered(I) ? LayerColors[Layer] : LandColor;
        }
        return SavePNG(Dir, Name, G.Width, G.Height, Pixels);
    }

    template <typename FMask>
    void WriteCoverage(FCsv& File, const FString& Prefix, const FGrid& G, const TArray<uint8>& Habitat,
        const FPopulation& Pop, bool bInstances, bool bEnabled, FMask IsCovered)
    {
        FHabitatCoverage Metrics[AllHabitats + 1];
        for (int32 I = 0; I < G.Surface.Num(); ++I)
        {
            if (G.Surface[I] != Land) continue;
            FHabitatCoverage& M = Metrics[Habitat[I]];
            const double Area = G.AreaCm2(I) / 10000.;
            ++M.LandPixels;
            M.LandArea += Area;
            if (IsCovered(I)) { ++M.ProjectedPixels; M.ProjectedArea += Area; }
        }
        for (int32 I : Pop.Origins) ++Metrics[Habitat[I]].OriginPixels;
        FHabitatCoverage& All = Metrics[AllHabitats];
        for (int32 H = 0; H < AllHabitats; ++H)
        {
            All.LandPixels += Metrics[H].LandPixels;
            All.LandArea += Metrics[H].LandArea;
            All.ProjectedPixels += Metrics[H].ProjectedPixels;
            All.ProjectedArea += Metrics[H].ProjectedArea;
            All.OriginPixels += Metrics[H].OriginPixels;
        }
        const bool bMeasured = bInstances && bEnabled;
        for (int32 H = 0; H <= AllHabitats; ++H)
        {
            const FHabitatCoverage& M = Metrics[H];
            File.Add(FString::Printf(TEXT("%s,%s,%d,%d,%s,%s,%s,%s,%s,%s\n"), *Prefix, Habitats[H], int32(bEnabled),
                M.LandPixels, *Count(bMeasured, M.ProjectedPixels), *Number(M.LandArea),
                bMeasured ? *Number(M.ProjectedArea) : TEXT(""), bMeasured ? *Ratio(M.ProjectedArea, M.LandArea) : TEXT(""),
                *Count(bInstances, M.OriginPixels), bInstances ? *Ratio(M.OriginPixels, M.LandPixels) : TEXT("")));
        }
    }

    template <typename FMask>
    int32 WritePatches(FCsv& File, const FString& Prefix, const FGrid& G, FMask IsCovered)
    {
        TBitArray<> Visited(false, G.Surface.Num());
        TArray<int32> Queue;
        int32 Patch = 0;
        for (int32 I = 0; I < G.Surface.Num(); ++I)
        {
            if (Visited[I] || !IsCovered(I)) continue;
            Queue.Reset();
            Queue.Add(I);
            Visited[I] = true;
            double Area = 0., Perimeter = 0.;
            for (int32 J = 0; J < Queue.Num(); ++J)
            {
                const int32 Cell = Queue[J], X = Cell % G.Width, Y = Cell / G.Width;
                const float Width = G.CellWidth(X), Height = G.CellHeight(Y);
                Area += double(Width) * Height;
                const int32 Neighbors[] = {X ? Cell - 1 : INDEX_NONE, X + 1 < G.Width ? Cell + 1 : INDEX_NONE,
                    Y ? Cell - G.Width : INDEX_NONE, Y + 1 < G.Height ? Cell + G.Width : INDEX_NONE};
                for (int32 K = 0; K < 4; ++K)
                {
                    const int32 N = Neighbors[K];
                    if (N == INDEX_NONE || !IsCovered(N)) Perimeter += K < 2 ? Height : Width;
                    else if (!Visited[N]) { Visited[N] = true; Queue.Add(N); }
                }
            }
            const double Compactness = Perimeter > 0. ? 4. * PI * Area / (Perimeter * Perimeter) : 0.;
            File.Add(FString::Printf(TEXT("%s,%d,%d,%.9g,%.9g,%.9g\n"), *Prefix, Patch++, Queue.Num(), Area / 10000., Perimeter / 100., Compactness));
        }
        return Patch;
    }

    struct FLandSampler
    {
        explicit FLandSampler(const FGrid& In) : G(In)
        {
            for (int32 I = 0; I < G.Surface.Num(); ++I)
                if (G.Surface[I] == Land)
                {
                    Pixels.Add(I);
                    Areas.Add((Areas.Num() ? Areas.Last() : 0.) + G.AreaCm2(I));
                }
        }
        const FGrid& G;
        TArray<int32> Pixels;
        TArray<double> Areas;
        FVector2D Draw(FRandomStream& Random) const
        {
            const double Target = Random.GetFraction() * Areas.Last();
            int32 First = 0, Last = Areas.Num() - 1;
            while (First < Last)
            {
                const int32 Mid = (First + Last) / 2;
                if (Target < Areas[Mid]) Last = Mid;
                else First = Mid + 1;
            }
            const int32 I = Pixels[First], X = I % G.Width, Y = I / G.Width;
            const float UX = Random.GetFraction(), UY = Random.GetFraction();
            return G.Min + FVector2D(X * G.CellSize + UX * G.CellWidth(X), Y * G.CellSize + UY * G.CellHeight(Y));
        }
    };

    void Hopkins(const FPopulation& Pop, const FLandSampler& Domain, int32 Seed, int32& Samples, double& RandomD2, double& ObservedD2)
    {
        Samples = 0;
        RandomD2 = ObservedD2 = 0.;
        if (Pop.Points.Num() < 2 || !Domain.Pixels.Num()) return;
        Samples = FMath::Min(MaxHopkinsSamples, Pop.Points.Num());
        FRandomStream Random(static_cast<int32>(uint32(Seed) ^ 0x22b398f5u));
        TArray<int32> Order;
        Order.Reserve(Pop.Points.Num());
        for (int32 I = 0; I < Pop.Points.Num(); ++I) Order.Add(I);
        for (int32 I = 0; I < Samples; ++I)
        {
            Order.Swap(I, Random.RandRange(I, Order.Num() - 1));
            const int32 Id = Order[I];
            RandomD2 += Pop.Nearest.DistanceSquared(Domain.Draw(Random));
            ObservedD2 += Pop.Nearest.DistanceSquared(Pop.Points[Id], Id);
        }
    }

    template <typename FMask>
    void WriteScope(FCsv& Coverage, FCsv& Patches, FCsv& Spatial, const FString& Scope,
        const FGrid& G, const TArray<uint8>& Habitat, const FLandSampler& Domain, const FPopulation& Pop,
        bool bInstances, bool bEnabled, int32 Seed, FMask IsCovered)
    {
        WriteCoverage(Coverage, Scope, G, Habitat, Pop, bInstances, bEnabled, IsCovered);
        const bool bProjected = bInstances && bEnabled;
        const int32 PatchCount = bProjected ? WritePatches(Patches, Scope, G, IsCovered) : 0;
        int32 SampleCount;
        double RandomD2, ObservedD2;
        Hopkins(Pop, Domain, Seed, SampleCount, RandomD2, ObservedD2);
        Spatial.Add(FString::Printf(TEXT("%s,%s,%s,%s,%s,%s,%s,%s\n"), *Scope, *Count(bProjected, PatchCount),
            *Count(bInstances, Pop.Points.Num()), *Count(bInstances, SampleCount), SampleCount ? *Number(RandomD2) : TEXT(""),
            SampleCount ? *Number(ObservedD2) : TEXT(""), *Ratio(RandomD2, ObservedD2), *Ratio(RandomD2, RandomD2 + ObservedD2)));
    }

    void WritePairs(FCsv& File, const FGrid& G, const TArray<FPopulation>& Species, const TArray<FString>& Names,
        const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV23Settings& Settings, bool bInstances)
    {
        for (int32 A = 0; A < Species.Num(); ++A)
            for (int32 B = A + 1; B < Species.Num(); ++B)
            {
                const FPopulation& X = Species[A];
                const FPopulation& Y = Species[B];
                double AB = 0., BA = 0., Intersect = 0., Union = 0.;
                int32 CommonHabitats = 0, OriginOverlap = 0, ProjectedOverlap = 0;
                const bool bNearest = X.Points.Num() && Y.Points.Num();
                if (bNearest)
                {
                    for (const FVector2D& P : X.Points) AB += FMath::Sqrt(Y.Nearest.DistanceSquared(P));
                    for (const FVector2D& P : Y.Points) BA += FMath::Sqrt(X.Nearest.DistanceSquared(P));
                }
                for (int32 H = 0; H < AllHabitats; ++H) CommonHabitats += int32(((X.Habitats & Y.Habitats) >> H) & 1u);
                for (int32 I : X.Origins) OriginOverlap += int32(Y.Origins.Contains(I));
                const bool bProjected = bInstances && IsLayerEnabled(Settings, OasisV23::Layer(Profiles[A]))
                    && IsLayerEnabled(Settings, OasisV23::Layer(Profiles[B]));
                if (bProjected)
                    for (int32 I = 0; I < G.Surface.Num(); ++I)
                    {
                        if (G.Species[A][I] || G.Species[B][I]) Union += G.AreaCm2(I);
                        if (G.Species[A][I] && G.Species[B][I]) { Intersect += G.AreaCm2(I); ++ProjectedOverlap; }
                    }
                File.Add(FString::Printf(TEXT("%d,%s,%d,%s,%s,%s,%s,%s,%s,%s,%s\n"), A, *Names[A], B, *Names[B],
                    bNearest ? *Ratio(AB, X.Points.Num()) : TEXT(""), bNearest ? *Ratio(BA, Y.Points.Num()) : TEXT(""),
                    *Count(bInstances, CommonHabitats), *Count(bInstances, OriginOverlap), *Count(bProjected, ProjectedOverlap),
                    bProjected ? *Number(Intersect / 10000.) : TEXT(""), *Ratio(Intersect, Union)));
            }
    }

    void AddConfig(FCsv& File, const FString& Key, const FString& Value)
    {
        File.Add(Quote(Key) + TEXT(",") + Quote(Value) + TEXT("\n"));
    }

    template <typename T>
    void AddStruct(FCsv& File, const FString& Key, const T& Value)
    {
        FString Text;
        T::StaticStruct()->ExportText(Text, &Value, nullptr, nullptr, 0, nullptr);
        AddConfig(File, Key, Text);
    }

    void WriteConfig(FCsv& File, const FOasisEcologyCache& C, const FOasisV23Settings& Settings,
        const FGrid& G, int32 Seed, bool bInstances, int32 HISMComponents)
    {
        AddConfig(File, TEXT("schema"), TEXT("OasisEcologyV23"));
        AddConfig(File, TEXT("data_stage"), bInstances ? TEXT("instances") : C.V23.bPointsReady ? TEXT("classification_only") : TEXT("fields_only"));
        AddConfig(File, TEXT("point_classification_available"), FString::FromInt(int32(C.V23.bPointsReady)));
        AddConfig(File, TEXT("hism_instances_available"), FString::FromInt(int32(bInstances)));
        AddConfig(File, TEXT("hism_component_count"), Count(bInstances, HISMComponents));
        AddConfig(File, TEXT("seed"), FString::FromInt(Seed));
        AddConfig(File, TEXT("sample_spacing_cm"), Number(C.BuiltSampleSpacing));
        AddConfig(File, TEXT("max_terrain_cells"), FString::FromInt(C.BuiltMaxTerrainCells));
        AddConfig(File, TEXT("terrain_width"), FString::FromInt(C.Terrain.Width));
        AddConfig(File, TEXT("terrain_height"), FString::FromInt(C.Terrain.Height));
        AddConfig(File, TEXT("terrain_cell_size_cm"), Number(C.Terrain.CellSize));
        AddConfig(File, TEXT("projection_grid_requested_cm"), Number(Settings.CoverageGridResolution));
        AddConfig(File, TEXT("projection_grid_effective_cm"), Number(G.CellSize));
        AddConfig(File, TEXT("projection_grid_width"), FString::FromInt(G.Width));
        AddConfig(File, TEXT("projection_grid_height"), FString::FromInt(G.Height));
        AddConfig(File, TEXT("projection_grid_min_x_cm"), Number(G.Min.X));
        AddConfig(File, TEXT("projection_grid_min_y_cm"), Number(G.Min.Y));
        AddConfig(File, TEXT("projection_grid_extent_x_cm"), Number(G.Extent.X));
        AddConfig(File, TEXT("projection_grid_extent_y_cm"), Number(G.Extent.Y));
        AddConfig(File, TEXT("projection_method"), TEXT("XY pixel-center union of disks at actual instance transforms, radius=profile cm*max(abs(scale_x),abs(scale_y)); clipped to valid nonwater terrain and permanent-water geometry; FVC=covered area / valid land area (edge pixels use clipped area); total union of enabled layers"));
        AddConfig(File, TEXT("occupancy_method"), TEXT("Unique land pixels containing valid final instance XY origins / valid land pixel count; independent of radius and layer projection switches; permanent-water origins excluded"));
        AddConfig(File, TEXT("habitat_method"), TEXT("Cached primary habitat of nearest terrain sample to each valid land pixel center; None is unclassified; All is the full valid land domain"));
        AddConfig(File, TEXT("patch_method"), TEXT("Four-connected projected pixels per species/layer/total; perimeter is exposed pixel edge length including holes and map boundaries; compactness=4*pi*area/perimeter^2"));
        AddConfig(File, TEXT("hopkins_method"), TEXT("Squared planar nearest distances from equal samples: uniform valid-land area random points to observed instances vs observed points sampled without replacement to other observed instances; up to 256 each, deterministic seeded sampling; hopkins_ratio=random_d2/observed_d2 (approximately 1 for random, greater for clustering); hopkins_index=random_d2/(random_d2+observed_d2) (approximately .5 for random); undefined is blank"));
        AddConfig(File, TEXT("interaction_method"), TEXT("Mean directed XY nearest-neighbor distances on valid-land origins; shared habitat/origin-pixel counts and realized disk overlap and area Jaccard"));
        AddConfig(File, TEXT("species_field_mean_method"), TEXT("Arithmetic mean of finite cached field values over valid nonwater terrain samples (including zero); candidate ratios use point counts, not projection area"));
        AddConfig(File, TEXT("field_checksum_method"), TEXT("CRC32 of each full raw float32 array in cache row-major order, native byte order; missing fields have zero cells and a blank checksum"));
        AddConfig(File, TEXT("png_legend"), TEXT("North/up is positive world Y; black=invalid, #102948=water, #5a5a5a=unavailable/disabled; nonsigned linear color interpolation #231b46 (low) to #ffd756 (high) on [0,1], except PatchArea uses [0,configured maximum area]; signed #54a3ff negative, #1c1916 zero, #fc7332 positive, magnitude clipped to one; FVC land #1c1916/uncovered, canopy #42c66f, shrub #ec9f3f, ground #64c6f2, total #efeb6a covered"));
        AddConfig(File, TEXT("png_kernel_influence"), TEXT("Raw composed kernel multiplier minus one"));
        AddConfig(File, TEXT("png_interaction"), TEXT("KernelCoverage minus Coverage (after optional normalization)"));
        AddConfig(File, TEXT("png_exclusion"), TEXT("One minus environmental eligibility on valid nonwater terrain"));
        AddConfig(File, TEXT("png_level"), TEXT("Accepted point mask per classified plant layer on the terrain grid (not physical FVC)"));
        AddStruct(File, TEXT("v23_settings"), Settings);
        AddStruct(File, TEXT("environment_settings"), C.BuiltEnvironmentSettings);
        AddStruct(File, TEXT("habitat_settings"), C.BuiltHabitatSettings);
        AddStruct(File, TEXT("influence_settings"), C.BuiltInfluenceSettings);
        AddStruct(File, TEXT("cluster_settings"), C.BuiltClusterSettings);
        for (int32 I = 0; I < C.Environment.WaterShapes.Num(); ++I)
        {
            const FOasisWaterShape& Shape = C.Environment.WaterShapes[I];
            const FString Key = FString::Printf(TEXT("water_shape_%d"), I);
            AddConfig(File, Key, FString::Printf(TEXT("type=%d;radius_cm=%.9g;closed=%d;seasonal=%d"),
                int32(Shape.Type), Shape.Radius, int32(Shape.bClosed), int32(Shape.bSeasonal)));
            for (int32 J = 0; J < Shape.Points.Num(); ++J)
            {
                const FVector& P = Shape.Points[J];
                AddConfig(File, Key + FString::Printf(TEXT("_point_%d_xyz_cm"), J), FString::Printf(TEXT("%.9g;%.9g;%.9g"), P.X, P.Y, P.Z));
            }
        }
        for (int32 S = 0; S < C.BuiltProfiles.Num(); ++S)
        {
            FOasisSpeciesProfile Profile = C.BuiltProfiles[S];
            for (int32 J = 0; J < Profile.MeshVariants.Num(); ++J)
            {
                const UStaticMesh* Mesh = Profile.MeshVariants[J];
                AddConfig(File, FString::Printf(TEXT("species_%d_mesh_%d"), S, J), IsValid(Mesh) ? Mesh->GetName() : TEXT("None"));
            }
            Profile.MeshVariants.Reset();
            // Capture the effective keys of external curves without exporting their object identity.
            FRuntimeFloatCurve* Curves[] = { &Profile.V23.MoistureResponse, &Profile.V23.SalinityResponse,
                &Profile.V23.GroundwaterResponse, &Profile.V23.InfluenceResponse, &Profile.V23.SlopeResponse,
                &Profile.V23.FlowResponse, &Profile.V23.HabitatResponse, &Profile.V23.WaterDistanceResponse,
                &Profile.V23.PatchMoistureResponse, &Profile.V23.PatchSalinityResponse, &Profile.V23.PatchGroundwaterResponse };
            for (FRuntimeFloatCurve* Curve : Curves)
                if (const FRichCurve* Rich = Curve->GetRichCurveConst())
                {
                    if (Rich != &Curve->EditorCurveData) Curve->EditorCurveData = *Rich;
                    Curve->ExternalCurve = nullptr;
                }
            AddStruct(File, FString::Printf(TEXT("species_%d_profile"), S), Profile);
        }
    }

    void AddChecksum(FCsv& File, const FString& Scope, const TCHAR* Name, const TArray<float>& Field)
    {
        const FString CRC = Field.Num() ? FString::Printf(TEXT("%08x"), FCrc::MemCrc32(Field.GetData(), Field.Num() * sizeof(float))) : FString();
        File.Add(FString::Printf(TEXT("%s,%s,%d,%s\n"), *Scope, Name, Field.Num(), *CRC));
    }

    FString FieldMean(const FOasisTerrainData& T, const TArray<float>& Field)
    {
        if (Field.Num() != T.ValidMask.Num()) return FString();
        double Sum = 0.;
        int32 N = 0;
        for (int32 I = 0; I < Field.Num(); ++I)
            if (T.ValidMask[I] && !T.WaterMask[I] && FMath::IsFinite(Field[I])) { Sum += Field[I]; ++N; }
        return Ratio(Sum, N);
    }
}

bool AOasisEcologyActor::ExportV23Diagnostics()
{
    using namespace OasisV23Diagnostics;
    if (!V23Settings.bEnabled || !IsSpeciesCacheCurrent() || !Cache.IsValid())
    {
        Report(TEXT("V2.3 diagnostics require current V2.3 fields; rebuild after changing settings or the seed."));
        return false;
    }
    const FOasisEcologyCache& C = *Cache;
    const FOasisTerrainData& T = C.Terrain;
    const int32 N = T.ValidMask.Num(), SpeciesCount = C.BuiltProfiles.Num();
    const FOasisV23Result& V = C.V23;
    const bool bPoints = V.bPointsReady;
    const bool bInstances = bPoints && C.bInstancesMatchFields;
    if (T.Width < 2 || T.Height < 2 || int64(T.Width) * T.Height != N || T.WaterMask.Num() != N
        || C.Habitat.Cells.Num() != N || V.Species.Num() != SpeciesCount)
    {
        Report(TEXT("V2.3 diagnostics found incomplete cached terrain, habitat or species fields."));
        return false;
    }
    int32 HISMComponents = 0;
    if (bInstances)
    {
        int64 HISMCount = 0;
        for (const UHierarchicalInstancedStaticMeshComponent* Component : GeneratedComponents)
            if (IsValid(Component) && Component->GetOwner() == this)
            {
                HISMCount += Component->GetInstanceCount();
                ++HISMComponents;
            }
        if (HISMCount != Instances.Num())
        {
            Report(TEXT("V2.3 diagnostics found mismatched HISM and instance records; run Generate Vegetation again."));
            return false;
        }
        for (const FOasisInstanceData& I : Instances)
            if (!C.BuiltProfiles.IsValidIndex(I.SpeciesId) || I.Location.ContainsNaN() || I.Rotation.ContainsNaN() || I.Scale.ContainsNaN())
            {
                Report(TEXT("V2.3 diagnostics found an invalid instance transform or species."));
                return false;
            }
    }
    const TArray<FOasisInstanceData> EmptyInstances;
    const TArray<FOasisInstanceData>& CurrentInstances = bInstances ? Instances : EmptyInstances;
    FGrid G;
    const double ProjectionStart = FPlatformTime::Seconds();
    if (!Build(T, C.Environment, C.BuiltProfiles, V23Settings, CurrentInstances, G))
    {
        Report(TEXT("Could not build the V2.3 diagnostic coverage grid."));
        return false;
    }
    const double ProjectionSeconds = FPlatformTime::Seconds() - ProjectionStart;
    const double StatisticsStart = FPlatformTime::Seconds();
    const FString MapName = FPaths::GetCleanFilename(GetOutermost()->GetName());
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("OasisEcology"), MapName, TEXT("EcologyV23")));
    if (!IFileManager::Get().MakeDirectory(*Dir, true))
    {
        Report(TEXT("Could not create the V2.3 diagnostic export directory."));
        return false;
    }
    const TCHAR* const ScopeHeader = TEXT("scope,species_id,species_name,layer");
    FCsv InstanceCsv(Dir, TEXT("Instances.csv"), TEXT("instance_id,species_id,species_name,layer,cluster_id,world_x_cm,world_y_cm,world_z_cm,pitch_deg,yaw_deg,roll_deg,scale_x,scale_y,scale_z,suitability,density,permanent_water,water_disallowed,habitat,origin_pixel_x,origin_pixel_y\n"));
    FCsv Summary(Dir, TEXT("SpeciesStatistics.csv"), TEXT("species_id,species_name,layer,candidate_count,target_count,initial_count,final_count,refill_added,coverage_deficit,initial_candidate_fraction,final_candidate_fraction,pre_kernel_target,kernel_mass_before,kernel_mass_raw,kernel_mass_after,promoted_cells,inhibited_cells,instance_count,permanent_water_hits,disallowed_water_hits,instances_without_valid_land_origin,mean_coverage,mean_kernel_coverage,mean_patch_area_m2,mean_roughness,mean_fractal,mean_threshold\n"));
    FCsv Coverage(Dir, TEXT("VegetationCoverage.csv"), *(FString(ScopeHeader) + TEXT(",habitat,projection_enabled,valid_land_pixels,projected_pixels,valid_land_m2,projected_m2,projected_fvc,origin_occupied_pixels,origin_occupancy\n")));
    FCsv Patches(Dir, TEXT("PatchStatistics.csv"), *(FString(ScopeHeader) + TEXT(",patch_id,pixel_count,area_m2,perimeter_m,compactness\n")));
    FCsv Spatial(Dir, TEXT("SpatialStatistics.csv"), *(FString(ScopeHeader) + TEXT(",patch_count,valid_land_origin_count,hopkins_samples,random_d2_cm2,observed_d2_cm2,hopkins_ratio,hopkins_index\n")));
    FCsv Pairs(Dir, TEXT("SpeciesInteractions.csv"), TEXT("species_a_id,species_a_name,species_b_id,species_b_name,mean_nn_a_to_b_cm,mean_nn_b_to_a_cm,shared_habitats,origin_overlap_pixels,projected_overlap_pixels,projected_overlap_m2,projected_jaccard\n"));
    FCsv Config(Dir, TEXT("EcologyConfig.csv"), TEXT("key,value\n"));
    FCsv Checksums(Dir, TEXT("FieldChecksums.csv"), *(FString(ScopeHeader) + TEXT(",field,cell_count,crc32\n")));
    if (!InstanceCsv || !Summary || !Coverage || !Patches || !Spatial || !Pairs || !Config || !Checksums)
    {
        Report(FString::Printf(TEXT("Could not open V2.3 diagnostic CSV files: %s"), *Dir));
        return false;
    }
    TArray<uint8> Habitat;
    Habitat.Init(NoHabitat, G.Surface.Num());
    for (int32 I = 0; I < G.Surface.Num(); ++I)
        if (G.Surface[I] == Land) Habitat[I] = uint8(HabitatAt(C, G.TerrainCells[I]));
    const FLandSampler Domain(G);
    TArray<FString> Names;
    TArray<FPopulation> Species;
    FPopulation PopulationByLayer[4];
    Species.SetNum(SpeciesCount);
    for (const FOasisSpeciesProfile& P : C.BuiltProfiles) Names.Add(Quote(P.SpeciesName.ToString()));
    for (int32 J = 0; J < CurrentInstances.Num(); ++J)
    {
        const FOasisInstanceData& I = CurrentInstances[J];
        const int32 S = I.SpeciesId, L = OasisV23::Layer(C.BuiltProfiles[S]);
        const FVector2D XY(I.Location);
        const int32 TerrainCell = T.NearestIndex(XY);
        const bool bWater = (TerrainCell != INDEX_NONE && T.WaterMask[TerrainCell]) || OasisPipeline::InPermanentWater(C.Environment, XY);
        const bool bDisallowed = bWater && !C.BuiltProfiles[S].bAllowPermanentWater;
        const int32 Pixel = bWater || TerrainCell == INDEX_NONE ? INDEX_NONE : G.OriginIndex(XY);
        const int32 H = Pixel == INDEX_NONE ? NoHabitat : Habitat[Pixel];
        FPopulation& Pop = Species[S];
        ++Pop.InstanceCount;
        Pop.WaterHits += int32(bWater);
        Pop.DisallowedWaterHits += int32(bDisallowed);
        Pop.OutsideLand += int32(Pixel == INDEX_NONE);
        if (Pixel != INDEX_NONE)
        {
            Pop.Points.Add(XY);
            Pop.Origins.Add(Pixel);
            Pop.Habitats |= 1u << H;
            PopulationByLayer[L].Points.Add(XY);
            PopulationByLayer[L].Origins.Add(Pixel);
            PopulationByLayer[3].Points.Add(XY);
            PopulationByLayer[3].Origins.Add(Pixel);
        }
        InstanceCsv.Add(FString::Printf(TEXT("%d,%d,%s,%s,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%d,%s,%s,%s\n"),
            J, S, *Names[S], LayerNames[L], I.ClusterId, I.Location.X, I.Location.Y, I.Location.Z, I.Rotation.Pitch, I.Rotation.Yaw, I.Rotation.Roll,
            I.Scale.X, I.Scale.Y, I.Scale.Z, I.Suitability, I.Density, int32(bWater), int32(bDisallowed), Habitats[H],
            *Count(Pixel != INDEX_NONE, Pixel % G.Width), *Count(Pixel != INDEX_NONE, Pixel / G.Width)));
    }
    for (FPopulation& Pop : Species) Pop.Nearest.Build(Pop.Points);
    for (FPopulation& Pop : PopulationByLayer) Pop.Nearest.Build(Pop.Points);
    for (int32 S = 0; S < SpeciesCount; ++S)
    {
        const FOasisV23SpeciesField& F = V.Species[S];
        const FPopulation& Pop = Species[S];
        const int32 L = OasisV23::Layer(C.BuiltProfiles[S]);
        FString Row = FString::Printf(TEXT("%d,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s"),
            S, *Names[S], LayerNames[L], *Count(bPoints, F.CandidateCount), *Count(bPoints, F.TargetCount), *Count(bPoints, F.InitialCount),
            *Count(bPoints, F.FinalCount), *Count(bPoints, F.FinalCount - F.InitialCount), *Count(bPoints, F.TargetCount - F.FinalCount),
            bPoints ? *Ratio(F.InitialCount, F.CandidateCount) : TEXT(""), bPoints ? *Ratio(F.FinalCount, F.CandidateCount) : TEXT(""),
            *Count(bPoints, F.PreKernelTarget), bPoints ? *Number(F.KernelMassBefore) : TEXT(""), bPoints ? *Number(F.KernelMassRaw) : TEXT(""),
            bPoints ? *Number(F.KernelMassAfter) : TEXT(""), *Count(bPoints, F.PromotedCells), *Count(bPoints, F.InhibitedCells),
            *Count(bInstances, Pop.InstanceCount), *Count(bInstances, Pop.WaterHits), *Count(bInstances, Pop.DisallowedWaterHits), *Count(bInstances, Pop.OutsideLand));
        Row += FString::Printf(TEXT(",%s,%s,%s,%s,%s,%s\n"), *FieldMean(T, F.Coverage), *FieldMean(T, F.KernelCoverage),
            *FieldMean(T, F.PatchArea), *FieldMean(T, F.Roughness), *FieldMean(T, F.Fractal), *FieldMean(T, F.Threshold));
        Summary.Add(Row);
        const FString Scope = FString::Printf(TEXT("species,%d,%s,%s"), S, *Names[S], LayerNames[L]);
        AddChecksum(Checksums, Scope, TEXT("Coverage"), F.Coverage);
        AddChecksum(Checksums, Scope, TEXT("PatchArea"), F.PatchArea);
        AddChecksum(Checksums, Scope, TEXT("Roughness"), F.Roughness);
        AddChecksum(Checksums, Scope, TEXT("Fractal"), F.Fractal);
        AddChecksum(Checksums, Scope, TEXT("Classification"), F.Classification);
        AddChecksum(Checksums, Scope, TEXT("Threshold"), F.Threshold);
        AddChecksum(Checksums, Scope, TEXT("KernelCoverage"), F.KernelCoverage);
        AddChecksum(Checksums, Scope, TEXT("KernelInfluence"), F.KernelInfluence);
        AddChecksum(Checksums, Scope, TEXT("Eligible"), F.Eligible);
        for (int32 Factor = 0; Factor < int32(ARRAY_COUNT(F.Factors)); ++Factor)
            AddChecksum(Checksums, Scope, *FString::Printf(TEXT("Factor_%d"), Factor), F.Factors[Factor]);
        WriteScope(Coverage, Patches, Spatial, Scope, G, Habitat, Domain, Pop, bInstances, IsLayerEnabled(V23Settings, L), Seed,
            [&](int32 I) { return G.Species[S][I] != 0; });
    }
    const bool bAnyProjection = V23Settings.bEnableCanopyCoverage || V23Settings.bEnableShrubCoverage || V23Settings.bEnableGroundCoverCoverage;
    for (int32 L = 0; L < 4; ++L)
    {
        const FString Scope = FString::Printf(TEXT("%s,,,%s"), L < 3 ? TEXT("layer") : TEXT("total"), LayerNames[L]);
        if (L < 3) AddChecksum(Checksums, Scope, TEXT("Classification"), V.Levels[L]);
        WriteScope(Coverage, Patches, Spatial, Scope, G, Habitat, Domain, PopulationByLayer[L], bInstances,
            L < 3 ? IsLayerEnabled(V23Settings, L) : bAnyProjection, Seed,
            [&](int32 I) { return L < 3 ? (G.Layers[I] & (1 << L)) != 0 : G.Total[I] != 0; });
    }
    WritePairs(Pairs, G, Species, Names, C.BuiltProfiles, V23Settings, bInstances);
    WriteConfig(Config, C, V23Settings, G, Seed, bInstances, HISMComponents);
    bool bOk = InstanceCsv.Finish();
    bOk = Summary.Finish() && bOk;
    bOk = Coverage.Finish() && bOk;
    bOk = Patches.Finish() && bOk;
    bOk = Spatial.Finish() && bOk;
    bOk = Pairs.Finish() && bOk;
    bOk = Config.Finish() && bOk;
    bOk = Checksums.Finish() && bOk;
    const double StatisticsSeconds = FPlatformTime::Seconds() - StatisticsStart;
    const double PNGStart = FPlatformTime::Seconds();
    for (int32 S = 0; S < SpeciesCount; ++S)
    {
        const int32 L = OasisV23::Layer(C.BuiltProfiles[S]);
        const FOasisV23SpeciesField& F = V.Species[S];
        const FString Prefix = FString::Printf(TEXT("Species_%02d_"), S);
        const float AreaMax = C.BuiltProfiles[S].V23.PatchAreaMax;
        bOk = FieldPNG(Dir, Prefix + TEXT("Coverage.png"), T, F.Coverage) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("PatchArea.png"), T, F.PatchArea, false, 0.f, FMath::IsFinite(AreaMax) ? FMath::Max(1.f, AreaMax) : 1.f) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("Roughness.png"), T, F.Roughness) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("Fractal.png"), T, F.Fractal) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("Classification.png"), T, F.Classification) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("Threshold.png"), T, F.Threshold) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("KernelInfluence.png"), T, F.KernelInfluence, true) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("Interaction.png"), T, F.KernelCoverage, true, 0.f, 1.f, &F.Coverage) && bOk;
        bOk = FieldPNG(Dir, Prefix + TEXT("Exclusion.png"), T, F.Eligible, false, 0.f, 1.f, nullptr, true) && bOk;
        bOk = ProjectionPNG(Dir, Prefix + TEXT("FVC.png"), G, bInstances && IsLayerEnabled(V23Settings, L), L,
            [&](int32 I) { return G.Species[S][I] != 0; }) && bOk;
    }
    for (int32 L = 0; L < 4; ++L)
    {
        if (L < 3) bOk = FieldPNG(Dir, FString::Printf(TEXT("Level_%s.png"), LayerNames[L]), T, V.Levels[L]) && bOk;
        bOk = ProjectionPNG(Dir, FString::Printf(TEXT("FVC_%s.png"), LayerNames[L]), G,
            bInstances && (L < 3 ? IsLayerEnabled(V23Settings, L) : bAnyProjection), L,
            [&](int32 I) { return L < 3 ? (G.Layers[I] & (1 << L)) != 0 : G.Total[I] != 0; }) && bOk;
    }
    const double PNGSeconds = FPlatformTime::Seconds() - PNGStart;
    FCsv Timing(Dir, TEXT("EcologyTiming.csv"), TEXT("stage,seconds\n"));
    const auto AddTime = [&](const TCHAR* Stage, double Seconds)
    {
        Timing.Add(FString::Printf(TEXT("%s,%.9g\n"), Stage, Seconds));
    };
    AddTime(TEXT("environment"), C.EnvironmentSeconds);
    AddTime(TEXT("coverage"), V.CoverageSeconds);
    AddTime(TEXT("patch"), V.PatchSeconds);
    AddTime(TEXT("fractal"), V.FractalSeconds);
    if (bPoints)
    {
        AddTime(TEXT("classification"), V.ClassificationSeconds);
        AddTime(TEXT("refill"), V.RefillSeconds);
        AddTime(TEXT("levels"), V.LevelsSeconds);
        AddTime(TEXT("kernel"), V.KernelSeconds);
    }
    if (bInstances)
    {
        AddTime(TEXT("instance_sampling"), C.SamplingSeconds);
        AddTime(TEXT("surface_filter"), C.FilterSeconds);
        AddTime(TEXT("hism"), C.HISMSeconds);
        AddTime(TEXT("generation_wall"), LastGenerationSeconds);
    }
    AddTime(TEXT("projection"), ProjectionSeconds);
    AddTime(TEXT("diagnostic_statistics_csv"), StatisticsSeconds);
    AddTime(TEXT("diagnostic_png"), PNGSeconds);
    bOk = Timing.Finish() && bOk;
    Report(FString::Printf(TEXT("V2.3 diagnostics%s (%s): %s"), bOk ? TEXT("") : TEXT(" incomplete"),
        bInstances ? TEXT("actual instances") : bPoints ? TEXT("classified points, no current HISM") : TEXT("fields only, no current HISM"), *Dir));
    return bOk;
}
