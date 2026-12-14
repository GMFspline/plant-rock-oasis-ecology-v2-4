#include "OasisEcologyActor.h"
#include "OasisClusters.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "OasisVegetationCoverage.h"
#include "DrawDebugHelpers.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"

namespace
{
    FColor Heat(float Value)
    {
        const float A = FMath::Clamp(Value, 0.f, 1.f);
        return FLinearColor::LerpUsingHSV(FLinearColor(.04f, .08f, .47f), FLinearColor(1.f, .36f, .02f), A).ToFColor(true);
    }

    void FlushText(FArchive& File, FString& Text)
    {
        FTCHARToUTF8 Buffer(*Text);
        File.Serialize((void*)Buffer.Get(), Buffer.Length());
        Text.Reset();
    }

    const TCHAR* const HabitatNames[OasisHabitatCount] = {
        TEXT("Wetland"), TEXT("MoistTransition"), TEXT("OasisCore"), TEXT("SalineTransition"), TEXT("AridFringe")
    };
    const FColor HabitatColors[OasisHabitatCount] = {
        FColor(36, 131, 232), FColor(106, 207, 113), FColor(16, 103, 53), FColor(232, 111, 39), FColor(235, 207, 142)
    };
    const FColor PermanentWaterColor(15, 29, 69);
    const FColor UnclassifiedColor(75, 75, 75);

    int32 HabitatIndex(EOasisHabitat Habitat)
    {
        return int32(Habitat) < OasisHabitatCount ? int32(Habitat) : OasisHabitatCount;
    }

    const TCHAR* HabitatName(int32 Index)
    {
        return Index < OasisHabitatCount ? HabitatNames[Index] : TEXT("None");
    }

    bool HasHabitatGrid(const FOasisTerrainData& Terrain, const FOasisHabitatData& Habitat)
    {
        const int32 N = Terrain.ValidMask.Num();
        return Terrain.Width >= 2 && Terrain.Height >= 2 && Terrain.WaterMask.Num() == N
            && Habitat.Cells.Num() == N && Habitat.Moisture.Num() == N
            && Habitat.Salinity.Num() == N && Habitat.Groundwater.Num() == N;
    }

    bool IsHabitatDebugField(EOasisDebugField Field)
    {
        return Field >= EOasisDebugField::HabitatMoisture && Field <= EOasisDebugField::SpeciesHabitatWeight;
    }

    EOasisDebugField ActiveDebugField(EOasisDebugField Field, const FOasisHabitatSettings& Settings)
    {
        if (Field != EOasisDebugField::None)
            return IsHabitatDebugField(Field) && !Settings.EnableHabitatClassification ? EOasisDebugField::None : Field;
        if (!Settings.EnableHabitatClassification) return EOasisDebugField::None;
        // A single overlay avoids drawing multiple colors at the same point.
        if (Settings.bShowSpeciesHabitatWeight) return EOasisDebugField::SpeciesHabitatWeight;
        if (Settings.bShowPrimaryHabitat) return EOasisDebugField::PrimaryHabitat;
        if (Settings.bShowHabitatMask) return EOasisDebugField::HabitatMask;
        if (Settings.bShowGroundwaterField) return EOasisDebugField::HabitatGroundwater;
        if (Settings.bShowSalinityField) return EOasisDebugField::HabitatSalinity;
        if (Settings.bShowMoistureField) return EOasisDebugField::HabitatMoisture;
        return EOasisDebugField::None;
    }

    FColor HabitatDebugColor(EOasisDebugField Field, const FOasisHabitatData& Habitat, int32 Index,
        bool bWater, const FOasisHabitatPreferences* Preferences = nullptr)
    {
        switch (Field)
        {
            case EOasisDebugField::HabitatMoisture:
                return FMath::Lerp(FLinearColor(FColor(244, 251, 255)), FLinearColor(FColor(16, 57, 172)), Habitat.Moisture[Index]).ToFColor(true);
            case EOasisDebugField::HabitatSalinity:
            {
                const float V = Habitat.Salinity[Index];
                const FLinearColor Orange(FColor(242, 97, 57));
                return (V < .5f ? FMath::Lerp(FLinearColor(FColor(255, 246, 227)), Orange, V * 2.f)
                    : FMath::Lerp(Orange, FLinearColor(FColor(136, 8, 38)), V * 2.f - 1.f)).ToFColor(true);
            }
            case EOasisDebugField::HabitatGroundwater:
                return FMath::Lerp(FLinearColor(FColor(239, 255, 253)), FLinearColor(FColor(0, 108, 120)), Habitat.Groundwater[Index]).ToFColor(true);
            default: break;
        }
        if (bWater) return PermanentWaterColor;
        const FOasisHabitatCell& Cell = Habitat.Cells[Index];
        const int32 H = HabitatIndex(Cell.Primary);
        if (H == OasisHabitatCount) return UnclassifiedColor;
        if (Field == EOasisDebugField::PrimaryHabitat) return HabitatColors[H];
        if (Field == EOasisDebugField::SpeciesHabitatWeight)
            return Preferences ? Heat(OasisHabitat::Modifier(Cell, *Preferences)) : FColor::Black;
        FLinearColor Mix(0.f, 0.f, 0.f, 0.f);
        for (int32 J = 0; J < OasisHabitatCount; ++J) Mix += FLinearColor(HabitatColors[J]) * Cell.Weights[J];
        Mix.A = 1.f;
        return Mix.ToFColor(true);
    }

