#include "OasisEcologyActor.h"
#include "OasisClusters.h"
#include "OasisFractalDistribution.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "OasisWaterSource.h"
#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "LandscapeProxy.h"
#include "UObject/Class.h"

namespace
{
    int32 LayerOrder(EOasisClusterLayer Layer)
    {
        switch (Layer)
        {
        case EOasisClusterLayer::Canopy: return 0;
        case EOasisClusterLayer::Shrub: return 1;
        case EOasisClusterLayer::Wetland: return 1;
        case EOasisClusterLayer::GroundCover: return 3;
        default: return 2;
        }
    }

    TArray<int32> SpeciesOrder(const TArray<FOasisSpeciesProfile>& Profiles, bool bLayered)
    {
        TArray<int32> Order;
        Order.Reserve(Profiles.Num());
        for (int32 I = 0; I < Profiles.Num(); ++I) Order.Add(I);
        if (bLayered)
            Order.Sort([&Profiles](int32 A, int32 B)
            {
                const int32 LA = LayerOrder(Profiles[A].ClusterProfile.Layer);
                const int32 LB = LayerOrder(Profiles[B].ClusterProfile.Layer);
                if (LA != LB) return LA < LB;
                const int32 Compare = Profiles[A].SpeciesName.ToString().Compare(Profiles[B].SpeciesName.ToString());
                return Compare == 0 ? A < B : Compare < 0;
            });
        return Order;
    }
}

AOasisEcologyActor::AOasisEcologyActor()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("OasisRoot")));
    GetRootComponent()->SetMobility(EComponentMobility::Static);
    PrimaryActorTick.bCanEverTick = true;
    MakeDefaultOasisSpecies(SpeciesProfiles);
}

void AOasisEcologyActor::Report(const FString& Text)
{
    GenerationStats = Text;
    UE_LOG(LogTemp, Display, TEXT("Oasis Ecology: %s"), *Text);
}

bool AOasisEcologyActor::IsGenerationCacheCurrent() const
{
    if (!Cache.IsValid() || !HabitatSettings.MatchesGeneration(Cache->BuiltHabitatSettings)
        || !InfluenceSettings.MatchesGeneration(Cache->BuiltInfluenceSettings)
        || SampleSpacing != Cache->BuiltSampleSpacing || MaxTerrainCells != Cache->BuiltMaxTerrainCells
        || Landscape != Cache->BuiltLandscape.Get() || WaterSources.Num() != Cache->BuiltWaterSources.Num()
        || !FOasisEnvironmentSettings::StaticStruct()->CompareScriptStruct(&EnvironmentSettings, &Cache->BuiltEnvironmentSettings, 0)) return false;
    for (int32 I = 0; I < WaterSources.Num(); ++I)
        if (WaterSources[I] != Cache->BuiltWaterSources[I].Get()) return false;
    if (Cache->BuiltV23Settings.bEnabled != V23Settings.bEnabled || Cache->BuiltV24Settings.Mode != V24Settings.Mode) return false;
    if ((V24Settings.Mode != EOasisV24Mode::Disabled || V23Settings.bEnabled || InfluenceSettings.bEnabled || ClusterSettings.bEnabled) && !HabitatSettings.EnableHabitatClassification)
    {
        if (!Cache->bHabitatCached) return false;
        FOasisHabitatSettings Current = HabitatSettings;
        FOasisHabitatSettings Built = Cache->BuiltHabitatSettings;
        Current.EnableHabitatClassification = Built.EnableHabitatClassification = true;
        return Current.MatchesGeneration(Built);
    }
    return true;
}

bool AOasisEcologyActor::IsSpeciesCacheCurrent() const
{
    if (!IsGenerationCacheCurrent() || !Cache->bHasSuitability
        || !ClusterSettings.MatchesGeneration(Cache->BuiltClusterSettings)
        || Cache->BuiltProfiles.Num() != SpeciesProfiles.Num()) return false;
    if (V24Settings.Mode != EOasisV24Mode::Disabled &&
        !FOasisV24Settings::StaticStruct()->CompareScriptStruct(&Cache->BuiltV24Settings, &V24Settings, 0)) return false;
    if (V23Settings.bEnabled && (Cache->V23FieldSeed != Seed ||
        !FOasisV23Settings::StaticStruct()->CompareScriptStruct(&Cache->BuiltV23Settings, &V23Settings, 0))) return false;
    for (int32 I = 0; I < SpeciesProfiles.Num(); ++I)
        if (!FOasisSpeciesProfile::StaticStruct()->CompareScriptStruct(&Cache->BuiltProfiles[I], &SpeciesProfiles[I], 0)) return false;
    return true;
}

