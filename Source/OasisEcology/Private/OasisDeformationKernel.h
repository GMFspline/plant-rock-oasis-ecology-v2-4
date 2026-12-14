#pragma once

#include "CoreMinimal.h"

struct FOasisSamplePoint;
struct FOasisSpeciesProfile;
struct FOasisTerrainData;
struct FOasisV23Kernel;
struct FOasisV23Result;
struct FOasisV23Settings;

namespace OasisV23
{
    // Single-source compact radial response (1 denotes a neutral multiplier).
    float KernelMultiplier(const FOasisV23Kernel& Kernel, float Distance);

    void ApplyKernel(const FOasisTerrainData& Terrain, const TArray<FOasisSpeciesProfile>& Profiles,
        const TArray<TArray<FOasisSamplePoint>>& Points, const TArray<int32>& Sources, const TArray<int32>& Targets,
        const FOasisV23Settings& Settings, FOasisV23Result& Result);
}