    bool SaveHabitatPNG(const FString& Path, const FOasisTerrainData& Terrain, const FOasisHabitatData& Habitat, EOasisDebugField Field)
    {
        const int32 W = FMath::Min(1024, Terrain.Width), H = FMath::Min(1024, Terrain.Height);
        TArray<FColor> Pixels;
        Pixels.Init(FColor::Black, W * H);
        for (int32 Y = 0; Y < H; ++Y)
            for (int32 X = 0; X < W; ++X)
            {
                const int32 I = ((H - 1 - Y) * (Terrain.Height - 1) / (H - 1)) * Terrain.Width + X * (Terrain.Width - 1) / (W - 1);
                if (Terrain.ValidMask[I]) Pixels[Y * W + X] = HabitatDebugColor(Field, Habitat, I, Terrain.WaterMask[I] != 0);
            }
        TArray<uint8> PNG;
        FImageUtils::CompressImageArray(W, H, Pixels, PNG);
        return PNG.Num() > 0 && FFileHelper::SaveArrayToFile(PNG, *Path);
    }

    FString CsvSpeciesName(const FOasisSpeciesProfile& Profile)
    {
        FString Name = Profile.SpeciesName.ToString();
        Name.ReplaceInline(TEXT("\""), TEXT("\"\""));
        Name.ReplaceInline(TEXT("\n"), TEXT(" "));
        Name.ReplaceInline(TEXT("\r"), TEXT(" "));
        return FString::Printf(TEXT("\"%s\""), *Name);
    }

    struct FSpeciesHabitatStats
    {
        int32 Count = 0, FieldSamples = 0, WaterHits = 0;
        int32 ByHabitat[OasisHabitatCount + 1] = {};
        double MoistureSum = 0.0, SalinitySum = 0.0, GroundwaterSum = 0.0;
    };
}

bool AOasisEcologyActor::ShouldTickIfViewportsOnly() const
{
    return ActiveDebugField(DebugField, HabitatSettings) != EOasisDebugField::None;
}

void AOasisEcologyActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
#if ENABLE_DRAW_DEBUG
    const EOasisDebugField Field = ActiveDebugField(DebugField, HabitatSettings);
    if (!Cache.IsValid() || Field == EOasisDebugField::None || !GetWorld()) return;
    const FOasisTerrainData& T = Cache->Terrain;
    if (T.Width < 2 || T.Height < 2 || int64(T.Width) * T.Height != T.ValidMask.Num()
        || T.WaterMask.Num() != T.ValidMask.Num() || T.HeightMap.Num() != T.ValidMask.Num()) return;
    const FOasisEnvironmentField& E = Cache->Environment;
    const FOasisInfluenceData& Influence = Cache->Influence;
    const FOasisSpeciesField* S = Cache->Species.IsValidIndex(DebugSpeciesIndex) ? &Cache->Species[DebugSpeciesIndex] : nullptr;
    const auto OnTerrain = [&](const FVector2D& P, FVector& World)
    {
        if (T.NearestIndex(P) == INDEX_NONE) return false;
        World = FVector(P, T.Sample(T.HeightMap, P) + DebugHeight);
        return true;
    };
    const auto Point = [&](const FVector2D& P, FColor Color, float Size)
    {
        FVector World;
        if (OnTerrain(P, World)) DrawDebugPoint(GetWorld(), World, Size, Color, false, 0.f, 0);
    };
    const int32 Limit = FMath::Clamp(DebugMaxPoints, 1, 50000);
    if (Field >= EOasisDebugField::V23Coverage)
    {
        DrawV23Debug(Field, Limit);
        return;
    }
    if (Field == EOasisDebugField::ClusterCenters)
    {
        if (S)
            for (int32 I = 0; I < S->Centers.Num() && I < Limit; ++I) Point(S->Centers[I].Position, FColor::Magenta, 14.f);
        return;
    }
    if (Field == EOasisDebugField::ClusterBoundary)
    {
        constexpr int32 MaxSegments = 64;
        constexpr int32 MinSegments = 8;
        if (!S || S->Centers.Num() == 0 || Limit < MinSegments) return;
        const int32 ClusterCount = FMath::Min(S->Centers.Num(), Limit / MinSegments);
        const int32 Segments = FMath::Min(MaxSegments, Limit / ClusterCount);
        const float LegacyAspect = Cache->BuiltProfiles.IsValidIndex(DebugSpeciesIndex)
            ? OasisDistribution::Private::ClusterAspect(Cache->BuiltProfiles[DebugSpeciesIndex]) : .65f;
        const auto BoundaryPoint = [&](int32 Index, float Angle)
        {
            if (S->bUseClusters) return OasisClusters::BoundaryPoint(*S, Index, Angle);
            const FOasisClusterCenter& C = S->Centers[Index];
            return C.Position + FVector2D(FMath::Cos(Angle), LegacyAspect * FMath::Sin(Angle)).GetRotated(FMath::RadiansToDegrees(C.Rotation)) * C.Radius;
        };
        for (int32 I = 0; I < ClusterCount; ++I)
        {
            FVector Start;
            const bool bHasStart = OnTerrain(BoundaryPoint(I, 0.f), Start);
            FVector Previous = bHasStart ? Start : FVector::ZeroVector;
            bool bPrevious = bHasStart;
            const FColor Color = FLinearColor(float((I * 137) % 360), .8f, 1.f).HSVToLinearRGB().ToFColor(true);
            for (int32 J = 1; J <= Segments; ++J)
            {
                FVector Current = FVector::ZeroVector;
                const bool bCurrent = J == Segments ? bHasStart : OnTerrain(BoundaryPoint(I, 2.f * PI * J / Segments), Current);
                if (J == Segments && bHasStart) Current = Start;
                if (bPrevious && bCurrent) DrawDebugLine(GetWorld(), Previous, Current, Color, false, 0.f, 0, 4.f);
                Previous = Current;
                bPrevious = bCurrent;
            }
        }
        return;
    }
    if (Field == EOasisDebugField::AcceptedPoints)
    {
        if (Cache->Points.IsValidIndex(DebugSpeciesIndex))
        {
            const TArray<FOasisSamplePoint>& Points = Cache->Points[DebugSpeciesIndex];
            const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(Points.Num(), Limit));
            for (int32 I = 0; I < Points.Num(); I += Stride) Point(Points[I].Position, Heat(Points[I].Density), 8.f);
        }
        return;
    }
    const bool bHabitatField = IsHabitatDebugField(Field);
    const FOasisHabitatData& Habitat = Cache->Habitat;
    if (bHabitatField && (!Cache->BuiltHabitatSettings.MatchesGeneration(HabitatSettings) || !HasHabitatGrid(T, Habitat))) return;
    const FOasisHabitatPreferences* Preferences = Field == EOasisDebugField::SpeciesHabitatWeight && Cache->BuiltProfiles.IsValidIndex(DebugSpeciesIndex)
        ? &Cache->BuiltProfiles[DebugSpeciesIndex].HabitatPreferences : nullptr;
    if (Field == EOasisDebugField::SpeciesHabitatWeight && !Preferences) return;
    const TArray<float>* Values = nullptr;
    switch (Field)
    {
        case EOasisDebugField::WaterDistance: Values = &E.WaterDistance; break;
        case EOasisDebugField::Moisture: Values = &E.Moisture; break;
        case EOasisDebugField::Salinity: Values = &E.Salinity; break;
        case EOasisDebugField::Flooding: Values = &E.Flooding; break;
        case EOasisDebugField::TerrainWetness: Values = &E.TerrainWetness; break;
        case EOasisDebugField::Suitability: Values = S ? &S->Suitability : nullptr; break;
        case EOasisDebugField::Density: Values = S ? &S->Density : nullptr; break;
        case EOasisDebugField::OasisInfluence: Values = &Influence.OasisInfluence; break;
        case EOasisDebugField::LocalWaterInfluence: Values = &Influence.LocalWaterInfluence; break;
        case EOasisDebugField::GroundwaterInfluence: Values = &Influence.GroundwaterInfluence; break;
        case EOasisDebugField::TerrainInfluence: Values = &Influence.TerrainInfluence; break;
        case EOasisDebugField::VegetationPotential: Values = &Influence.VegetationPotential; break;
        case EOasisDebugField::Connectivity: Values = &Influence.Connectivity; break;
        case EOasisDebugField::EffectiveWaterDistance: Values = &Influence.EffectiveWaterDistance; break;
        case EOasisDebugField::ClusterMask: Values = S ? &S->ClusterMask : nullptr; break;
        case EOasisDebugField::Dispersal: Values = S ? &S->Dispersal : nullptr; break;
        case EOasisDebugField::Coverage: Values = S ? &S->Coverage : nullptr; break;
        default: break;
    }
    if (!bHabitatField && Field != EOasisDebugField::WaterMask && (!Values || Values->Num() != T.ValidMask.Num())) return;
    const bool bDistance = Field == EOasisDebugField::WaterDistance || Field == EOasisDebugField::EffectiveWaterDistance;
    const int32 Step = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(float(T.ValidMask.Num()) / Limit)));
    int32 Drawn = 0;
    for (int32 Y = 0; Y < T.Height && Drawn < Limit; Y += Step)
        for (int32 X = 0; X < T.Width && Drawn < Limit; X += Step)
        {
            const int32 I = Y * T.Width + X;
            if (!T.ValidMask[I]) continue;
            FColor Color;
            if (bHabitatField)
                Color = HabitatDebugColor(Field, Habitat, I, T.WaterMask[I] != 0, Preferences);
            else
            {
                const float V = Values ? (*Values)[I] : float(T.WaterMask[I]);
                Color = bDistance
                    ? (V < 0.f ? UnclassifiedColor : Heat(1.f - FMath::Exp(-V / FMath::Max(1.f, EnvironmentSettings.LakeRadius)))) : Heat(V);
            }
            DrawDebugPoint(GetWorld(), FVector(T.Position(I), T.HeightMap[I] + DebugHeight), 7.f, Color, false, 0.f, 0);
            ++Drawn;
        }
