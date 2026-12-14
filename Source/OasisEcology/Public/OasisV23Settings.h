#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "OasisV23Settings.generated.h"

UENUM(BlueprintType)
enum class EOasisV23Aggregation : uint8 { Minimum, Mean, GeometricMean };

UENUM(BlueprintType)
enum class EOasisV23Layer : uint8 { Canopy, Shrub, Ground };

UENUM(BlueprintType)
enum class EOasisV23KernelKind : uint8 { Neutral, Promotion, Inhibition, InhibitPromote };

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisV23Kernel
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="Kernel") FName SourceSpecies = NAME_None;
    UPROPERTY(EditAnywhere, Category="Kernel") EOasisV23KernelKind Kind = EOasisV23KernelKind::Neutral;
    UPROPERTY(EditAnywhere, Category="Kernel", meta=(Units="cm", ClampMin="0", ClampMax="10000")) float Radius = 650.f;
    UPROPERTY(EditAnywhere, Category="Kernel", meta=(ClampMin="0.25", ClampMax="8")) float Falloff = 1.5f;
    UPROPERTY(EditAnywhere, Category="Kernel", meta=(ClampMin="0", ClampMax="2")) float Promotion = .45f;
    UPROPERTY(EditAnywhere, Category="Kernel", meta=(ClampMin="0", ClampMax="1")) float Inhibition = .6f;
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisV23SpeciesSettings
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="Placement") EOasisV23Layer PlantLayer = EOasisV23Layer::Ground;
    UPROPERTY(EditAnywhere, Category="Placement", meta=(ClampMin="0.01", ClampMax="1")) float CandidateDensity = 1.f;
    UPROPERTY(EditAnywhere, Category="Placement", meta=(Units="cm", ClampMin="0", ClampMax="10000")) float ProjectionRadius = 110.f;
    UPROPERTY(EditAnywhere, Category="Coverage", meta=(ClampMin="0", ClampMax="1")) float CoverageMax = .55f;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve MoistureResponse;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve SalinityResponse;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve GroundwaterResponse;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve InfluenceResponse;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve SlopeResponse;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve FlowResponse;
    UPROPERTY(EditAnywhere, Category="Coverage") FRuntimeFloatCurve HabitatResponse;
    UPROPERTY(EditAnywhere, Category="Coverage", meta=(ToolTip="Curve input: water distance in centimeters.")) FRuntimeFloatCurve WaterDistanceResponse;
    UPROPERTY(EditAnywhere, Category="Patch", meta=(ClampMin="1", ToolTip="Minimum statistical patch area in square meters.")) float PatchAreaMin = 45.f;
    UPROPERTY(EditAnywhere, Category="Patch", meta=(ClampMin="1", ToolTip="Maximum statistical patch area in square meters.")) float PatchAreaMax = 450.f;
    UPROPERTY(EditAnywhere, Category="Patch", meta=(ClampMin="0", ClampMax="1")) float RoughnessMin = .28f;
    UPROPERTY(EditAnywhere, Category="Patch", meta=(ClampMin="0", ClampMax="1")) float RoughnessMax = .72f;
    UPROPERTY(EditAnywhere, Category="Patch", meta=(Units="cm", ClampMin="1")) float RoughnessNoiseScale = 1600.f;
    UPROPERTY(EditAnywhere, Category="Patch") FRuntimeFloatCurve PatchMoistureResponse;
    UPROPERTY(EditAnywhere, Category="Patch") FRuntimeFloatCurve PatchSalinityResponse;
    UPROPERTY(EditAnywhere, Category="Patch") FRuntimeFloatCurve PatchGroundwaterResponse;
    UPROPERTY(EditAnywhere, Category="Fractal") int32 SeedOffset = 0;
    UPROPERTY(EditAnywhere, Category="Interaction") TArray<FOasisV23Kernel> Kernels;
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisV23Settings
{
    GENERATED_BODY()

    FOasisV23Settings()
    {
        PatchScales.Add(36.f);
        PatchScales.Add(144.f);
        PatchScales.Add(576.f);
        PatchScales.Add(2304.f);
    }

    UPROPERTY(EditAnywhere, Category="Ecology V2.3") bool bEnabled = false;
    UPROPERTY(EditAnywhere, Category="Fractal") bool bEnableFractalDistribution = true;
    UPROPERTY(EditAnywhere, Category="Fractal") int32 FractalSeed = 0;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ClampMin="1", ClampMax="8")) int32 FractalOctaves = 4;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ClampMin="0.1", ClampMax="8", ToolTip="Dimensionless frequency per square-root patch length.")) float FractalBaseFrequency = 1.f;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ClampMin="1.1", ClampMax="4")) float FractalFrequencyMultiplier = 2.f;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ClampMin="0.01", ClampMax="1")) float FractalAmplitude = .6f;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ClampMin="0", ClampMax="2")) float FractalRoughnessScale = 1.f;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ClampMin="0.1", ClampMax="4")) float ScaleBlendSigma = .65f;
    UPROPERTY(EditAnywhere, Category="Fractal", meta=(ToolTip="Patch scale anchors in square meters.")) TArray<float> PatchScales;
    UPROPERTY(EditAnywhere, Category="Classification") EOasisV23Aggregation CoverageAggregationMode = EOasisV23Aggregation::Minimum;
    UPROPERTY(EditAnywhere, Category="Classification") bool bEnableCoverageClassification = true;
    UPROPERTY(EditAnywhere, Category="Classification") bool bEnableCoverageRefill = true;
    UPROPERTY(EditAnywhere, Category="Classification", meta=(ClampMin="0", ClampMax="8")) int32 RefillIterations = 3;
    UPROPERTY(EditAnywhere, Category="Classification", meta=(ClampMin="0", ClampMax="1")) float CoverageTolerance = .005f;
    UPROPERTY(EditAnywhere, Category="Plant Levels") bool bEnableMultiplePlantLevels = true;
    UPROPERTY(EditAnywhere, Category="Plant Levels", meta=(Units="cm", ClampMin="10", ClampMax="100000")) float CanopySpacing = 330.f;
    UPROPERTY(EditAnywhere, Category="Plant Levels", meta=(Units="cm", ClampMin="10", ClampMax="100000")) float ShrubSpacing = 260.f;
    UPROPERTY(EditAnywhere, Category="Plant Levels", meta=(Units="cm", ClampMin="10", ClampMax="100000")) float GroundCoverSpacing = 100.f;
    UPROPERTY(EditAnywhere, Category="Plant Levels", meta=(ClampMin="100", ClampMax="50000")) int32 LayerCandidateLimit = 24000;
    UPROPERTY(EditAnywhere, Category="Kernel") bool bEnableDeformationKernel = true;
    UPROPERTY(EditAnywhere, Category="Kernel") bool bNormalizeKernel = true;
    UPROPERTY(EditAnywhere, Category="Projection") bool bEnableCanopyCoverage = true;
    UPROPERTY(EditAnywhere, Category="Projection") bool bEnableShrubCoverage = true;
    UPROPERTY(EditAnywhere, Category="Projection") bool bEnableGroundCoverCoverage = true;
    UPROPERTY(EditAnywhere, Category="Projection", meta=(Units="cm", ClampMin="10", ClampMax="10000")) float CoverageGridResolution = 100.f;
};
