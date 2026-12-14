#pragma once

#include "CoreMinimal.h"

struct FOasisClusterSettings;
struct FOasisEnvironmentField;
struct FOasisHabitatData;
struct FOasisInfluenceData;
struct FOasisSpeciesField;
struct FOasisSpeciesProfile;
struct FOasisTerrainData;

namespace OasisClusters
{
    void BuildSuitability(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const FOasisHabitatData* Habitat, const FOasisInfluenceData* Influence,
        const FOasisSpeciesProfile& Profile, FOasisSpeciesField& Field);
    void Build(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const FOasisHabitatData& Habitat, const FOasisInfluenceData* Influence,
        const FOasisSpeciesProfile& Profile, const FOasisClusterSettings& Settings, int32 Seed,
        const TArray<const FOasisSpeciesField*>& Guides, FOasisSpeciesField& Field);

    // Radians about the center's local ellipse; returns a world-space XY position in cm.
    FVector2D BoundaryPoint(const FOasisSpeciesField& Field, int32 CenterIndex, float Angle);
    float StemClearance(const FOasisTerrainData& Terrain, const FOasisSpeciesProfile& Profile);
}
