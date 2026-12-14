#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "OasisV24SpeciesProfile.generated.h"

// Carrying capacity is normalized biomass, not instances per square metre.
USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisV24SpeciesProfile
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity", meta=(ClampMin="0", ClampMax="1")) float KMax = .85f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity", meta=(ClampMin="0.1", ClampMax="12")) float Gamma = 2.f;
    // Zero disables a particular response in either aggregation mode. The eight existing
    // V2.3 response curves are shared; blank curves use species habitat preferences.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float MoistureWeight = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float SalinityWeight = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float GroundwaterWeight = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float InfluenceWeight = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float SlopeWeight = .6f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float FlowWeight = .4f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float HabitatWeight = 1.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float DistanceWeight = 1.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity|Weights", meta=(ClampMin="0")) float FloodWeight = .5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity") FRuntimeFloatCurve FloodResponse;
    // 0 = physical shore distance; 1 = terrain-weighted Dijkstra cost (centimetres).
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Capacity", meta=(ClampMin="0", ClampMax="1")) float EffectiveDistanceBlend = .85f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Establishment", meta=(ClampMin="0")) float SeedPerHa = 60.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Interaction", meta=(ClampMin="1", Units="cm")) float ShortCm = 200.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Interaction", meta=(ClampMin="1", Units="cm")) float LongCm = 700.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Interaction", meta=(ClampMin="0")) float Facilitation = .96f;
    // B of the neighbouring Reeds / Halophytes / GroundCover respectively inhibits this species.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Interaction") FVector Competition = FVector(.45f,.30f,0.f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Interaction", meta=(ClampMin="0", ToolTip="Long-range inhibition from this species' own biomass.")) float SelfInhibition = .85f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Establishment", meta=(ClampMin="0", ToolTip="Suppression of establishment by neighbourhood competition.")) float RecruitmentInhibition = .85f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Demography", meta=(ClampMin="0", ToolTip="Additional mortality from neighbourhood competition.")) float CompetitionMortality = .34f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Establishment", meta=(ClampMin="0", ToolTip="Strength of the shade-tolerance response during establishment.")) float ShadeEstablishment = .35f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Demography", meta=(ClampMin="0", ToolTip="Strength of the shade-tolerance response during mortality.")) float ShadeMortality = .90f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Demography", meta=(ClampMin="0")) float BaseGrowth = .64f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Demography", meta=(ClampMin="0")) float Mortality = .08f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Demography", meta=(ClampMin="0", ClampMax="1")) float ShadeTolerance = .81f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Dispersal", meta=(ClampMin="0", Units="cm")) float DispersalCm = 380.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Dispersal", meta=(ClampMin="0", ClampMax="1")) float DispersalRate = .29f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Dispersal", meta=(ClampMin="0", ClampMax="1")) float WindBias = .38f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Dispersal", meta=(ClampMin="0", ClampMax="1")) float FlowBias = .31f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Ground|Placement", meta=(ClampMin="0", ToolTip="Potential instances per square metre at unit biomass.")) float GroundDensityM2 = 1.65f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Placement", meta=(ClampMin="1", Units="cm")) float SpacingCm = 49.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Clusters", meta=(ClampMin="0")) float ParentsPerHa = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Clusters", meta=(ClampMin="0")) float IndividualsPerHa = 0.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Clusters", meta=(ClampMin="0")) float OffspringMean = 7.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Clusters", meta=(ClampMin="1", Units="cm")) float AlongCm = 700.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Clusters", meta=(ClampMin="1", Units="cm")) float AcrossCm = 440.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Clusters", meta=(ClampMin="0", ClampMax="1")) float OutlierFraction = .10f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Age", meta=(ToolTip="Baseline weights: young (X), intermediate (Y), mature (Z).")) FVector AgeWeights = FVector(.30f,.43f,.27f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Age", meta=(ClampMin="0", ClampMax="1")) float AgeHabitatBias = .7f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Age", meta=(ToolTip="Independent scale variation on the local X, Y and Z axes within an age class.")) FVector AxisVariation = FVector(.10f,.14f,.18f);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Crown", meta=(ClampMin="0", ClampMax="1")) float CrownOpacity = .60f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Woody|Crown", meta=(ClampMin="0.1", ClampMax="1", ToolTip="Minor to major crown-axis ratio; major radius uses V2.3 Projection Radius.")) float CrownAspect = 1.f;
};