#endif
}

void AOasisEcologyActor::DrawV23Debug(EOasisDebugField Field, int32 Limit)
{
#if ENABLE_DRAW_DEBUG
    if (!V23Settings.bEnabled || !IsSpeciesCacheCurrent()) return;
    const auto& T = Cache->Terrain;
    const int32 Count = T.ValidMask.Num();
    const auto& V23 = Cache->V23;
    const FOasisV23SpeciesField* S = V23.Species.IsValidIndex(DebugSpeciesIndex) ? &V23.Species[DebugSpeciesIndex] : nullptr;
    const TArray<float>* Values = nullptr;
    if (Field >= EOasisDebugField::V23CanopyFVC)
    {
        if (!Cache->bInstancesMatchFields) return;
        if (Cache->V23DebugProjection[3].Num() != Count)
        {
            OasisVegetationCoverage::FGrid Grid;
            if (!OasisVegetationCoverage::Build(T, Cache->Environment, Cache->BuiltProfiles, V23Settings, Instances, Grid)) return;
            for (auto& Mask : Cache->V23DebugProjection) Mask.Init(0.f, Count);
            for (int32 J = 0; J < Grid.Total.Num(); ++J)
            {
                if (!Grid.Total[J]) continue;
                const int32 I = T.NearestIndex(Grid.Position(J));
                if (I == INDEX_NONE) continue;
                for (int32 L = 0; L < 3; ++L)
                    if ((Grid.Layers[J] & (1 << L)) != 0) Cache->V23DebugProjection[L][I] = 1.f;
                Cache->V23DebugProjection[3][I] = 1.f;
            }
        }
        Values = &Cache->V23DebugProjection[int32(Field) - int32(EOasisDebugField::V23CanopyFVC)];
    }
    else if (Field == EOasisDebugField::V23Level)
        Values = &V23.Levels[FMath::Clamp(int32(DebugPlantLevel), 0, 2)];
    else if (S)
    {
        switch (Field)
        {
        case EOasisDebugField::V23Coverage: Values = &S->Coverage; break;
        case EOasisDebugField::V23PatchArea: Values = &S->PatchArea; break;
        case EOasisDebugField::V23Roughness: Values = &S->Roughness; break;
        case EOasisDebugField::V23Fractal: Values = &S->Fractal; break;
        case EOasisDebugField::V23Classification: Values = &S->Classification; break;
        case EOasisDebugField::V23Threshold: Values = &S->Threshold; break;
        case EOasisDebugField::V23KernelInfluence: Values = &S->KernelInfluence; break;
        case EOasisDebugField::V23Interaction: Values = &S->KernelCoverage; break;
        case EOasisDebugField::V23Exclusion: Values = &S->Eligible; break;
        default: break;
        }
    }
    if (!Values || Values->Num() != Count) return;
    const int32 Step = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(float(Count) / Limit)));
    const FOasisSpeciesProfile* P = SpeciesProfiles.IsValidIndex(DebugSpeciesIndex) ? &SpeciesProfiles[DebugSpeciesIndex] : nullptr;
    int32 Drawn = 0;
    for (int32 Y = 0; Y < T.Height && Drawn < Limit; Y += Step)
        for (int32 X = 0; X < T.Width && Drawn < Limit; X += Step)
        {
            const int32 I = Y * T.Width + X;
            if (!T.ValidMask[I]) continue;
            float V = (*Values)[I];
            if (Field == EOasisDebugField::V23PatchArea && P) V /= FMath::Max(1.f, P->V23.PatchAreaMax);
            if (Field == EOasisDebugField::V23Interaction && S && S->Coverage.IsValidIndex(I)) V -= S->Coverage[I];
            FColor Color = Heat(V);
            if (T.WaterMask[I]) Color = FColor(18, 80, 129);
            else if (Field == EOasisDebugField::V23KernelInfluence || Field == EOasisDebugField::V23Interaction)
                Color = FLinearColor::LerpUsingHSV(FLinearColor(.3f, .3f, .3f), V >= 0.f ? FLinearColor::Green : FLinearColor::Red,
                    FMath::Min(1.f, FMath::Abs(V))).ToFColor(true);
            else if (Field == EOasisDebugField::V23Exclusion && V <= 0.f && S && P)
            {
                const auto Range = OasisDistribution::Private::SlopeRange(*P);
                Color = (T.SlopeMap[I] < Range.X || T.SlopeMap[I] > Range.Y) ? FColor(246, 143, 38)
                    : (S->Factors[1].IsValidIndex(I) && S->Factors[1][I] < P->MinSuitability ? FColor(180, 88, 211) : FColor(91, 91, 91));
            }
            DrawDebugPoint(GetWorld(), FVector(T.Position(I), T.HeightMap[I] + DebugHeight), 7.f, Color, false, 0.f, 0);
            ++Drawn;
        }
