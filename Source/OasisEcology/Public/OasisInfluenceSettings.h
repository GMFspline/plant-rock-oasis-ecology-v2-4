#pragma once

#include "CoreMinimal.h"
#include "OasisInfluenceSettings.generated.h"

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisInfluenceSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis Influence") bool bEnabled = false;

    // Distances are the effective path costs at which each band reaches zero.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Range", meta=(ClampMin="1", Units="cm")) float NearRange = 4200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Range", meta=(ClampMin="1", Units="cm")) float GroundwaterRange = 13000.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Range", meta=(ClampMin="1", Units="cm")) float RegionalRange = 26000.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Strength", meta=(ClampMin="0", ClampMax="1")) float NearStrength = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Strength", meta=(ClampMin="0", ClampMax="1")) float GroundwaterStrength = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Strength", meta=(ClampMin="0", ClampMax="1")) float RegionalStrength = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Strength", meta=(ClampMin="0", ClampMax="1")) float TerrainStrength = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Influence Strength", meta=(ClampMin="0", ClampMax="1", ToolTip="Blend from terrain baseline to cached groundwater recharge")) float GroundwaterBlend = .22f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Terrain Routing", meta=(ClampMin="0", ClampMax="8")) float SlopeCost = 1.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Terrain Routing", meta=(ClampMin="0", ClampMax="8")) float UphillCost = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Terrain Routing", meta=(ClampMin="0", ClampMax="0.65")) float FlowDiscount = .45f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Vegetation", meta=(ClampMin="0", ClampMax="1")) float SalinityPenalty = .65f;

    bool MatchesGeneration(const FOasisInfluenceSettings& Other) const;
};
