#include "OasisEcologyActor.h"
#include "OasisClusters.h"
#include "OasisEcologyCache.h"
#include "OasisVegetationCoverage.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"

namespace OasisEcologyDiagnosticsPrivate
{
    constexpr int32 NoHabitat = OasisHabitatCount;
    constexpr int32 AllHabitats = OasisHabitatCount + 1;
    constexpr int32 CoverageKinds = 3;
    constexpr int32 DistanceBins = 5;

    const TCHAR* DiagnosticHabitatName(int32 I)
    {
        const TCHAR* Names[] = {TEXT("Wetland"), TEXT("MoistTransition"), TEXT("OasisCore"),
            TEXT("SalineTransition"), TEXT("AridFringe"), TEXT("None"), TEXT("All")};
        return Names[I];
    }

    const TCHAR* LayerName(EOasisClusterLayer Layer)
    {
        switch (Layer)
        {
            case EOasisClusterLayer::Canopy: return TEXT("Canopy");
            case EOasisClusterLayer::Shrub: return TEXT("Shrub");
            case EOasisClusterLayer::Wetland: return TEXT("Wetland");
            case EOasisClusterLayer::Halophyte: return TEXT("Halophyte");
            case EOasisClusterLayer::GroundCover: return TEXT("GroundCover");
            default: return TEXT("General");
        }
    }

    FString CsvText(FString Value)
    {
        Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
        Value.ReplaceInline(TEXT("\r"), TEXT(" "));
        Value.ReplaceInline(TEXT("\n"), TEXT(" "));
        return FString::Printf(TEXT("\"%s\""), *Value);
    }

    FString Number(double Value) { return FString::Printf(TEXT("%.6f"), Value); }
    FString Mean(double Sum, int32 Count) { return Count ? Number(Sum / Count) : FString(); }

    class FCsvWriter
    {
    public:
        FCsvWriter(const FString& Dir, const TCHAR* Name, const TCHAR* Header)
            : File(IFileManager::Get().CreateFileWriter(*FPaths::Combine(Dir, Name))), Buffer(Header) {}

        explicit operator bool() const { return File.IsValid(); }

        void Append(const FString& Row)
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
            const FTCHARToUTF8 UTF8(*Buffer);
            File->Serialize(const_cast<ANSICHAR*>(UTF8.Get()), UTF8.Length());
            Buffer.Reset();
        }

