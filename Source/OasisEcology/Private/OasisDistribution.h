#pragma once

#include "CoreMinimal.h"
#include "OasisClusterSettings.h"
#include "OasisEcologyTypes.h"

struct FOasisEnvironmentField;
struct FOasisHabitatData;
struct FOasisSpeciesProfile;
struct FOasisTerrainData;

struct FOasisClusterBoundary
{
    // Unit radial factors, uniformly indexed in angle around the local ellipse.
    TArray<float, TInlineAllocator<16>> RadialScale;
    float Aspect = 1.f;
    float Sin = 0.f, Cos = 1.f;
};

struct FOasisSpeciesField
{
    TArray<float> Suitability;
    TArray<float> Density;
    TArray<FOasisClusterCenter> Centers;
    TArray<float> ClusterMask, Dispersal, Coverage;
    TArray<int32> ClusterOwner;
    TArray<FOasisClusterBoundary> ClusterBoundaries;
    EOasisClusterLayer ClusterLayer = EOasisClusterLayer::General;
    int32 CommunitySeedOffset = 0;
    bool bUseClusters = false;
    bool bUseExtendedSuitability = false;
    double SuitabilitySeconds = 0., CenterSeconds = 0., BoundarySeconds = 0.;
};

struct FOasisSamplePoint
{
    FVector2D Position;
    float Suitability = 0.f;
    float Density = 0.f;
    int32 ClusterId = INDEX_NONE;
    FVector V24Scale = FVector(1.f);
    float V24Yaw = 0.f;
};

namespace OasisDistribution
{
    namespace Private
    {
        struct FClusterKernel
        {
            FClusterKernel(const FOasisClusterCenter& InCenter, float Aspect);
            float Influence(const FVector2D& Position) const;

            const FOasisClusterCenter& Center;
            float MinorRadius, Sin, Cos, InvMajor, InvMinor;
        };

        float Bound(float Value, float Min, float Max, float Fallback);
        int32 CellCount(const FOasisTerrainData& T);
        uint32 SpeciesSeed(int32 Seed, FName Name, uint32 Stage);
        FVector2D SlopeRange(const FOasisSpeciesProfile& P);
        float ClusterAspect(const FOasisSpeciesProfile& P);
        float FloodLimit(const FOasisSpeciesProfile& P);
        float SuitabilityLimit(const FOasisSpeciesProfile& P);
    }

    void BuildSuitability(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const FOasisSpeciesProfile& Profile, FOasisSpeciesField& Field, const FOasisHabitatData* Habitat = nullptr);
    void BuildDensity(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const FOasisSpeciesProfile& Profile, int32 Seed, FOasisSpeciesField& Field);
    void Sample(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const FOasisSpeciesProfile& Profile, const FOasisSpeciesField& Field, int32 Seed, TArray<FOasisSamplePoint>& Out,
        const TArray<FVector2D>* BlockingStems = nullptr);
    void SampleLevel(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const TArray<float>& Domain, float Spacing, int32 Limit, int32 Attempts, int32 Seed,
        const TArray<FOasisSamplePoint>& Reusable, const TArray<FVector2D>& Occupied, TArray<FOasisSamplePoint>& Out);
}
