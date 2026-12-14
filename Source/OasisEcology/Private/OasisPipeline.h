#pragma once

#include "OasisTerrainData.h"
#include "OasisEnvironmentField.h"

class ALandscapeProxy;
class AOasisWaterSourceActor;

namespace OasisPipeline
{
    bool SampleTerrain(ALandscapeProxy* Landscape, float Spacing, int32 CellLimit, FOasisTerrainData& Out, FString& Error);
    void DescribeTerrain(FOasisTerrainData& Terrain);
    void BuildEnvironment(FOasisTerrainData& Terrain, const TArray<AOasisWaterSourceActor*>& Sources,
        const FOasisEnvironmentSettings& Settings, FOasisEnvironmentField& Out);
    bool InPermanentWater(const FOasisEnvironmentField& Field, const FVector2D& P);
}
