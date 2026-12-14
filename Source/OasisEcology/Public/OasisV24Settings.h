#pragma once

#include "CoreMinimal.h"
#include "OasisV24Settings.generated.h"

UENUM(BlueprintType)
enum class EOasisV24Mode : uint8 { Disabled, Fields, Ground, Woody, Full };

USTRUCT(BlueprintType)
struct OASISECOLOGY_API FOasisV24Settings
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="Community") EOasisV24Mode Mode = EOasisV24Mode::Disabled;
    UPROPERTY(EditAnywhere, Category="Community|Grid", meta=(ClampMin="25", Units="cm")) float SimSpacing = 100.f;
    UPROPERTY(EditAnywhere, Category="Community|Grid", meta=(ClampMin="4", ClampMax="1000000")) int32 MaxCells = 500000;
    UPROPERTY(EditAnywhere, Category="Community|Fields") bool bMinimum = false;
    UPROPERTY(EditAnywhere, Category="Community|Ground") bool bGrassOnly = false;
    UPROPERTY(EditAnywhere, Category="Community|Ground") bool bTentKernel = true;
    UPROPERTY(EditAnywhere, Category="Community|Ground", meta=(ClampMin="1", ClampMax="128")) int32 MaxIterations = 24;
    UPROPERTY(EditAnywhere, Category="Community|Ground", meta=(ClampMin="0", ClampMax="1")) float Convergence = .00015f;
    UPROPERTY(EditAnywhere, Category="Community|Ground", meta=(ClampMin="1")) int32 StableRounds = 3;
    UPROPERTY(EditAnywhere, Category="Community|Ground", meta=(Units="deg")) float WindDegrees = 20.f;
    UPROPERTY(EditAnywhere, Category="Community|Placement", meta=(ClampMin="0", ClampMax="1")) float PatchThreshold = .02f;
    UPROPERTY(EditAnywhere, Category="Community|Placement", meta=(ClampMin="1", ClampMax="200000")) int32 MaxInstancesPerSpecies = 50000;
};
