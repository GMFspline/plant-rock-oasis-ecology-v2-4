#include "OasisWaterSource.h"
#include "Components/SplineComponent.h"

AOasisWaterSourceActor::AOasisWaterSourceActor()
{
    Spline = CreateDefaultSubobject<USplineComponent>(TEXT("WaterSpline"));
    SetRootComponent(Spline);
}
