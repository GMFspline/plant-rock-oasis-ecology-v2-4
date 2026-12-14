#pragma once

#include "OasisInfluenceSettings.h"

struct FOasisEnvironmentField;
struct FOasisHabitatData;
struct FOasisTerrainData;

struct FOasisInfluenceData
{
    // Grid-aligned scores in [0,1]; invalid cells are zero.
    TArray<float> OasisInfluence, LocalWaterInfluence, GroundwaterInfluence;
    TArray<float> TerrainInfluence, VegetationPotential, Connectivity;
    // Least terrain-weighted cost outward from water in cm, or -1 where no source reaches the cell.
    TArray<float> EffectiveWaterDistance;
};

namespace OasisInfluence
{
    void Build(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const FOasisHabitatData& Habitat, const FOasisInfluenceSettings& Settings, FOasisInfluenceData& Out);
}
