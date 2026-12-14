#pragma once

#include "CoreMinimal.h"
#include "OasisEnvironmentField.generated.h"

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisSalinityPatch
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity") FVector2D WorldCenter = FVector2D::ZeroVector;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity", meta=(ClampMin="1")) float Radius = 1200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity", meta=(ClampMin="-1", ClampMax="1")) float Bias = .25f;
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisEnvironmentSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water", meta=(ClampMin="1")) float LakeRadius = 3400.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water", meta=(ClampMin="1")) float RiverRadius = 2450.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water", meta=(ClampMin="1")) float CanalRadius = 1200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water", meta=(ClampMin="1")) float SpringRadius = 2600.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water", meta=(ClampMin="1")) float GroundwaterRangeMultiplier = 2.1f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Moisture", meta=(ClampMin="0")) float WaterWeight = .54f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Moisture", meta=(ClampMin="0")) float GroundwaterWeight = .27f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Moisture", meta=(ClampMin="0")) float TerrainWeight = .19f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity", meta=(ClampMin="0", ClampMax="1")) float BaseSalinity = .19f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity", meta=(ClampMin="0")) float SaltAccumulation = 1.45f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity", meta=(ClampMin="0")) float SaltLeaching = .24f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity", meta=(ClampMin="-1", ClampMax="1")) float SalinityBias = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Salinity") TArray<FOasisSalinityPatch> SalinityPatches;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Flooding", meta=(ClampMin="1")) float SeasonalFloodDistance = 1100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Flooding", meta=(ClampMin="1")) float SeasonalFloodRise = 150.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Flooding", meta=(ClampMin="0", ClampMax="1")) float ClosedSinkFlooding = .38f;
};

struct FOasisShoreSample
{
    float Distance = 0.f;
    float Elevation = 0.f;
    FVector2D Tangent = FVector2D(1.f, 0.f);
    bool bInside = false;
};

struct FOasisWaterShape
{
    TArray<FVector> Points;
    FBox Bounds = FBox(ForceInit);
    float Radius = 0.f;
    uint8 Type = 0;
    bool bClosed = false;
    bool bSeasonal = false;
    FOasisShoreSample Query(const FVector2D& P) const;
};

struct FOasisEnvironmentField
{
    // Distances in cm; -1 indicates no water source. Other scalar fields are in [0,1].
    TArray<float> WaterDistance, GroundwaterPotential, Moisture, Salinity, Flooding;
    TArray<float> SolarExposure, PoorDrainage, TerrainWetness;
    TArray<FVector2D> ShoreTangent;
    TArray<uint8> FloodClass;
    TArray<FOasisWaterShape> WaterShapes;
};