void AOasisEcologyActor::GenerateEnvironmentFields()
{
    const double Start = FPlatformTime::Seconds();
    LastGenerationSeconds = 0.f;
    Cache.Reset();
    if (!GetWorld()) return;
    ALandscapeProxy* Target = Landscape;
    if (!IsValid(Target))
    {
        float BestDistance = MAX_flt;
        for (TActorIterator<ALandscapeProxy> It(GetWorld()); It; ++It)
        {
            const float D = FVector::DistSquared2D(GetActorLocation(), It->GetActorLocation());
            if (D < BestDistance) { BestDistance = D; Target = *It; }
        }
    }
    TArray<AOasisWaterSourceActor*> Sources = WaterSources;
    if (!Sources.Num())
        for (TActorIterator<AOasisWaterSourceActor> It(GetWorld()); It; ++It) Sources.Add(*It);
    Sources.RemoveAll([this](AOasisWaterSourceActor* Source) { return !IsValid(Source) || Source->GetWorld() != GetWorld(); });
    Sources.Sort([](const AOasisWaterSourceActor& A, const AOasisWaterSourceActor& B) { return A.GetPathName() < B.GetPathName(); });
    if (IsValid(Target) && Target->GetWorld() != GetWorld()) Target = nullptr;
    FString Error;
    TSharedPtr<FOasisEcologyCache> NewCache = MakeShareable(new FOasisEcologyCache());
    if (!OasisPipeline::SampleTerrain(Target, SampleSpacing, MaxTerrainCells, NewCache->Terrain, Error))
    {
        Report(Error);
        return;
    }
    OasisPipeline::DescribeTerrain(NewCache->Terrain);
    OasisPipeline::BuildEnvironment(NewCache->Terrain, Sources, EnvironmentSettings, NewCache->Environment);
    NewCache->BuiltHabitatSettings = HabitatSettings;
    NewCache->BuiltInfluenceSettings = InfluenceSettings;
    NewCache->BuiltEnvironmentSettings = EnvironmentSettings;
    NewCache->BuiltLandscape = Landscape;
    for (AOasisWaterSourceActor* Source : WaterSources) NewCache->BuiltWaterSources.Add(Source);
    NewCache->BuiltSampleSpacing = SampleSpacing;
    NewCache->BuiltMaxTerrainCells = MaxTerrainCells;
    NewCache->BuiltV23Settings = V23Settings;
    const bool bV24 = V24Settings.Mode != EOasisV24Mode::Disabled;
    NewCache->BuiltV24Settings = V24Settings;
    NewCache->bHabitatCached = bV24 || V23Settings.bEnabled || HabitatSettings.EnableHabitatClassification || InfluenceSettings.bEnabled || ClusterSettings.bEnabled;
    if (NewCache->bHabitatCached)
    {
        FOasisHabitatSettings Active = HabitatSettings;
        if (bV24) Active.EnableHabitatClassification = true;
        OasisHabitat::Build(NewCache->Terrain, NewCache->Environment, Active, NewCache->Habitat);
    }
    if (InfluenceSettings.bEnabled || V23Settings.bEnabled || bV24)
    {
        FOasisInfluenceSettings Active = InfluenceSettings;
        Active.bEnabled = true;
        OasisInfluence::Build(NewCache->Terrain, NewCache->Environment, NewCache->Habitat, Active, NewCache->Influence);
    }
    NewCache->EnvironmentSeconds = FPlatformTime::Seconds() - Start;
    Cache = NewCache;
    int32 WaterCells = 0;
    for (uint8 Cell : Cache->Terrain.WaterMask) WaterCells += Cell;
    Report(FString::Printf(TEXT("Grid %dx%d | water sources %d | permanent water cells %d | %s"), Cache->Terrain.Width,
        Cache->Terrain.Height, Cache->Environment.WaterShapes.Num(), WaterCells,
        Cache->Terrain.NativeHeight.Num() ? TEXT("native Landscape heights") : TEXT("cached collision grid")));
}

