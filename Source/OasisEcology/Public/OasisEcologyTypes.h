#pragma once

#include "CoreMinimal.h"
#include "OasisEcologyTypes.generated.h"

UENUM(BlueprintType)
enum class EOasisWaterType : uint8 { Lake, River, Canal, Spring };

UENUM(BlueprintType)
enum class EOasisDebugField : uint8
{
    None, WaterMask, WaterDistance, Moisture, Salinity, Flooding, TerrainWetness,
    Suitability, Density, ClusterCenters, AcceptedPoints,
    HabitatMoisture, HabitatSalinity, HabitatGroundwater, HabitatMask, PrimaryHabitat, SpeciesHabitatWeight,
    OasisInfluence, LocalWaterInfluence, GroundwaterInfluence, TerrainInfluence, VegetationPotential, Connectivity,
    EffectiveWaterDistance, ClusterMask, ClusterBoundary, Dispersal, Coverage,
    V23Coverage, V23PatchArea, V23Roughness, V23Fractal, V23Classification, V23Threshold, V23Level,
    V23KernelInfluence, V23Interaction, V23Exclusion, V23CanopyFVC, V23ShrubFVC, V23GroundFVC, V23TotalFVC
};

struct FOasisClusterCenter
{
    FVector2D Position;
    float Radius;
    float Strength;
    float Rotation;
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisInstanceData
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") FVector Location = FVector::ZeroVector;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") FRotator Rotation = FRotator::ZeroRotator;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") FVector Scale = FVector(1.f);
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") int32 SpeciesId = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") int32 ClusterId = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") float Suitability = 0.f;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Oasis") float Density = 0.f;
};
