#pragma once

#include "CoreMinimal.h"
#include "OasisClusterSettings.h"
#include "OasisHabitatSettings.h"
#include "OasisV23Settings.h"
#include "OasisV24SpeciesProfile.h"
#include "OasisSpeciesProfile.generated.h"

class UStaticMesh;

UENUM(BlueprintType)
enum class EOasisSamplingMethod : uint8
{
    VariablePoisson,
    JitteredScatter
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisSpeciesProfile
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement") FName SpeciesName = NAME_None;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement") TArray<UStaticMesh*> MeshVariants;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement") FVector2D ScaleRange = FVector2D(.8f, 1.2f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement") bool bAlignToNormal = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement") bool bPlaceMeshBaseOnGround = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement", meta=(Units="cm")) float PlacementOffset = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement", meta=(ClampMin="0", ClampMax="50000")) int32 MaxInstances = 2000;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat") bool bAllowPermanentWater = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat") bool bRequireWaterSource = false;
    // Water distances are in cm. Other habitat preferences are normalized [0,1].
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water") FVector2D WaterDistanceRange = FVector2D(0.f, 2500.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water", meta=(ClampMin="1", Units="cm")) float WaterDistanceFalloff = 2200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water", meta=(ClampMin="0", ClampMax="1")) float WaterAffinity = .45f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water", meta=(ClampMin="0", ClampMax="1")) float GroundwaterPreference = .5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water", meta=(ClampMin="0.01", ClampMax="1")) float GroundwaterTolerance = .75f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water", meta=(ClampMin="0", ClampMax="1")) float MoistureOptimum = .47f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Water", meta=(ClampMin="0.01", ClampMax="1")) float MoistureTolerance = .28f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Soil", meta=(ClampMin="0", ClampMax="1")) float SalinityOptimum = .25f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Soil", meta=(ClampMin="0.01", ClampMax="1")) float SalinityTolerance = .30f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Soil") FVector2D FloodingRange = FVector2D(0.f, .25f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Soil", meta=(ClampMin="0", ClampMax="1")) float FloodTolerance = .55f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Soil", meta=(ClampMin="0", ClampMax="1")) float PoorDrainageSensitivity = .2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Terrain") FVector2D SolarExposureRange = FVector2D(0.f, 1.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Terrain", meta=(ClampMin="0", ClampMax="90", Units="deg")) float MinSlopeDegrees = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Terrain", meta=(ClampMin="0", ClampMax="90", Units="deg")) float MaxSlopeDegrees = 28.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern", meta=(ClampMin="0", ClampMax="1")) float BaseDensity = .8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern", meta=(ClampMin="0", ClampMax="1")) float BackgroundDensity = .25f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern", meta=(ClampMin="0", ClampMax="1")) float MinSuitability = .1f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern", meta=(ClampMin="0.1", ClampMax="8")) float DensityAlpha = 1.25f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern", meta=(ClampMin="0.1", ClampMax="8")) float DensityBeta = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Noise", meta=(ClampMin="1", Units="cm")) float NoiseScale = 2600.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Noise", meta=(ClampMin="1", ClampMax="6")) int32 NoiseOctaves = 4;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Noise", meta=(ClampMin="0", ClampMax="0.95")) float NoiseThreshold = .20f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Noise", meta=(ClampMin="0", ClampMax="1")) float NoiseWeight = .6f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Clusters", meta=(ClampMin="0", ClampMax="128")) int32 ClusterCount = 18;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Clusters", meta=(ClampMin="0.1", ClampMax="8")) float CenterGamma = 2.f;
    // Radius is the major-axis radius (cm); aspect is minor divided by major.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Clusters") FVector2D ClusterRadiusRange = FVector2D(650.f, 1500.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Clusters", meta=(ClampMin="0.1", ClampMax="1")) float ClusterAspect = .65f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Clusters", meta=(ClampMin="0", ClampMax="1")) float ShoreAlignment = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Clusters", meta=(ClampMin="0", Units="cm")) float MinClusterSeparation = 600.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Sampling") EOasisSamplingMethod SamplingMethod = EOasisSamplingMethod::VariablePoisson;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Sampling") FVector2D SpacingRange = FVector2D(150.f, 390.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pattern|Sampling", meta=(ClampMin="4", ClampMax="32")) int32 BridsonAttempts = 20;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitat|Classification") FOasisHabitatPreferences HabitatPreferences;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community (V2.2)") FOasisSpeciesClusterProfile ClusterProfile;
    UPROPERTY(EditAnywhere, Category="Fractal Ecology (V2.3)") FOasisV23SpeciesSettings V23;
    UPROPERTY(EditAnywhere, Category="Community Ecology (V2.4)") FOasisV24SpeciesProfile V24;

    FVector2D GetValidatedScaleRange() const;
    FVector2D GetValidatedSpacingRange() const;
};

OASISECOLOGY_API void MakeDefaultOasisSpecies(TArray<FOasisSpeciesProfile>& Out);