        TUniquePtr<FArchive> File;
        FString Buffer;
    };

    struct FShoreMeasurement
    {
        double Distance = -1.0;
        bool bPermanentWater = false;
    };

    FShoreMeasurement MeasureShore(const FOasisEnvironmentField& E, const FVector2D& P)
    {
        FShoreMeasurement Result;
        for (const FOasisWaterShape& Shape : E.WaterShapes)
        {
            if (Shape.Points.Num() == 0) continue;
            const FOasisShoreSample Sample = Shape.Query(P);
            if (FMath::IsFinite(Sample.Distance) && Sample.Distance >= 0.f
                && (Result.Distance < 0.0 || Sample.Distance < Result.Distance)) Result.Distance = Sample.Distance;
            Result.bPermanentWater |= Sample.bInside && !Shape.bSeasonal;
        }
        return Result;
    }

    struct FDistanceStats
    {
        int32 Count = 0;
        double Sum = 0.0, Min = 0.0, Max = 0.0;

        void Add(double Distance)
        {
            if (Distance < 0.0) return;
            Min = Count ? FMath::Min(Min, Distance) : Distance;
            Max = Count ? FMath::Max(Max, Distance) : Distance;
            Sum += Distance;
            ++Count;
        }
    };

    struct FClusterStats
    {
        int32 Samples = 0, Instances = 0, OwnerLandCells = 0;
        FDistanceStats Shore;
        double DensitySum = 0.0;
    };

    struct FSpeciesStats
    {
        TArray<FClusterStats> Clusters;
        FClusterStats Background;
        FDistanceStats Shore;
        int32 Count = 0, InCluster = 0, WaterHits = 0, DisallowedWaterHits = 0, FieldSamples = 0;
        TSet<int32> LandCellsHit;
        int32 HabitatCounts[OasisHabitatCount + 1] = {};
        int32 ShoreBins[DistanceBins] = {};
        double Moisture = 0.0, Salinity = 0.0, Groundwater = 0.0, Suitability = 0.0, Density = 0.0;

        FClusterStats& Cluster(int32 Id) { return Clusters.IsValidIndex(Id) ? Clusters[Id] : Background; }
    };

    struct FCoverageStats
    {
        int32 ValidLand = 0;
        int32 Occupied[CoverageKinds] = {};
        double Potential[CoverageKinds] = {};
    };

    FColor SpeciesColor(int32 Species)
    {
        return FLinearColor(float((Species * 137 + 45) % 360), .86f, 1.f).HSVToLinearRGB().ToFColor(true);
    }

    const FColor WaterColor(16, 41, 72);
    const FColor LandColor(28, 25, 22);

    FVector2D BoundaryPoint(const FOasisSpeciesField& Field, float LegacyAspect, int32 CenterIndex, float Angle)
    {
        if (Field.bUseClusters) return OasisClusters::BoundaryPoint(Field, CenterIndex, Angle);
        const FOasisClusterCenter& Center = Field.Centers[CenterIndex];
        return Center.Position + FVector2D(FMath::Cos(Angle), LegacyAspect * FMath::Sin(Angle))
            .GetRotated(FMath::RadiansToDegrees(Center.Rotation)) * Center.Radius;
    }

    double BoundaryAreaM2(const FOasisSpeciesField& Field, float LegacyAspect, int32 Index)
    {
        constexpr int32 Segments = 96;
        const FVector2D Origin = Field.Centers[Index].Position;
        const FVector2D Start = BoundaryPoint(Field, LegacyAspect, Index, 0.f) - Origin;
        FVector2D Prev = Start;
        double TwiceArea = 0.0;
        for (int32 I = 1; I <= Segments; ++I)
        {
            const FVector2D Next = I == Segments ? Start : BoundaryPoint(Field, LegacyAspect, Index, 2.f * PI * I / Segments) - Origin;
            TwiceArea += Prev.X * Next.Y - Prev.Y * Next.X;
            Prev = Next;
        }
        return FMath::Abs(TwiceArea) * .5 / 10000.0;
    }

    bool SavePNG(const FString& Dir, const TCHAR* Name, int32 W, int32 H, const TArray<FColor>& Pixels)
    {
        TArray<uint8> Bytes;
        FImageUtils::CompressImageArray(W, H, Pixels, Bytes);
        return Bytes.Num() > 0 && FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Dir, Name));
    }

    bool SaveDiagnosticImages(const FString& Dir, const FOasisEcologyCache& C, const TArray<uint8>& Occupancy)
    {
        const FOasisTerrainData& T = C.Terrain;
        const int32 W = FMath::Min(1024, T.Width), H = FMath::Min(1024, T.Height);
        TArray<FColor> Influence, Clusters, Coverage;
        Influence.Init(FColor::Black, W * H);
        Clusters = Influence;
        Coverage = Influence;
        TArray<float> Strength;
        Strength.Init(0.f, W * H);
        TArray<int32> Owner;
        Owner.Init(INDEX_NONE, W * H);
        // Positive world Y is up. All images use the same nearest terrain grid point per pixel.
        const auto XToGrid = [&](int32 X) { return FMath::RoundToInt(double(X) * (T.Width - 1) / (W - 1)); };
        const auto YToGrid = [&](int32 Y) { return FMath::RoundToInt(double(Y) * (T.Height - 1) / (H - 1)); };
        const auto GridIndex = [&](int32 X, int32 Y) { return YToGrid(Y) * T.Width + XToGrid(X); };
        const auto PixelIndex = [&](int32 X, int32 Y) { return (H - 1 - Y) * W + X; };
        const auto KeepStrongest = [&](int32 Pixel, int32 Species, float Value)
        {
            if (Value > Strength[Pixel])
            {
                Strength[Pixel] = Value;
                Owner[Pixel] = Species;
            }
        };
        for (int32 S = 0; S < C.Species.Num(); ++S)
        {
            const FOasisSpeciesField& Field = C.Species[S];
            if (Field.ClusterMask.Num() == T.ValidMask.Num())
            {
                for (int32 Y = 0; Y < H; ++Y)
                    for (int32 X = 0; X < W; ++X) KeepStrongest(PixelIndex(X, Y), S, Field.ClusterMask[GridIndex(X, Y)]);
                continue;
            }
            // The legacy pipeline does not cache a mask. Rasterize its actual compact ellipse kernel
            // inside each center's bounding square without rebuilding the simulation or its instances.
            const float Aspect = OasisDistribution::Private::ClusterAspect(C.BuiltProfiles[S]);
            const double StepX = double(T.CellSize) * (T.Width - 1) / (W - 1);
            const double StepY = double(T.CellSize) * (T.Height - 1) / (H - 1);
            for (const FOasisClusterCenter& Center : Field.Centers)
            {
                const OasisDistribution::Private::FClusterKernel Kernel(Center, Aspect);
                const double GX = Center.Position.X - T.WorldOrigin.X, GY = Center.Position.Y - T.WorldOrigin.Y;
                const int32 X0 = FMath::Clamp(FMath::FloorToInt((GX - Center.Radius - T.CellSize) / StepX), 0, W - 1);
                const int32 Y0 = FMath::Clamp(FMath::FloorToInt((GY - Center.Radius - T.CellSize) / StepY), 0, H - 1);
                const int32 X1 = FMath::Clamp(FMath::CeilToInt((GX + Center.Radius + T.CellSize) / StepX), 0, W - 1);
                const int32 Y1 = FMath::Clamp(FMath::CeilToInt((GY + Center.Radius + T.CellSize) / StepY), 0, H - 1);
                for (int32 Y = Y0; Y <= Y1; ++Y)
                    for (int32 X = X0; X <= X1; ++X)
                        KeepStrongest(PixelIndex(X, Y), S, Kernel.Influence(T.Position(GridIndex(X, Y))));
            }
        }
        const FLinearColor Low(FColor(30, 27, 43)), High(FColor(255, 188, 48));
        const FColor HitColors[] = {LandColor, FColor(235, 153, 60), FColor(56, 199, 108), FColor(237, 232, 90)};
        for (int32 Y = 0; Y < H; ++Y)
            for (int32 X = 0; X < W; ++X)
            {
                const int32 I = GridIndex(X, Y), J = PixelIndex(X, Y);
                if (!T.ValidMask[I]) continue;
                if (T.WaterMask[I])
                {
                    Influence[J] = Clusters[J] = Coverage[J] = WaterColor;
                    continue;
                }
                Influence[J] = C.BuiltInfluenceSettings.bEnabled
                    ? FMath::Lerp(Low, High, FMath::Clamp(C.Influence.OasisInfluence[I], 0.f, 1.f)).ToFColor(true) : LandColor;
                Clusters[J] = Owner[J] != INDEX_NONE
                    ? FMath::Lerp(FLinearColor(LandColor), FLinearColor(SpeciesColor(Owner[J])), FMath::Clamp(Strength[J], 0.f, 1.f)).ToFColor(true)
                    : LandColor;
                Coverage[J] = HitColors[Occupancy[I]];
            }
        bool bOk = SavePNG(Dir, TEXT("OasisInfluence.png"), W, H, Influence);
        bOk = SavePNG(Dir, TEXT("ClusterMask.png"), W, H, Clusters) && bOk;
        bOk = SavePNG(Dir, TEXT("VegetationCoverage.png"), W, H, Coverage) && bOk;
        return bOk;
    }
}