#endif
}

void AOasisEcologyActor::ExportDebugCSV()
{
    if (!Cache.IsValid()) { Report(TEXT("Generate fields before exporting debug data.")); return; }
    const FString MapName = FPaths::GetCleanFilename(GetOutermost()->GetName());
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("OasisEcology"), MapName, GetName()));
    if (!IFileManager::Get().MakeDirectory(*Dir, true)) { Report(TEXT("Could not create CSV export directory.")); return; }
    const FOasisTerrainData& T = Cache->Terrain;
    const FOasisEnvironmentField& E = Cache->Environment;
    TUniquePtr<FArchive> File(IFileManager::Get().CreateFileWriter(*FPaths::Combine(Dir, TEXT("Fields.csv"))));
    if (!File) { Report(TEXT("Could not open Fields.csv.")); return; }
    FString Text = TEXT("cell_x,cell_y,world_x_cm,world_y_cm,height_cm,slope_deg,normal_x,normal_y,normal_z,aspect_deg,curvature,flow_to,flow_accumulation,twi,closed_sink,water_mask,water_distance_cm,moisture,salinity,flooding,flood_class,groundwater,terrain_wetness,poor_drainage,solar_exposure");
    TArray<int32> Columns;
    for (int32 I = 0; I < Cache->Species.Num(); ++I)
    {
        if (!SpeciesProfiles.IsValidIndex(I) || Cache->Species[I].Suitability.Num() != T.ValidMask.Num()) continue;
        FString Name = SpeciesProfiles[I].SpeciesName.ToString();
        Name.ReplaceInline(TEXT("\""), TEXT("\"\""));
        Name.ReplaceInline(TEXT("\n"), TEXT(" "));
        Name.ReplaceInline(TEXT("\r"), TEXT(" "));
        Text += FString::Printf(TEXT(",\"%d_%s_suitability\",\"%d_%s_density\""), I, *Name, I, *Name);
        Columns.Add(I);
    }
    Text += TEXT("\n");
    for (int32 I = 0; I < T.ValidMask.Num(); ++I)
    {
        if (!T.ValidMask[I]) continue;
        const FVector2D P = T.Position(I);
        const FVector N = T.NormalMap[I];
        Text += FString::Printf(TEXT("%d,%d,%.2f,%.2f,%.3f,%.4f,%.5f,%.5f,%.5f,%.4f,%.5f,%d,%.0f,%.5f,%d,%d,%.3f,%.5f,%.5f,%.5f,%d,%.5f,%.5f,%.5f,%.5f"),
            I % T.Width, I / T.Width, P.X, P.Y, T.HeightMap[I], T.SlopeMap[I], N.X, N.Y, N.Z, T.AspectMap[I], T.CurvatureMap[I],
            T.FlowDirection[I], T.FlowAccumulationMap[I], T.TWIMap[I], T.ClosedSinkMask[I], T.WaterMask[I], E.WaterDistance[I],
            E.Moisture[I], E.Salinity[I], E.Flooding[I], E.FloodClass[I], E.GroundwaterPotential[I], E.TerrainWetness[I], E.PoorDrainage[I], E.SolarExposure[I]);
        for (int32 Column : Columns)
        {
            const FOasisSpeciesField& S = Cache->Species[Column];
            Text += FString::Printf(TEXT(",%.6f,"), S.Suitability[I]);
            if (S.Density.IsValidIndex(I)) Text += FString::Printf(TEXT("%.6f"), S.Density[I]);
        }
        Text += TEXT("\n");
        if (Text.Len() > 65536) FlushText(*File, Text);
    }
    FlushText(*File, Text);
    bool bOk = File->Close() && !File->IsError();
    File.Reset(IFileManager::Get().CreateFileWriter(*FPaths::Combine(Dir, TEXT("Placement.csv"))));
    if (!File) { Report(TEXT("Could not open Placement.csv.")); return; }
    Text = TEXT("kind,species,cluster,world_x_cm,world_y_cm,height_cm,suitability,density,radius_cm,rotation_rad\n");
    for (int32 I = 0; I < Cache->Species.Num(); ++I)
    {
        for (int32 J = 0; J < Cache->Species[I].Centers.Num(); ++J)
        {
            const FOasisClusterCenter& C = Cache->Species[I].Centers[J];
            Text += FString::Printf(TEXT("cluster,%d,%d,%.3f,%.3f,%.3f,,,%.3f,%.5f\n"), I, J, C.Position.X, C.Position.Y, T.Sample(T.HeightMap, C.Position), C.Radius, C.Rotation);
        }
        if (!Cache->Points.IsValidIndex(I)) continue;
        for (const FOasisSamplePoint& P : Cache->Points[I])
        {
            Text += FString::Printf(TEXT("accepted,%d,%d,%.3f,%.3f,%.3f,%.6f,%.6f,,\n"), I, P.ClusterId, P.Position.X, P.Position.Y, T.Sample(T.HeightMap, P.Position), P.Suitability, P.Density);
            if (Text.Len() > 65536) FlushText(*File, Text);
        }
    }
    FlushText(*File, Text);
    bOk = File->Close() && !File->IsError() && bOk;
    if (!bOk) { Report(TEXT("CSV export failed while writing.")); return; }

    const int32 TileW = FMath::Min(640, T.Width), TileH = FMath::Min(640, T.Height);
    const int32 W = TileW * 3, H = TileH * 2;
    TArray<FColor> Pixels;
    Pixels.Init(FColor::Black, W * H);
    const TArray<float>* Values[] = {nullptr, &E.WaterDistance, &E.Moisture, &E.Salinity, &E.Flooding, &E.TerrainWetness};
    for (int32 Tile = 0; Tile < 6; ++Tile)
        for (int32 Y = 0; Y < TileH; ++Y)
            for (int32 X = 0; X < TileW; ++X)
            {
                const int32 I = ((TileH - 1 - Y) * T.Height / TileH) * T.Width + X * T.Width / TileW;
                if (!T.ValidMask[I]) continue;
                float V = Values[Tile] ? (*Values[Tile])[I] : float(T.WaterMask[I]);
                if (Tile == 1) V = V < 0.f ? 1.f : 1.f - FMath::Exp(-V / FMath::Max(1.f, EnvironmentSettings.LakeRadius));
                const int32 J = (Y + (Tile / 3) * TileH) * W + X + (Tile % 3) * TileW;
                Pixels[J] = Heat(V);
            }
    TArray<uint8> PNG;
    FImageUtils::CompressImageArray(W, H, Pixels, PNG);
    const bool bImage = PNG.Num() > 0 && FFileHelper::SaveArrayToFile(PNG, *FPaths::Combine(Dir, TEXT("Environment.png")));
    Report(FString::Printf(TEXT("Debug CSV%s: %s"), bImage ? TEXT(" and environment heatmap") : TEXT(" (heatmap export failed)"), *Dir));
}

