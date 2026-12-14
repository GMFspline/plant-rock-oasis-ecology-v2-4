#pragma once

#include "CoreMinimal.h"
#include "OasisV23Settings.h"

struct FOasisEcologyCache;
struct FOasisSpeciesProfile;
struct FOasisTerrainData;

struct FOasisV23SpeciesField
{
    TArray<float> Coverage, PatchArea, Roughness, Fractal, KernelCoverage, KernelInfluence, Threshold, Classification, Eligible;
    TArray<float> Factors[8];
    int32 CandidateCount = 0, TargetCount = 0, InitialCount = 0, FinalCount = 0, PreKernelTarget = 0;
    int32 PromotedCells = 0, InhibitedCells = 0;
    double KernelMassBefore = 0., KernelMassRaw = 0., KernelMassAfter = 0.;
};

struct FOasisV23Result
{
    using FSpecies = FOasisV23SpeciesField;
    TArray<FSpecies> Species;
    TArray<float> Levels[3];
    bool bPointsReady = false;
    double CoverageSeconds = 0., PatchSeconds = 0., FractalSeconds = 0., ClassificationSeconds = 0.;
    double RefillSeconds = 0., LevelsSeconds = 0., KernelSeconds = 0.;
};

namespace OasisV23
{
    int32 Layer(const FOasisSpeciesProfile& Profile);
    void GenerateLevels(FOasisEcologyCache& Cache, const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV23Settings& Settings, int32 Seed);
}
