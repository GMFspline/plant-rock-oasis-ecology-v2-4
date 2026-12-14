#pragma once

#include "OasisV23.h"

namespace OasisV23
{
    // Factor order: moisture, salinity, groundwater, oasis influence, slope, flow, habitat, water distance.
    float AggregateCoverageFactors(const float (&Factors)[8], EOasisV23Aggregation Mode);
    // Seeded signed 2D Simplex in [-1,1].
    float Simplex2D(const FVector2D& Position, uint32 Seed);
    // Blended FBM in [0,1]; a zero cell size disables the grid sampling frequency limit.
    float FractalFBM(const FVector2D& LocalPositionCm, float PatchAreaM2, float Roughness,
        const FOasisV23Settings& Settings, uint32 Seed, float CellSizeCm = 0.f);

    void BuildFields(const FOasisEcologyCache& Cache, const TArray<FOasisSpeciesProfile>& Profiles,
        const FOasisV23Settings& Settings, int32 Seed, FOasisV23Result& Out);
}
