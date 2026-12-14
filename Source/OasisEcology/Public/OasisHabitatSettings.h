#pragma once

#include "CoreMinimal.h"
#include "OasisHabitatSettings.generated.h"

UENUM(BlueprintType)
enum class EOasisHabitat : uint8
{
    Wetland, MoistTransition, OasisCore, SalineTransition, AridFringe, None
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisHabitatSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields") bool EnableMoistureField = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields") bool EnableSalinityField = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields") bool EnableGroundwaterField = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields", meta=(ClampMin="0", ClampMax="1")) float MoistureInfluence = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields", meta=(ClampMin="0", ClampMax="1")) float SalinityInfluence = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields", meta=(ClampMin="0", ClampMax="1")) float GroundwaterInfluence = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Environment Fields", meta=(ClampMin="0", ClampMax="2400", Units="cm")) float EnvironmentSmoothingRadius = 450.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification") bool EnableHabitatClassification = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification", meta=(ClampMin="0", ClampMax="1")) float WetlandThreshold = .53f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification", meta=(ClampMin="0", ClampMax="1")) float MoistTransitionThreshold = .41f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification", meta=(ClampMin="0", ClampMax="1")) float OasisCoreThreshold = .46f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification", meta=(ClampMin="0", ClampMax="1")) float SalineThreshold = .38f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification", meta=(ClampMin="0", ClampMax="1")) float AridThreshold = .32f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Classification", meta=(ClampMin="0.02", ClampMax="0.5")) float HabitatTransitionWidth = .14f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Visualization") bool bShowMoistureField = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Visualization") bool bShowSalinityField = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Visualization") bool bShowGroundwaterField = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Visualization") bool bShowHabitatMask = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Visualization") bool bShowPrimaryHabitat = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Visualization") bool bShowSpeciesHabitatWeight = false;

    bool MatchesGeneration(const FOasisHabitatSettings& Other) const;
};

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisHabitatPreferences
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitats", meta=(ClampMin="0", ClampMax="1")) float Wetland = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitats", meta=(ClampMin="0", ClampMax="1")) float MoistTransition = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitats", meta=(ClampMin="0", ClampMax="1")) float OasisCore = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitats", meta=(ClampMin="0", ClampMax="1")) float SalineTransition = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Habitats", meta=(ClampMin="0", ClampMax="1")) float AridFringe = 1.f;

    FOasisHabitatPreferences() = default;
    FOasisHabitatPreferences(float InWetland, float InMoistTransition, float InOasisCore, float InSalineTransition, float InAridFringe)
        : Wetland(InWetland), MoistTransition(InMoistTransition), OasisCore(InOasisCore), SalineTransition(InSalineTransition), AridFringe(InAridFringe) {}
};
