#pragma once

#include "OasisDistribution.h"
#include "OasisEnvironmentField.h"
#include "OasisHabitat.h"
#include "OasisInfluence.h"
#include "OasisInfluenceSettings.h"
#include "OasisClusterSettings.h"
#include "OasisSpeciesProfile.h"
#include "OasisTerrainData.h"
#include "OasisV23.h"
#include "OasisV24.h"

class ALandscapeProxy;
class AOasisWaterSourceActor;

struct FOasisEcologyCache
{
    FOasisTerrainData Terrain;
    FOasisEnvironmentField Environment;
    FOasisHabitatSettings BuiltHabitatSettings;
    FOasisInfluenceSettings BuiltInfluenceSettings;
    FOasisClusterSettings BuiltClusterSettings;
    FOasisV23Settings BuiltV23Settings;
    FOasisV23Result V23;
    FOasisV24Settings BuiltV24Settings;
    FOasisV24Result V24;
    TArray<float> V23DebugProjection[4];
    int32 V23FieldSeed = 0;
    FOasisHabitatData Habitat;
    FOasisInfluenceData Influence;
    TArray<FOasisSpeciesField> Species;
    TArray<FOasisSpeciesProfile> BuiltProfiles;
    TArray<TArray<FOasisSamplePoint>> Points;
    int32 BuiltSeed = 0;
    FOasisEnvironmentSettings BuiltEnvironmentSettings;
    TWeakObjectPtr<ALandscapeProxy> BuiltLandscape;
    TArray<TWeakObjectPtr<AOasisWaterSourceActor>> BuiltWaterSources;
    float BuiltSampleSpacing = 0.f;
    int32 BuiltMaxTerrainCells = 0;
    bool bHabitatCached = false;
    bool bHasSuitability = false;
    bool bHasDensity = false;
    bool bInstancesMatchFields = false;
    double EnvironmentSeconds = 0;
    double SuitabilitySeconds = 0;
    double CenterSeconds = 0;
    double BoundarySeconds = 0;
    double SamplingSeconds = 0;
    double FilterSeconds = 0;
    double HISMSeconds = 0;
};
