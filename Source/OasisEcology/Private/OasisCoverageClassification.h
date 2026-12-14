#pragma once

#include "CoreMinimal.h"

struct FOasisEcologyCache;
struct FOasisSamplePoint;
struct FOasisSpeciesProfile;
struct FOasisV23Result;
struct FOasisV23Settings;

namespace OasisV23
{
    // First rank of the upper tail of an ascending empirical distribution. Count
    // denotes an empty tail; equal values break by the original candidate order.
    int32 UpperTailStart(int32 Count, float Coverage);
    // Linear interpolation between adjacent ascending values at quantile 1-C.
    float CoverageQuantile(const TArray<float>& Ascending, float Coverage);

    void Classify(const FOasisEcologyCache& Cache, const TArray<FOasisSpeciesProfile>& Profiles,
        const TArray<int32>& Targets, const TArray<FOasisSamplePoint>& Candidates, const FOasisV23Settings& Settings,
        FOasisV23Result& Result, TArray<TArray<FOasisSamplePoint>>& OutPoints, TArray<uint8>& Assigned);
}
