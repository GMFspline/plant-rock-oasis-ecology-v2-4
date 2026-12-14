#include "OasisSpeciesProfile.h"
#include "OasisV24.h"

namespace
{
    FVector2D SortedRange(const FVector2D& Range, const FVector2D& Fallback, float Min, float Max)
    {
        const float A = FMath::IsFinite(Range.X) ? FMath::Clamp(Range.X, Min, Max) : Fallback.X;
        const float B = FMath::IsFinite(Range.Y) ? FMath::Clamp(Range.Y, Min, Max) : Fallback.Y;
        return FVector2D(FMath::Min(A, B), FMath::Max(A, B));
    }
}

FVector2D FOasisSpeciesProfile::GetValidatedScaleRange() const
{
    return SortedRange(ScaleRange, FVector2D(.8f, 1.2f), .01f, 100.f);
}

FVector2D FOasisSpeciesProfile::GetValidatedSpacingRange() const
{
    const FVector2D Range = SortedRange(SpacingRange, FVector2D(150.f, 390.f), 10.f, 100000.f);
    // Limit the number of radius tiers scanned per candidate, even for extreme overrides.
    return FVector2D(Range.X, FMath::Min(Range.Y, 64.f * Range.X));
}

void MakeDefaultOasisSpecies(TArray<FOasisSpeciesProfile>& Out)
{
    Out.Reset(5);
    Out.AddDefaulted(5);

    FOasisSpeciesProfile& Palm = Out[0];
    Palm.SpeciesName = TEXT("DatePalm");
    Palm.bRequireWaterSource = true;
    Palm.MaxInstances = 280;
    Palm.ScaleRange = FVector2D(.8f, 1.2f);
    Palm.WaterDistanceRange = FVector2D(350.f, 2300.f);
    Palm.WaterDistanceFalloff = 1400.f;
    Palm.WaterAffinity = .92f;
    Palm.GroundwaterPreference = .66f;
    Palm.GroundwaterTolerance = .29f;
    Palm.MoistureOptimum = .57f;
    Palm.MoistureTolerance = .25f;
    Palm.SalinityOptimum = .25f;
    Palm.SalinityTolerance = .24f;
    Palm.FloodingRange = FVector2D(0.f, .12f);
    Palm.FloodTolerance = .35f;
    Palm.PoorDrainageSensitivity = .45f;
    Palm.SolarExposureRange = FVector2D(.5f, 1.f);
    Palm.MaxSlopeDegrees = 18.f;
    Palm.BackgroundDensity = .13f;
    Palm.ClusterCount = 14;
    Palm.ClusterRadiusRange = FVector2D(850.f, 1800.f);
    Palm.ClusterAspect = .58f;
    Palm.ShoreAlignment = .25f;
    Palm.MinClusterSeparation = 950.f;
    Palm.SpacingRange = FVector2D(330.f, 820.f);

    FOasisSpeciesProfile& Tamarisk = Out[1];
    Tamarisk.SpeciesName = TEXT("Tamarisk");
    Tamarisk.bRequireWaterSource = true;
    Tamarisk.MaxInstances = 450;
    Tamarisk.ScaleRange = FVector2D(.75f, 1.2f);
    Tamarisk.WaterDistanceRange = FVector2D(180.f, 3400.f);
    Tamarisk.WaterDistanceFalloff = 1800.f;
    Tamarisk.WaterAffinity = .85f;
    Tamarisk.GroundwaterPreference = .60f;
    Tamarisk.GroundwaterTolerance = .44f;
    Tamarisk.MoistureOptimum = .53f;
    Tamarisk.MoistureTolerance = .31f;
    Tamarisk.SalinityOptimum = .42f;
    Tamarisk.SalinityTolerance = .33f;
    Tamarisk.FloodingRange = FVector2D(0.f, .30f);
    Tamarisk.FloodTolerance = .57f;
    Tamarisk.PoorDrainageSensitivity = .26f;
    Tamarisk.MaxSlopeDegrees = 25.f;
    Tamarisk.NoiseScale = 3100.f;
    Tamarisk.BackgroundDensity = .2f;
    Tamarisk.ClusterCount = 20;
    Tamarisk.ClusterRadiusRange = FVector2D(550.f, 1150.f);
    Tamarisk.ClusterAspect = .60f;
    Tamarisk.ShoreAlignment = .42f;
    Tamarisk.MinClusterSeparation = 720.f;
    Tamarisk.SpacingRange = FVector2D(270.f, 690.f);

    FOasisSpeciesProfile& Reeds = Out[2];
    Reeds.SpeciesName = TEXT("Reeds");
    Reeds.bRequireWaterSource = true;
    Reeds.bAlignToNormal = true;
    Reeds.MaxInstances = 3600;
    Reeds.ScaleRange = FVector2D(.72f, 1.16f);
    Reeds.WaterDistanceRange = FVector2D(0.f, 270.f);
    Reeds.WaterDistanceFalloff = 200.f;
    Reeds.WaterAffinity = 1.f;
    Reeds.GroundwaterPreference = .84f;
    Reeds.GroundwaterTolerance = .30f;
    Reeds.MoistureOptimum = .76f;
    Reeds.MoistureTolerance = .29f;
    Reeds.SalinityOptimum = .30f;
    Reeds.SalinityTolerance = .32f;
    Reeds.FloodingRange = FVector2D(.14f, .93f);
    Reeds.FloodTolerance = 1.f;
    Reeds.PoorDrainageSensitivity = 0.f;
    Reeds.MaxSlopeDegrees = 35.f;
    Reeds.BaseDensity = 1.f;
    Reeds.NoiseScale = 1040.f;
    Reeds.BackgroundDensity = .32f;
    Reeds.ClusterCount = 50;
    Reeds.ClusterRadiusRange = FVector2D(350.f, 850.f);
    Reeds.ClusterAspect = .23f;
    Reeds.ShoreAlignment = 1.f;
    Reeds.MinClusterSeparation = 325.f;
    Reeds.SamplingMethod = EOasisSamplingMethod::JitteredScatter;
    Reeds.SpacingRange = FVector2D(42.f, 138.f);

    FOasisSpeciesProfile& Salt = Out[3];
    Salt.SpeciesName = TEXT("Halophytes");
    Salt.bAlignToNormal = true;
    Salt.MaxInstances = 1600;
    Salt.ScaleRange = FVector2D(.70f, 1.2f);
    Salt.WaterDistanceRange = FVector2D(350.f, 3800.f);
    Salt.WaterAffinity = .32f;
    Salt.MoistureOptimum = .37f;
    Salt.MoistureTolerance = .31f;
    Salt.SalinityOptimum = .73f;
    Salt.SalinityTolerance = .26f;
    Salt.FloodingRange = FVector2D(0.f, .42f);
    Salt.FloodTolerance = .68f;
    Salt.PoorDrainageSensitivity = .05f;
    Salt.MaxSlopeDegrees = 32.f;
    Salt.NoiseScale = 1850.f;
    Salt.BackgroundDensity = .18f;
    Salt.BaseDensity = .9f;
    Salt.ClusterCount = 34;
    Salt.ClusterRadiusRange = FVector2D(500.f, 1350.f);
    Salt.ClusterAspect = .72f;
    Salt.MinClusterSeparation = 520.f;
    Salt.SpacingRange = FVector2D(105.f, 370.f);

    FOasisSpeciesProfile& Cover = Out[4];
    Cover.SpeciesName = TEXT("GroundCover");
    Cover.bAlignToNormal = true;
    Cover.MaxInstances = 2600;
    Cover.ScaleRange = FVector2D(.70f, 1.2f);
    Cover.WaterDistanceRange = FVector2D(850.f, 4200.f);
    Cover.WaterDistanceFalloff = 2200.f;
    Cover.WaterAffinity = .46f;
    Cover.MoistureOptimum = .29f;
    Cover.MoistureTolerance = .27f;
    Cover.SalinityOptimum = .17f;
    Cover.SalinityTolerance = .26f;
    Cover.FloodingRange = FVector2D(0.f, .15f);
    Cover.FloodTolerance = .37f;
    Cover.MaxSlopeDegrees = 39.f;
    Cover.SolarExposureRange = FVector2D(.35f, 1.f);
    Cover.NoiseScale = 2200.f;
    Cover.NoiseWeight = .77f;
    Cover.BackgroundDensity = .38f;
    Cover.ClusterCount = 23;
    Cover.ClusterRadiusRange = FVector2D(400.f, 1050.f);
    Cover.ClusterAspect = .78f;
    Cover.MinClusterSeparation = 610.f;
    Cover.SamplingMethod = EOasisSamplingMethod::JitteredScatter;
    Cover.SpacingRange = FVector2D(80.f, 270.f);

    Palm.HabitatPreferences = FOasisHabitatPreferences(.11f, .42f, 1.f, .16f, .06f);
    Tamarisk.HabitatPreferences = FOasisHabitatPreferences(.51f, 1.f, .68f, 1.f, .37f);
    Reeds.HabitatPreferences = FOasisHabitatPreferences(1.f, .48f, .12f, .10f, .015f);
    Salt.HabitatPreferences = FOasisHabitatPreferences(.10f, .37f, .12f, 1.f, .32f);
    Cover.HabitatPreferences = FOasisHabitatPreferences(.90f, 1.f, .95f, .44f, .09f);

    // V2.2 only; leave all legacy profile parameters unchanged for exact A/B comparisons.
    Palm.ClusterProfile.Layer = EOasisClusterLayer::Canopy;
    Palm.ClusterProfile.WaterDistanceRange = FVector2D(450.f, 2900.f);
    Palm.ClusterProfile.WaterDistanceFalloff = 2100.f;
    Palm.ClusterProfile.MaxWaterDistance = 10500.f;
    Palm.ClusterProfile.BackgroundCoverage = .075f;
    Palm.ClusterProfile.DensityMultiplier = 1.25f;
    Palm.ClusterProfile.RadiusMultiplier = 1.55f;
    Palm.ClusterProfile.SalinityRange = FVector2D(0.f, .67f);
    Palm.ClusterProfile.BoundaryRoughness = .19f;

    Tamarisk.ClusterProfile.Layer = EOasisClusterLayer::Shrub;
    Tamarisk.ClusterProfile.WaterDistanceRange = FVector2D(1100.f, 9500.f);
    Tamarisk.ClusterProfile.WaterDistanceFalloff = 5900.f;
    Tamarisk.ClusterProfile.MaxWaterDistance = 18500.f;
    Tamarisk.ClusterProfile.BackgroundCoverage = .13f;
    Tamarisk.ClusterProfile.DensityMultiplier = 1.20f;
    Tamarisk.ClusterProfile.RadiusMultiplier = 2.1f;
    Tamarisk.ClusterProfile.SalinityRange = FVector2D(0.f, .88f);

    Reeds.ClusterProfile.Layer = EOasisClusterLayer::Wetland;
    Reeds.ClusterProfile.WaterDistanceRange = FVector2D(0.f, 330.f);
    Reeds.ClusterProfile.WaterDistanceFalloff = 240.f;
    Reeds.ClusterProfile.MaxWaterDistance = 1050.f;
    Reeds.ClusterProfile.BackgroundCoverage = .40f;
    Reeds.ClusterProfile.BoundaryRoughness = .23f;

    Salt.ClusterProfile.Layer = EOasisClusterLayer::Halophyte;
    Salt.ClusterProfile.WaterDistanceRange = FVector2D(1200.f, 13500.f);
    Salt.ClusterProfile.WaterDistanceFalloff = 7200.f;
    Salt.ClusterProfile.MaxWaterDistance = 24000.f;
    Salt.ClusterProfile.SalinityRange = FVector2D(.35f, 1.f);
    Salt.ClusterProfile.BackgroundCoverage = .24f;
    Salt.ClusterProfile.DensityMultiplier = 1.22f;
    Salt.ClusterProfile.BoundaryRoughness = .31f;

    Cover.ClusterProfile.Layer = EOasisClusterLayer::GroundCover;
    Cover.ClusterProfile.WaterDistanceRange = FVector2D(500.f, 9500.f);
    Cover.ClusterProfile.WaterDistanceFalloff = 7000.f;
    Cover.ClusterProfile.MaxWaterDistance = 22000.f;
    Cover.ClusterProfile.SalinityRange = FVector2D(0.f, .65f);
    Cover.ClusterProfile.BackgroundCoverage = .23f;
    Cover.ClusterProfile.DensityMultiplier = 1.55f;
    Cover.ClusterProfile.RadiusMultiplier = 3.1f;
    Cover.ClusterProfile.NoiseScaleMultiplier = 1.4f;
    Cover.ClusterProfile.BoundaryRoughness = .29f;

    Palm.V23.PlantLayer = EOasisV23Layer::Canopy;
    Palm.V23.PatchAreaMin = 120.f; Palm.V23.PatchAreaMax = 1050.f;
    Palm.V23.ProjectionRadius = 310.f; Palm.V23.CoverageMax = .68f;
    Tamarisk.V23.PlantLayer = EOasisV23Layer::Shrub;
    Tamarisk.V23.PatchAreaMin = 65.f; Tamarisk.V23.PatchAreaMax = 630.f;
    Tamarisk.V23.ProjectionRadius = 195.f; Tamarisk.V23.CoverageMax = .66f;
    Reeds.V23.PatchAreaMin = 24.f; Reeds.V23.PatchAreaMax = 220.f;
    Reeds.V23.ProjectionRadius = 78.f; Reeds.V23.CoverageMax = .76f;
    Salt.V23.PatchAreaMin = 38.f; Salt.V23.PatchAreaMax = 375.f;
    Salt.V23.ProjectionRadius = 90.f; Salt.V23.CoverageMax = .57f;
    Cover.V23.PatchAreaMin = 85.f; Cover.V23.PatchAreaMax = 1200.f;
    Cover.V23.ProjectionRadius = 125.f; Cover.V23.CoverageMax = .82f;

    const auto AddKernel = [](FOasisSpeciesProfile& Target, const FOasisSpeciesProfile& Source,
        EOasisV23KernelKind Kind, float Radius, float Promotion, float Inhibition)
    {
        FOasisV23Kernel K;
        K.SourceSpecies = Source.SpeciesName;
        K.Kind = Kind;
        K.Radius = Radius;
        K.Promotion = Promotion;
        K.Inhibition = Inhibition;
        Target.V23.Kernels.Add(K);
    };
    AddKernel(Tamarisk, Palm, EOasisV23KernelKind::Inhibition, 590.f, 0.f, .75f);
    AddKernel(Cover, Palm, EOasisV23KernelKind::InhibitPromote, 820.f, .65f, .72f);
    AddKernel(Cover, Tamarisk, EOasisV23KernelKind::Promotion, 570.f, .48f, 0.f);
    AddKernel(Salt, Tamarisk, EOasisV23KernelKind::Inhibition, 400.f, 0.f, .4f);
    for (auto& Species : Out) OasisV24::Defaults(Species.SpeciesName, Species.V24);
}
