#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OasisEcologyTypes.h"
#include "OasisWaterSource.generated.h"

class USplineComponent;

UCLASS(BlueprintType)
class OASISECOLOGY_API AOasisWaterSourceActor : public AActor
{
    GENERATED_BODY()
public:
    AOasisWaterSourceActor();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Water") USplineComponent* Spline;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water") EOasisWaterType WaterType = EOasisWaterType::Lake;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water") bool bSeasonal = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Water", meta=(ClampMin="1", ToolTip="Full width in centimeters for open water sources")) float WaterWidth = 400.f;
};
