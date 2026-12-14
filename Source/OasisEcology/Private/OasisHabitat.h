#pragma once

#include "OasisHabitatSettings.h"

struct FOasisEnvironmentField;
struct FOasisTerrainData;

constexpr int32 OasisHabitatCount = 5;

struct FOasisHabitatCell
{
    float Weights[OasisHabitatCount] = {};
    EOasisHabitat Primary = EOasisHabitat::None;
};

struct FOasisHabitatData
{
    TArray<float> Moisture, Salinity, Groundwater;
    TArray<FOasisHabitatCell> Cells;
};

namespace OasisHabitat
{
    void Build(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Legacy,
        const FOasisHabitatSettings& Settings, FOasisHabitatData& Out);
    float Modifier(const FOasisHabitatCell& Cell, const FOasisHabitatPreferences& Preferences);
}