bool AOasisEcologyActor::ExportHabitatDiagnostics()
{
    if (!Cache.IsValid() || !Cache->BuiltHabitatSettings.MatchesGeneration(HabitatSettings))
    {
        Report(TEXT("Generate fields with the current habitat settings before exporting diagnostics."));
        return false;
    }
    const FOasisTerrainData& T = Cache->Terrain;
    const FOasisEnvironmentField& E = Cache->Environment;
    const bool bEnabled = HabitatSettings.EnableHabitatClassification;
    FOasisHabitatData Baseline;
    if (!bEnabled) OasisHabitat::Build(T, E, HabitatSettings, Baseline);
    const FOasisHabitatData& Habitat = bEnabled ? Cache->Habitat : Baseline;
    if (!HasHabitatGrid(T, Habitat)) { Report(TEXT("Habitat grid is unavailable.")); return false; }

    const FString MapName = FPaths::GetCleanFilename(GetOutermost()->GetName());
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("OasisEcology"),
        MapName, GetName(), bEnabled ? TEXT("HabitatEnabled") : TEXT("HabitatBaseline")));
    IFileManager& Files = IFileManager::Get();
    if (!Files.MakeDirectory(*Dir, true)) { Report(TEXT("Could not create habitat diagnostics directory.")); return false; }
    const auto OpenCsv = [&](const TCHAR* Name) { return Files.CreateFileWriter(*FPaths::Combine(Dir, Name)); };
    const auto SaveCsv = [&](const FString& Text, const TCHAR* Name)
    {
        return FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Dir, Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    };

    TUniquePtr<FArchive> File(OpenCsv(TEXT("HabitatGrid.csv")));
    if (!File) { Report(TEXT("Could not open HabitatGrid.csv.")); return false; }
    FString Text = TEXT("cell_x,cell_y,world_x_cm,world_y_cm,height_cm,permanent_water,moisture,salinity,groundwater,primary_habitat,wetland_weight,moist_transition_weight,oasis_core_weight,saline_transition_weight,arid_fringe_weight\n");
    int32 GridCounts[OasisHabitatCount + 1] = {};
    double GridArea[OasisHabitatCount + 1] = {};
    const double CellAreaM2 = FMath::Square(double(T.CellSize) / 100.0);
    int32 ValidCells = 0, WaterCells = 0;
    double WaterAreaM2 = 0.0;
    for (int32 I = 0; I < T.ValidMask.Num(); ++I)
    {
        if (!T.ValidMask[I]) continue;
        const int32 X = I % T.Width, Y = I / T.Width;
        const double Area = CellAreaM2 * (X == 0 || X == T.Width - 1 ? .5 : 1.0) * (Y == 0 || Y == T.Height - 1 ? .5 : 1.0);
        const bool bWater = T.WaterMask[I] != 0;
        const FOasisHabitatCell& Cell = Habitat.Cells[I];
        const int32 H = HabitatIndex(Cell.Primary);
        ++ValidCells;
        if (bWater) { ++WaterCells; WaterAreaM2 += Area; }
        else { ++GridCounts[H]; GridArea[H] += Area; }
        const FVector2D P = T.Position(I);
        Text += FString::Printf(TEXT("%d,%d,%.6f,%.6f,%.6f,%d,%.6f,%.6f,%.6f,%s,%.6f,%.6f,%.6f,%.6f,%.6f\n"),
            X, Y, P.X, P.Y, T.HeightMap[I], int32(bWater), Habitat.Moisture[I], Habitat.Salinity[I], Habitat.Groundwater[I], HabitatName(H),
            Cell.Weights[0], Cell.Weights[1], Cell.Weights[2], Cell.Weights[3], Cell.Weights[4]);
        if (Text.Len() > 65536) FlushText(*File, Text);
    }
    FlushText(*File, Text);
    bool bOk = File->Close() && !File->IsError();
    File.Reset(OpenCsv(TEXT("HabitatInstances.csv")));
    if (!File) { Report(TEXT("Could not open HabitatInstances.csv.")); return false; }
    Text = TEXT("instance_index,species_id,species_name,cluster_id,world_x_cm,world_y_cm,world_z_cm,pitch_deg,yaw_deg,roll_deg,scale_x,scale_y,scale_z,suitability,density,permanent_water,has_field_sample,primary_habitat,moisture,salinity,groundwater\n");
    TArray<FSpeciesHabitatStats> SpeciesStats;
    SpeciesStats.SetNum(SpeciesProfiles.Num());
    TArray<FString> SpeciesNames;
    for (const FOasisSpeciesProfile& Profile : SpeciesProfiles) SpeciesNames.Add(CsvSpeciesName(Profile));
    const FString UnknownSpecies = TEXT("\"Unknown\"");
    int32 TotalWaterHits = 0, TotalFieldSamples = 0, UnknownInstances = 0;
    for (int32 I = 0; I < Instances.Num(); ++I)
    {
        const FOasisInstanceData& Instance = Instances[I];
        const FVector2D P(Instance.Location);
        const int32 Index = T.NearestIndex(P);
        const bool bHasSample = Index != INDEX_NONE;
        const bool bWater = OasisPipeline::InPermanentWater(E, P);
        const bool bKnownSpecies = SpeciesStats.IsValidIndex(Instance.SpeciesId);
        const int32 H = bHasSample && !bWater ? HabitatIndex(Habitat.Cells[Index].Primary) : OasisHabitatCount;
        const float Moisture = bHasSample ? T.Sample(Habitat.Moisture, P) : 0.f;
        const float Salinity = bHasSample ? T.Sample(Habitat.Salinity, P) : 0.f;
        const float Groundwater = bHasSample ? T.Sample(Habitat.Groundwater, P) : 0.f;
        if (bWater) ++TotalWaterHits;
        if (bHasSample) ++TotalFieldSamples;
        if (bKnownSpecies)
        {
            FSpeciesHabitatStats& Stats = SpeciesStats[Instance.SpeciesId];
            ++Stats.Count;
            ++Stats.ByHabitat[H];
            if (bWater) ++Stats.WaterHits;
            if (bHasSample)
            {
                ++Stats.FieldSamples;
                Stats.MoistureSum += Moisture;
                Stats.SalinitySum += Salinity;
                Stats.GroundwaterSum += Groundwater;
            }
        }
        else ++UnknownInstances;

        const FVector& L = Instance.Location;
        const FRotator& R = Instance.Rotation;
        const FVector& Scale = Instance.Scale;
        const FString& SpeciesName = bKnownSpecies ? SpeciesNames[Instance.SpeciesId] : UnknownSpecies;
        Text += FString::Printf(TEXT("%d,%d,%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%s,"),
            I, Instance.SpeciesId, *SpeciesName, Instance.ClusterId, L.X, L.Y, L.Z, R.Pitch, R.Yaw, R.Roll,
            Scale.X, Scale.Y, Scale.Z, Instance.Suitability, Instance.Density, int32(bWater), int32(bHasSample), HabitatName(H));
        Text += bHasSample ? FString::Printf(TEXT("%.6f,%.6f,%.6f\n"), Moisture, Salinity, Groundwater) : TEXT(",,\n");
        if (Text.Len() > 65536) FlushText(*File, Text);
    }
    FlushText(*File, Text);
    bOk = File->Close() && !File->IsError() && bOk;
    File.Reset();

    Text = TEXT("species_id,species_name,instance_count,field_sample_count,permanent_water_hits,wetland_count,moist_transition_count,oasis_core_count,saline_transition_count,arid_fringe_count,unclassified_count,mean_moisture,mean_salinity,mean_groundwater\n");
    for (int32 I = 0; I < SpeciesStats.Num(); ++I)
    {
        const FSpeciesHabitatStats& Stats = SpeciesStats[I];
        Text += FString::Printf(TEXT("%d,%s,%d,%d,%d"), I, *SpeciesNames[I], Stats.Count, Stats.FieldSamples, Stats.WaterHits);
        for (int32 Count : Stats.ByHabitat) Text += FString::Printf(TEXT(",%d"), Count);
        const double N = Stats.FieldSamples;
        Text += N > 0.0 ? FString::Printf(TEXT(",%.6f,%.6f,%.6f\n"), Stats.MoistureSum / N, Stats.SalinitySum / N, Stats.GroundwaterSum / N) : TEXT(",,,\n");
    }
    bOk = SaveCsv(Text, TEXT("HabitatSpecies.csv")) && bOk;
    Text = TEXT("primary_habitat,grid_sample_count,approx_area_m2,color_hex\n");
    for (int32 H = 0; H <= OasisHabitatCount; ++H)
    {
        const FColor Color = H < OasisHabitatCount ? HabitatColors[H] : UnclassifiedColor;
        Text += FString::Printf(TEXT("%s,%d,%.6f,#%02X%02X%02X\n"), HabitatName(H), GridCounts[H], GridArea[H], uint32(Color.R), uint32(Color.G), uint32(Color.B));
    }
    Text += FString::Printf(TEXT("PermanentWater,%d,%.6f,#%02X%02X%02X\n"), WaterCells, WaterAreaM2,
        uint32(PermanentWaterColor.R), uint32(PermanentWaterColor.G), uint32(PermanentWaterColor.B));
    bOk = SaveCsv(Text, TEXT("HabitatAreas.csv")) && bOk;
    Text = TEXT("habitat_classification_enabled,seed,generation_seconds,grid_width,grid_height,cell_size_cm,valid_grid_samples,water_grid_samples,instance_count,field_sample_count,permanent_water_hits,unknown_species_instances,area_method\n");
    Text += FString::Printf(TEXT("%d,%d,%.6f,%d,%d,%.6f,%d,%d,%d,%d,%d,%d,rectangular_boundary_half_weight_per_axis\n"),
        int32(bEnabled), Seed, LastGenerationSeconds, T.Width, T.Height, T.CellSize, ValidCells, WaterCells, Instances.Num(),
        TotalFieldSamples, TotalWaterHits, UnknownInstances);
    bOk = SaveCsv(Text, TEXT("HabitatRun.csv")) && bOk;
    if (!bOk) { Report(TEXT("Habitat CSV export failed while writing.")); return false; }

    bOk = SaveHabitatPNG(FPaths::Combine(Dir, TEXT("HabitatMoisture.png")), T, Habitat, EOasisDebugField::HabitatMoisture);
    bOk = SaveHabitatPNG(FPaths::Combine(Dir, TEXT("HabitatSalinity.png")), T, Habitat, EOasisDebugField::HabitatSalinity) && bOk;
    bOk = SaveHabitatPNG(FPaths::Combine(Dir, TEXT("HabitatGroundwater.png")), T, Habitat, EOasisDebugField::HabitatGroundwater) && bOk;
    bOk = SaveHabitatPNG(FPaths::Combine(Dir, TEXT("HabitatClassification.png")), T, Habitat, EOasisDebugField::PrimaryHabitat) && bOk;
    Report(FString::Printf(TEXT("Habitat diagnostics%s: %s"), bOk ? TEXT("") : TEXT(" (PNG export failed)"), *Dir));
    return bOk;
}