bool AOasisEcologyActor::ExportEcologyDiagnostics()
{
    using namespace OasisEcologyDiagnosticsPrivate;
    if (!Cache.IsValid() || !Cache->bInstancesMatchFields || !Cache->bHasDensity || Cache->BuiltSeed != Seed || !IsSpeciesCacheCurrent())
    {
        Report(TEXT("Ecology diagnostics require current, matching fields and instances. Run Generate All, then export again."));
        return false;
    }

    const FOasisEcologyCache& C = *Cache;
    const FOasisTerrainData& T = C.Terrain;
    const FOasisEnvironmentField& E = C.Environment;
    const FOasisInfluenceData& F = C.Influence;
    const int32 N = T.ValidMask.Num();
    const int32 SpeciesCount = C.BuiltProfiles.Num();
    const bool bInfluence = C.BuiltInfluenceSettings.bEnabled;
    const bool bCommunities = C.BuiltClusterSettings.bEnabled;
    if (T.Width < 2 || T.Height < 2 || int64(T.Width) * T.Height != N || T.WaterMask.Num() != N
        || T.HeightMap.Num() != N || E.WaterDistance.Num() != N || E.Moisture.Num() != N || E.Salinity.Num() != N
        || E.GroundwaterPotential.Num() != N || C.Species.Num() != SpeciesCount || C.Points.Num() != SpeciesCount
        || (bInfluence && (F.OasisInfluence.Num() != N || F.LocalWaterInfluence.Num() != N || F.GroundwaterInfluence.Num() != N
            || F.TerrainInfluence.Num() != N || F.VegetationPotential.Num() != N || F.Connectivity.Num() != N || F.EffectiveWaterDistance.Num() != N)))
    {
        Report(TEXT("Ecology diagnostics could not read complete cached grids. Run Generate All and try again."));
        return false;
    }

    int64 HISMCount = 0;
    int32 HISMComponents = 0;
    for (const UHierarchicalInstancedStaticMeshComponent* Component : GeneratedComponents)
        if (IsValid(Component) && Component->GetOwner() == this)
        {
            HISMCount += Component->GetInstanceCount();
            ++HISMComponents;
        }
    if (HISMCount != Instances.Num())
    {
        Report(TEXT("Ecology diagnostics found a mismatch between generated HISM components and instance records. Run Generate All and try again."));
        return false;
    }

    TArray<FSpeciesStats> Stats;
    Stats.SetNum(SpeciesCount);
    TArray<FString> Names;
    Names.Reserve(SpeciesCount);
    for (int32 S = 0; S < SpeciesCount; ++S)
    {
        const FOasisSpeciesField& Field = C.Species[S];
        if (Field.bUseClusters && (Field.ClusterOwner.Num() != N || Field.ClusterMask.Num() != N || Field.Coverage.Num() != N))
        {
            Report(TEXT("Ecology diagnostics could not read complete community grids. Run Generate All and try again."));
            return false;
        }
        Stats[S].Clusters.SetNum(Field.Centers.Num());
        for (const FOasisSamplePoint& Point : C.Points[S]) ++Stats[S].Cluster(Point.ClusterId).Samples;
        Names.Add(CsvText(C.BuiltProfiles[S].SpeciesName.ToString()));
    }
    for (const FOasisInstanceData& Instance : Instances)
        if (!C.Species.IsValidIndex(Instance.SpeciesId)
            || (Instance.ClusterId != INDEX_NONE && !C.Species[Instance.SpeciesId].Centers.IsValidIndex(Instance.ClusterId)))
        {
            Report(TEXT("Ecology diagnostics found an instance referring to an unknown species or cluster. Run Generate All and try again."));
            return false;
        }

    const auto HasHabitatGrid = [N](const FOasisHabitatData& Grid)
    {
        return Grid.Cells.Num() == N && Grid.Moisture.Num() == N && Grid.Salinity.Num() == N && Grid.Groundwater.Num() == N;
    };
    // Evaluate the baseline against the same habitat categories, without participating in generation.
    FOasisHabitatData PostHocHabitat;
    const bool bCachedHabitat = HasHabitatGrid(C.Habitat);
    if (!bCachedHabitat) OasisHabitat::Build(T, E, C.BuiltHabitatSettings, PostHocHabitat);
    const FOasisHabitatData& HabitatGrid = bCachedHabitat ? C.Habitat : PostHocHabitat;
    if (!HasHabitatGrid(HabitatGrid))
    {
        Report(TEXT("Ecology diagnostics could not classify the cached terrain into habitat zones."));
        return false;
    }

    const FString MapName = FPaths::GetCleanFilename(GetOutermost()->GetName());
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("OasisEcology"), MapName, GetName(), TEXT("EcologyV22")));
    if (!IFileManager::Get().MakeDirectory(*Dir, true))
    {
        Report(TEXT("Could not create ecology diagnostics export directory."));
        return false;
    }
    const auto SaveCsv = [&](const TCHAR* Name, const FString& Text)
    {
        return FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Dir, Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    };
    const auto HabitatAt = [&](int32 Index)
    {
        if (Index == INDEX_NONE) return NoHabitat;
        return FMath::Min(int32(HabitatGrid.Cells[Index].Primary), NoHabitat);
    };
    TArray<uint8> Occupancy;
    Occupancy.Init(0, N);
    int32 WaterHits = 0, DisallowedWaterHits = 0, WithoutGrid = 0, OutsideLandGrid = 0;
    int32 ClusteredInstances = 0, CenterCount = 0, SampleCount = 0;
    for (int32 S = 0; S < SpeciesCount; ++S)
    {
        CenterCount += Stats[S].Clusters.Num();
        SampleCount += C.Points[S].Num();
    }

    FCsvWriter InstanceCsv(Dir, TEXT("ClusterInstances.csv"),
        TEXT("instance_id,species_id,species_name,layer,cluster_id,world_x_cm,world_y_cm,world_z_cm,pitch_deg,yaw_deg,roll_deg,scale_x,scale_y,scale_z,suitability,density,shore_distance_cm,permanent_water,water_disallowed,main_habitat,grid_cell_x,grid_cell_y,hit_valid_land_cell\n"));
    if (!InstanceCsv) { Report(TEXT("Could not open ClusterInstances.csv.")); return false; }
    for (int32 I = 0; I < Instances.Num(); ++I)
    {
        const FOasisInstanceData& Instance = Instances[I];
        const int32 S = Instance.SpeciesId;
        const FOasisSpeciesProfile& Profile = C.BuiltProfiles[S];
        FSpeciesStats& Species = Stats[S];
        FClusterStats& Cluster = Species.Cluster(Instance.ClusterId);
        const FVector& L = Instance.Location;
        const FRotator& R = Instance.Rotation;
        const FVector& Scale = Instance.Scale;
        const FVector2D P(L);
        const int32 Cell = T.NearestIndex(P);
        const FShoreMeasurement Shore = MeasureShore(E, P);
        const bool bValidLand = !Shore.bPermanentWater && Cell != INDEX_NONE && !T.WaterMask[Cell];
        const bool bDisallowedWater = Shore.bPermanentWater && !Profile.bAllowPermanentWater;
        const int32 Habitat = bValidLand ? HabitatAt(Cell) : NoHabitat;
        ++Species.Count;
        ++Cluster.Instances;
        Cluster.DensitySum += Instance.Density;
        Species.Suitability += Instance.Suitability;
        Species.Density += Instance.Density;
        if (Instance.ClusterId != INDEX_NONE) { ++Species.InCluster; ++ClusteredInstances; }
        if (Shore.bPermanentWater) { ++Species.WaterHits; ++WaterHits; }
        if (bDisallowedWater) { ++Species.DisallowedWaterHits; ++DisallowedWaterHits; }
        if (Cell == INDEX_NONE) ++WithoutGrid;
        if (!bValidLand) ++OutsideLandGrid;
        ++Species.HabitatCounts[Habitat];
        Species.Shore.Add(Shore.Distance);
        Cluster.Shore.Add(Shore.Distance);
        ++Species.ShoreBins[Shore.Distance < 0.0 ? 4 : Shore.Distance < 1000.0 ? 0 : Shore.Distance < 3000.0 ? 1 : Shore.Distance < 6000.0 ? 2 : 3];
        if (Cell != INDEX_NONE)
        {
            ++Species.FieldSamples;
            Species.Moisture += T.Sample(HabitatGrid.Moisture, P);
            Species.Salinity += T.Sample(HabitatGrid.Salinity, P);
            Species.Groundwater += T.Sample(HabitatGrid.Groundwater, P);
        }
        if (bValidLand)
        {
            Occupancy[Cell] |= Profile.ClusterProfile.Layer == EOasisClusterLayer::GroundCover ? 2 : 1;
            Species.LandCellsHit.Add(Cell);
        }
        FString Row = FString::Printf(TEXT("%d,%d,%s,%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%s,"),
            I, S, *Names[S], LayerName(Profile.ClusterProfile.Layer), Instance.ClusterId, L.X, L.Y, L.Z, R.Pitch, R.Yaw, R.Roll,
            Scale.X, Scale.Y, Scale.Z, Instance.Suitability, Instance.Density, Shore.Distance, int32(Shore.bPermanentWater), int32(bDisallowedWater), DiagnosticHabitatName(Habitat));
        if (Cell != INDEX_NONE) Row += FString::Printf(TEXT("%d,%d"), Cell % T.Width, Cell / T.Width);
        else Row += TEXT(",");
        Row += FString::Printf(TEXT(",%d\n"), int32(bValidLand));
        InstanceCsv.Append(Row);
    }
    if (!InstanceCsv.Finish()) { Report(TEXT("Could not finish ClusterInstances.csv.")); return false; }

    FCsvWriter GridCsv(Dir, TEXT("OasisInfluence.csv"),
        TEXT("cell_x,cell_y,world_x_cm,world_y_cm,permanent_water,main_habitat,shore_distance_grid_cm,oasis_influence,local_water_influence,groundwater_influence,terrain_influence,vegetation_potential,connectivity,effective_water_distance_cm\n"));
    if (!GridCsv) { Report(TEXT("Could not open OasisInfluence.csv.")); return false; }
    FCoverageStats Coverage[AllHabitats + 1];
    int32 ValidCells = 0, WaterCells = 0;
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        ++ValidCells;
        const bool bWater = T.WaterMask[I] != 0;
        if (bWater) ++WaterCells;
        const int32 Habitat = bWater ? NoHabitat : HabitatAt(I);
        const FVector2D P = T.Position(I);
        FString Row = FString::Printf(TEXT("%d,%d,%.6f,%.6f,%d,%s,%.6f,"), I % T.Width, I / T.Width, P.X, P.Y, int32(bWater), DiagnosticHabitatName(Habitat), E.WaterDistance[I]);
        Row += bInfluence ? FString::Printf(TEXT("%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n"), F.OasisInfluence[I], F.LocalWaterInfluence[I],
            F.GroundwaterInfluence[I], F.TerrainInfluence[I], F.VegetationPotential[I], F.Connectivity[I], F.EffectiveWaterDistance[I]) : TEXT(",,,,,,\n");
        GridCsv.Append(Row);
        if (bWater) continue;
        float Potential[CoverageKinds] = {};
        for (int32 S = 0; S < SpeciesCount; ++S)
        {
            const FOasisSpeciesField& Field = C.Species[S];
            if (!Field.bUseClusters) continue;
            ++Stats[S].Cluster(Field.ClusterOwner[I]).OwnerLandCells;
            const int32 Kind = C.BuiltProfiles[S].ClusterProfile.Layer == EOasisClusterLayer::GroundCover ? 1 : 0;
            Potential[Kind] = FMath::Max(Potential[Kind], Field.Coverage[I]);
        }
        Potential[2] = FMath::Max(Potential[0], Potential[1]);
        const bool Hits[CoverageKinds] = {(Occupancy[I] & 1) != 0, (Occupancy[I] & 2) != 0, Occupancy[I] != 0};
        for (const int32 Index : {Habitat, AllHabitats})
        {
            ++Coverage[Index].ValidLand;
            for (int32 Kind = 0; Kind < CoverageKinds; ++Kind)
            {
                if (Hits[Kind]) ++Coverage[Index].Occupied[Kind];
                Coverage[Index].Potential[Kind] += Potential[Kind];
            }
        }
    }
    if (!GridCsv.Finish()) { Report(TEXT("Could not finish OasisInfluence.csv.")); return false; }

    FString Text = TEXT("species_id,species_name,layer,mode,cluster_id,center_x_cm,center_y_cm,nominal_radius_cm,strength,rotation_rad,boundary_area_m2,owned_valid_land_cells,accepted_sample_count,instance_count,shore_sample_count,mean_shore_distance_cm,mean_instance_density\n");
    for (int32 S = 0; S < SpeciesCount; ++S)
    {
        const FOasisSpeciesProfile& Profile = C.BuiltProfiles[S];
        const FOasisSpeciesField& Field = C.Species[S];
        const float Aspect = OasisDistribution::Private::ClusterAspect(Profile);
        for (int32 J = INDEX_NONE; J < Field.Centers.Num(); ++J)
        {
            const FClusterStats& Cluster = Stats[S].Cluster(J);
            Text += FString::Printf(TEXT("%d,%s,%s,%s,%d,"), S, *Names[S], LayerName(Profile.ClusterProfile.Layer),
                Field.bUseClusters ? TEXT("Community") : TEXT("Legacy"), J);
            if (J == INDEX_NONE) Text += TEXT(",,,,,,");
            else
            {
                const FOasisClusterCenter& Center = Field.Centers[J];
                Text += FString::Printf(TEXT("%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,"), Center.Position.X, Center.Position.Y,
                    Center.Radius, Center.Strength, Center.Rotation, BoundaryAreaM2(Field, Aspect, J));
            }
            if (Field.bUseClusters) Text += FString::FromInt(Cluster.OwnerLandCells);
            Text += FString::Printf(TEXT(",%d,%d,%d,%s,%s\n"), Cluster.Samples, Cluster.Instances, Cluster.Shore.Count,
                *Mean(Cluster.Shore.Sum, Cluster.Shore.Count), *Mean(Cluster.DensitySum, Cluster.Instances));
        }
    }
    bool bOk = SaveCsv(TEXT("ClusterStatistics.csv"), Text);

    Text = TEXT("main_habitat,vegetation_group,valid_land_cells,occupied_land_cells,cell_occupancy_pct,mean_coverage_potential\n");
    const TCHAR* GroupNames[] = {TEXT("NonGroundCover"), TEXT("GroundCover"), TEXT("AnyVegetation")};
    for (int32 I = 0; I <= AllHabitats; ++I)
        for (int32 Kind = 0; Kind < CoverageKinds; ++Kind)
        {
            const FCoverageStats& Stat = Coverage[I];
            Text += FString::Printf(TEXT("%s,%s,%d,%d,%s,%s\n"), DiagnosticHabitatName(I), GroupNames[Kind], Stat.ValidLand, Stat.Occupied[Kind],
                *Mean(100.0 * Stat.Occupied[Kind], Stat.ValidLand), bCommunities ? *Mean(Stat.Potential[Kind], Stat.ValidLand) : TEXT(""));
        }
    bOk = SaveCsv(TEXT("VegetationCoverage.csv"), Text) && bOk;

    Text = TEXT("species_id,species_name,layer,cluster_count,accepted_sample_count,instance_count,clustered_instances,background_instances,water_hits,disallowed_water_hits,land_cells_hit,field_samples,wetland_count,moist_transition_count,oasis_core_count,saline_transition_count,arid_fringe_count,unclassified_count,shore_0_to_10m,shore_10_to_30m,shore_30_to_60m,shore_60m_plus,shore_unknown,min_shore_distance_cm,mean_shore_distance_cm,max_shore_distance_cm,mean_moisture,mean_salinity,mean_groundwater,mean_suitability,mean_density,color_hex\n");
    for (int32 S = 0; S < SpeciesCount; ++S)
    {
        const FSpeciesStats& Stat = Stats[S];
        Text += FString::Printf(TEXT("%d,%s,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d"), S, *Names[S], LayerName(C.BuiltProfiles[S].ClusterProfile.Layer),
            Stat.Clusters.Num(), C.Points[S].Num(), Stat.Count, Stat.InCluster, Stat.Count - Stat.InCluster, Stat.WaterHits, Stat.DisallowedWaterHits,
            Stat.LandCellsHit.Num(), Stat.FieldSamples);
        for (int32 Count : Stat.HabitatCounts) Text += FString::Printf(TEXT(",%d"), Count);
        for (int32 Count : Stat.ShoreBins) Text += FString::Printf(TEXT(",%d"), Count);
        Text += Stat.Shore.Count ? FString::Printf(TEXT(",%.6f,%.6f,%.6f"), Stat.Shore.Min, Stat.Shore.Sum / Stat.Shore.Count, Stat.Shore.Max) : TEXT(",,,");
        const FColor Color = SpeciesColor(S);
        Text += FString::Printf(TEXT(",%s,%s,%s,%s,%s,#%02X%02X%02X\n"), *Mean(Stat.Moisture, Stat.FieldSamples), *Mean(Stat.Salinity, Stat.FieldSamples),
            *Mean(Stat.Groundwater, Stat.FieldSamples), *Mean(Stat.Suitability, Stat.Count), *Mean(Stat.Density, Stat.Count), uint32(Color.R), uint32(Color.G), uint32(Color.B));
    }
    bOk = SaveCsv(TEXT("SpeciesDistribution.csv"), Text) && bOk;

    Text = TEXT("environment_s,suitability_s,center_s,boundary_density_s,sampling_s,filter_s,hism_s,stage_sum_s,last_operation_s,center_included_in_boundary_density\n");
    const double StageSum = C.EnvironmentSeconds + C.SuitabilitySeconds + C.CenterSeconds + C.BoundarySeconds + C.SamplingSeconds + C.FilterSeconds + C.HISMSeconds;
    Text += FString::Printf(TEXT("%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d\n"), C.EnvironmentSeconds, C.SuitabilitySeconds,
        C.CenterSeconds, C.BoundarySeconds, C.SamplingSeconds, C.FilterSeconds, C.HISMSeconds, StageSum, LastGenerationSeconds, int32(!bCommunities));
    bOk = SaveCsv(TEXT("EcologyTiming.csv"), Text) && bOk;

    Text = TEXT("species_count,cluster_count,accepted_sample_count,hism_component_count,hism_instance_count,clustered_instance_count,background_instance_count,permanent_water_hits,disallowed_water_hits,instances_without_grid_sample,instances_without_valid_land_hit,grid_width,grid_height,cell_size_cm,valid_grid_cells,water_grid_cells,valid_land_cells,water_shape_count\n");
    Text += FString::Printf(TEXT("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.6f,%d,%d,%d,%d\n"), SpeciesCount, CenterCount, SampleCount,
        HISMComponents, Instances.Num(), ClusteredInstances, Instances.Num() - ClusteredInstances, WaterHits, DisallowedWaterHits, WithoutGrid, OutsideLandGrid,
        T.Width, T.Height, T.CellSize, ValidCells, WaterCells, Coverage[AllHabitats].ValidLand, E.WaterShapes.Num());
    bOk = SaveCsv(TEXT("EcologyCounts.csv"), Text) && bOk;

    const FOasisInfluenceSettings& InfluenceConfig = C.BuiltInfluenceSettings;
    const FOasisClusterSettings& CommunityConfig = C.BuiltClusterSettings;
    Text = TEXT("key,value\n");
    const auto AddConfig = [&](const TCHAR* Key, const FString& Value)
    {
        Text += FString::Printf(TEXT("%s,%s\n"), Key, *Value);
    };
    AddConfig(TEXT("seed"), FString::FromInt(C.BuiltSeed));
    AddConfig(TEXT("sample_spacing_cm"), Number(C.BuiltSampleSpacing));
    AddConfig(TEXT("max_terrain_cells"), FString::FromInt(C.BuiltMaxTerrainCells));
    AddConfig(TEXT("habitat_classification_enabled"), FString::FromInt(int32(C.BuiltHabitatSettings.EnableHabitatClassification)));
    AddConfig(TEXT("habitat_grid_source"), bCachedHabitat ? TEXT("generation_cache") : TEXT("post_hoc_baseline"));
    AddConfig(TEXT("influence_enabled"), FString::FromInt(int32(bInfluence)));
    AddConfig(TEXT("influence_near_range_cm"), Number(InfluenceConfig.NearRange));
    AddConfig(TEXT("influence_groundwater_range_cm"), Number(InfluenceConfig.GroundwaterRange));
    AddConfig(TEXT("influence_regional_range_cm"), Number(InfluenceConfig.RegionalRange));
    AddConfig(TEXT("influence_slope_cost"), Number(InfluenceConfig.SlopeCost));
    AddConfig(TEXT("influence_uphill_cost"), Number(InfluenceConfig.UphillCost));
    AddConfig(TEXT("influence_flow_discount"), Number(InfluenceConfig.FlowDiscount));
    AddConfig(TEXT("influence_salinity_penalty"), Number(InfluenceConfig.SalinityPenalty));
    AddConfig(TEXT("community_enabled"), FString::FromInt(int32(bCommunities)));
    AddConfig(TEXT("community_density_multiplier"), Number(CommunityConfig.DensityMultiplier));
    AddConfig(TEXT("community_boundary_irregularity"), Number(CommunityConfig.BoundaryIrregularity));
    AddConfig(TEXT("community_composition_strength"), Number(CommunityConfig.CompositionStrength));
    AddConfig(TEXT("occupancy_method"), TEXT("unique_nearest_valid_nonwater_grid_cells_of_final_instance_origins"));
    AddConfig(TEXT("shore_distance_method"), TEXT("min_xy_distance_to_any_cached_water_shape_edge_at_final_instance_origin"));
    AddConfig(TEXT("ground_cover_layer"), TEXT("GroundCover"));
    AddConfig(TEXT("cluster_mask_image_method"), bCommunities ? TEXT("strongest_species_by_cached_cluster_mask") : TEXT("strongest_species_by_legacy_ellipse_kernel"));
    bOk = SaveCsv(TEXT("EcologyConfig.csv"), Text) && bOk;
    OasisVegetationCoverage::FGrid Projection;
    if (OasisVegetationCoverage::Build(T, E, C.BuiltProfiles, V23Settings, Instances, Projection))
    {
        double Land[AllHabitats + 1] = {};
        TArray<double> Areas;
        Areas.Init(0., (SpeciesCount + 4) * (AllHabitats + 1));
        const auto AddArea = [&](int32 Scope, int32 Habitat, double Area)
        {
            Areas[Scope * (AllHabitats + 1) + Habitat] += Area;
            Areas[Scope * (AllHabitats + 1) + AllHabitats] += Area;
        };
        for (int32 J = 0; J < Projection.Surface.Num(); ++J)
        {
            if (Projection.Surface[J] != OasisVegetationCoverage::Land) continue;
            const int32 H = HabitatAt(Projection.TerrainCells[J]);
            const double Area = Projection.AreaCm2(J) / 10000.;
            Land[H] += Area;
            Land[AllHabitats] += Area;
            for (int32 L = 0; L < 3; ++L) if ((Projection.Layers[J] & (1 << L)) != 0) AddArea(L, H, Area);
            if (Projection.Total[J]) AddArea(3, H, Area);
            for (int32 S = 0; S < SpeciesCount; ++S) if (Projection.Species[S][J]) AddArea(4 + S, H, Area);
        }
        Text = TEXT("scope,habitat,fvc,covered_area_m2,valid_land_area_m2,grid_spacing_cm\n");
        const TCHAR* Scopes[] = { TEXT("Canopy"), TEXT("Shrub"), TEXT("Ground"), TEXT("Total") };
        for (int32 L = 0; L < SpeciesCount + 4; ++L)
            for (int32 H = 0; H <= AllHabitats; ++H)
            {
                const double Area = Areas[L * (AllHabitats + 1) + H];
                const FString Fraction = Land[H] > 0. ? FString::Printf(TEXT("%.9f"), Area / Land[H]) : FString();
                Text += FString::Printf(TEXT("%s,%s,%s,%.6f,%.6f,%.6f\n"), L < 4 ? Scopes[L] : *Names[L - 4],
                    DiagnosticHabitatName(H), *Fraction, Area, Land[H], double(Projection.CellSize));
            }
        bOk = SaveCsv(TEXT("ProjectionFVC.csv"), Text) && bOk;
    }
    else bOk = false;
    if (!bOk) { Report(FString::Printf(TEXT("Could not finish all ecology diagnostics CSV files: %s"), *Dir)); return false; }

    bOk = SaveDiagnosticImages(Dir, C, Occupancy);
    Report(FString::Printf(TEXT("Ecology diagnostics%s: %s"), bOk ? TEXT("") : TEXT(" (PNG export failed)"), *Dir));
    return bOk;
}