void AOasisEcologyActor::GenerateSpeciesSuitability()
{
    if (!IsGenerationCacheCurrent()) GenerateEnvironmentFields();
    if (!Cache.IsValid()) return;
    const double Start = FPlatformTime::Seconds();
    Cache->Species.Reset();
    Cache->Species.SetNum(SpeciesProfiles.Num());
    Cache->Points.Reset();
    Cache->bHasDensity = false;
    Cache->bInstancesMatchFields = false;
    Cache->BuiltProfiles = SpeciesProfiles;
    Cache->BuiltClusterSettings = ClusterSettings;
    Cache->BuiltV23Settings = V23Settings;
    Cache->V23 = FOasisV23Result();
    Cache->V23FieldSeed = Seed;
    if (V24Settings.Mode != EOasisV24Mode::Disabled)
    {
        Cache->BuiltV24Settings = V24Settings;
        Cache->V24 = FOasisV24Result();
        Cache->bHasSuitability = OasisV24::BuildFields(*Cache, SpeciesProfiles, V24Settings, Cache->V24);
        Cache->SuitabilitySeconds = FPlatformTime::Seconds() - Start;
        Report(Cache->bHasSuitability ? FString::Printf(TEXT("V2.4 species fields: %dx%d independent simulation grid."), Cache->V24.W, Cache->V24.H) : TEXT("Cannot build the V2.4 simulation grid; check terrain and grid budget."));
        return;
    }
    const bool bExtended = V23Settings.bEnabled || ClusterSettings.bEnabled || InfluenceSettings.bEnabled;
    const FOasisHabitatData* Habitat = (HabitatSettings.EnableHabitatClassification || bExtended) ? &Cache->Habitat : nullptr;
    const FOasisInfluenceData* Influence = (InfluenceSettings.bEnabled || V23Settings.bEnabled) ? &Cache->Influence : nullptr;
    for (int32 I = 0; I < SpeciesProfiles.Num(); ++I)
    {
        if (bExtended) OasisClusters::BuildSuitability(Cache->Terrain, Cache->Environment, Habitat, Influence, SpeciesProfiles[I], Cache->Species[I]);
        else OasisDistribution::BuildSuitability(Cache->Terrain, Cache->Environment, SpeciesProfiles[I], Cache->Species[I], Habitat);
    }
    Cache->bHasSuitability = true;
    Cache->SuitabilitySeconds = FPlatformTime::Seconds() - Start;
    if (V23Settings.bEnabled) OasisV23::BuildFields(*Cache, SpeciesProfiles, V23Settings, Seed, Cache->V23);
    Report(FString::Printf(TEXT("Built %d species suitability fields."), SpeciesProfiles.Num()));
}

void AOasisEcologyActor::GenerateClusters()
{
    const bool bV24 = V24Settings.Mode != EOasisV24Mode::Disabled;
    // A new solve always starts from the unshaded carrying-capacity field.
    if (!IsSpeciesCacheCurrent() || (bV24 && Cache->bHasDensity)) GenerateSpeciesSuitability();
    if (!Cache.IsValid() || !Cache->bHasSuitability) return;
    Cache->Points.Reset();
    Cache->Points.SetNum(SpeciesProfiles.Num());
    Cache->bInstancesMatchFields = false;
    Cache->BuiltSeed = Seed;
    Cache->CenterSeconds = Cache->BoundarySeconds = 0;
    if (bV24)
    {
        auto& V = Cache->V24;
        OasisV24::Woody(*Cache, SpeciesProfiles, V24Settings, Seed, V);
        if (V24Settings.Mode == EOasisV24Mode::Ground || V24Settings.Mode == EOasisV24Mode::Full)
            OasisV24::GroundCA(*Cache, SpeciesProfiles, V24Settings, Seed, V);
        OasisV24::PlaceGround(*Cache, SpeciesProfiles, V24Settings, Seed, V);
        Cache->bHasDensity = true;
        Report(FString::Printf(TEXT("V2.4: community placement ready, %d ground iterations."), V.Iterations));
        return;
    }
    if (V23Settings.bEnabled)
    {
        OasisV23::GenerateLevels(*Cache, SpeciesProfiles, V23Settings, Seed);
        Cache->bHasDensity = Cache->V23.bPointsReady;
        Report(TEXT("Built V2.3 fractal classifications; no ellipse cluster mask was generated."));
        return;
    }
    TArray<const FOasisSpeciesField*> Guides;
    int32 Centers = 0;
    for (int32 I : SpeciesOrder(SpeciesProfiles, ClusterSettings.bEnabled))
    {
        FOasisSpeciesField& Field = Cache->Species[I];
        if (ClusterSettings.bEnabled)
        {
            OasisClusters::Build(Cache->Terrain, Cache->Environment, Cache->Habitat,
                InfluenceSettings.bEnabled ? &Cache->Influence : nullptr, SpeciesProfiles[I], ClusterSettings, Seed, Guides, Field);
            Cache->CenterSeconds += Field.CenterSeconds;
            Cache->BoundarySeconds += Field.BoundarySeconds;
            Guides.Add(&Field);
        }
        else
        {
            const double Start = FPlatformTime::Seconds();
            OasisDistribution::BuildDensity(Cache->Terrain, Cache->Environment, SpeciesProfiles[I], Seed, Field);
            Cache->BoundarySeconds += FPlatformTime::Seconds() - Start;
        }
        Centers += Field.Centers.Num();
    }
    Cache->bHasDensity = true;
    Report(FString::Printf(TEXT("Built %d density fields and %d cluster centers."), SpeciesProfiles.Num(), Centers));
}

