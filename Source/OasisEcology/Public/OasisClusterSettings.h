#pragma once

#include "CoreMinimal.h"
#include "OasisClusterSettings.generated.h"

UENUM(BlueprintType)
enum class EOasisClusterLayer : uint8
{
    General, Canopy, Shrub, Wetland, Halophyte, GroundCover
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisClusterSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities") bool bEnabled = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities", meta=(ClampMin="0", ClampMax="4")) float DensityMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities", meta=(ClampMin="0", ClampMax="2")) float BoundaryIrregularity = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities", meta=(ClampMin="0", ClampMax="1")) float CompositionStrength = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities") int32 SeedOffset = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities", meta=(ClampMin="0", ClampMax="4")) float ClusterCountMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities", meta=(ClampMin="0.1", ClampMax="4")) float CoverageScale = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities", meta=(ClampMin="0.25", ClampMax="4")) float LocalAggregation = 1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities|Habitat Density", meta=(ClampMin="0", ClampMax="4")) float CoreDensityMultiplier = 2.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities|Habitat Density", meta=(ClampMin="0", ClampMax="4")) float MoistDensityMultiplier = 1.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities|Habitat Density", meta=(ClampMin="0", ClampMax="4")) float WetlandDensityMultiplier = 1.2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities|Habitat Density", meta=(ClampMin="0", ClampMax="4")) float SalineDensityMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities|Habitat Density", meta=(ClampMin="0", ClampMax="4")) float AridDensityMultiplier = .32f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Communities|Habitat Density", meta=(ClampMin="0", ClampMax="4")) float GrassDensityMultiplier = 1.f;

    bool MatchesGeneration(const FOasisClusterSettings& Other) const;
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisSpeciesClusterProfile
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community") EOasisClusterLayer Layer = EOasisClusterLayer::General;
    // The preferred band is soft; zero maximum disables the V2.2 hard distance limit.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Water") FVector2D WaterDistanceRange = FVector2D(0.f, 5500.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Water", meta=(ClampMin="1", Units="cm")) float WaterDistanceFalloff = 3500.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Water", meta=(ClampMin="0", Units="cm")) float MaxWaterDistance = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Tolerance") FVector2D SalinityRange = FVector2D(0.f, 1.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Distribution", meta=(ClampMin="0", ClampMax="4")) float DensityMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Distribution", meta=(ClampMin="0", ClampMax="1")) float BackgroundCoverage = .30f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Distribution", meta=(ClampMin="0.25", ClampMax="4")) float RadiusMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Distribution", meta=(ClampMin="0.25", ClampMax="4")) float NoiseScaleMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Distribution", meta=(ClampMin="0", ClampMax="0.45")) float BoundaryRoughness = .22f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Community|Distribution", meta=(ClampMin="0", ClampMax="2")) float StemClearanceCells = .60f;
};