void AOasisEcologyActor::GenerateVegetation()
{
    const double Start = FPlatformTime::Seconds();
    if (!IsSpeciesCacheCurrent() || !Cache->bHasDensity || Cache->BuiltSeed != Seed) GenerateClusters();
    if (!Cache.IsValid() || !Cache->bHasDensity) return;
    Cache->SamplingSeconds = Cache->FilterSeconds = Cache->HISMSeconds = 0;
    Modify();
    ClearSpecies(INDEX_NONE);
    for (int32 I : SpeciesOrder(SpeciesProfiles, !V23Settings.bEnabled && ClusterSettings.bEnabled)) SpawnSpecies(I);
    for (auto& LayerMask : Cache->V23DebugProjection) LayerMask.Reset();
    MarkPackageDirty();
    Cache->bInstancesMatchFields = true;
    LastGenerationSeconds = float(FPlatformTime::Seconds() - Start);
    Report(FString::Printf(TEXT("Generated %d HISM instances in %d components."), Instances.Num(), GeneratedComponents.Num()));
}

void AOasisEcologyActor::GenerateSelectedSpecies()
{
    const double Start = FPlatformTime::Seconds();
    if (!SpeciesProfiles.IsValidIndex(SelectedSpeciesIndex)) { Report(TEXT("Selected Species Index is out of range.")); return; }
    const int32 I = SelectedSpeciesIndex;
    if (V24Settings.Mode != EOasisV24Mode::Disabled || V23Settings.bEnabled)
    {
        GenerateVegetation();
        return;
    }
    if (ClusterSettings.bEnabled || InfluenceSettings.bEnabled)
    {
        if (!IsSpeciesCacheCurrent() || !Cache->bHasDensity || Cache->BuiltSeed != Seed) GenerateClusters();
        if (!Cache.IsValid()) return;
    }
    else
    {
        if (!IsGenerationCacheCurrent()) GenerateEnvironmentFields();
        if (!Cache.IsValid()) return;
        Cache->Species.SetNum(SpeciesProfiles.Num());
        Cache->Points.SetNum(SpeciesProfiles.Num());
        const FOasisHabitatData* Habitat = HabitatSettings.EnableHabitatClassification ? &Cache->Habitat : nullptr;
        OasisDistribution::BuildSuitability(Cache->Terrain, Cache->Environment, SpeciesProfiles[I], Cache->Species[I], Habitat);
        OasisDistribution::BuildDensity(Cache->Terrain, Cache->Environment, SpeciesProfiles[I], Seed, Cache->Species[I]);
        Cache->bHasDensity = false;
    }
    Cache->bInstancesMatchFields = false;
    Modify();
    ClearSpecies(I);
    SpawnSpecies(I);
    MarkPackageDirty();
    LastGenerationSeconds = float(FPlatformTime::Seconds() - Start);
    Report(FString::Printf(TEXT("%s: %d accepted points | %d total HISM instances."), *SpeciesProfiles[I].SpeciesName.ToString(), Cache->Points[I].Num(), Instances.Num()));
}

void AOasisEcologyActor::GenerateAll()
{
    const double Start = FPlatformTime::Seconds();
    GenerateEnvironmentFields();
    if (!Cache.IsValid()) return;
    GenerateSpeciesSuitability();
    GenerateClusters();
    GenerateVegetation();
    LastGenerationSeconds = float(FPlatformTime::Seconds() - Start);
}

void AOasisEcologyActor::ClearGeneratedVegetation()
{
    Modify();
    ClearSpecies(INDEX_NONE);
    if (Cache.IsValid())
    {
        Cache->bInstancesMatchFields = false;
        if (V24Settings.Mode != EOasisV24Mode::Disabled)
        {
            Cache->bHasDensity = Cache->bHasSuitability = false;
            Cache->V24 = FOasisV24Result();
        }
        if (V23Settings.bEnabled)
        {
            Cache->bHasDensity = false;
            Cache->V23.bPointsReady = false;
        }
        for (auto& Points : Cache->Points) Points.Reset();
    }
    MarkPackageDirty();
    Report(TEXT("Cleared generated Oasis Ecology components only."));
}
