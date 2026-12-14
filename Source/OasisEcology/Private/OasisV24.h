#pragma once

#include "CoreMinimal.h"
#include "OasisV24Settings.h"

struct FOasisSpeciesProfile;
struct FOasisV24SpeciesProfile;
struct FOasisEcologyCache;

struct FOasisV24Field
{
    TArray<float> S, K, Seed, B, F, R, Death, Propagation;
    TArray<FVector2D> Centers;
    int32 Attempts = 0, ParentAttempts = 0, ParentLandRejected = 0, HabitatRejected = 0;
    int32 Target = 0, Truncated = 0, SpacingRejected = 0, LandRejected = 0, GroundPatches = 0;
};

struct FOasisV24Result
{
    int32 W = 0, H = 0, Iterations = 0;
    float Step = 0.f;
    FVector2D Origin = FVector2D::ZeroVector;
    TArray<uint8> Land;
    TArray<int32> TerrainIndex;
    TArray<FOasisV24Field> Fields;
    TArray<float> Shade;
    TArray<TArray<float>> Frames;
    TArray<int32> FrameSteps;
    TArray<double> IterationSeconds;
    bool bConverged = false;
    double FieldSeconds = 0., CASeconds = 0., WoodySeconds = 0., PlacementSeconds = 0.;
    FVector2D Position(int32 I) const { return Origin + FVector2D((I % W + .5f)*Step, (I / W + .5f)*Step); }
    int32 Index(FVector2D P) const
    {
        if (!(Step > 0.f) || P.ContainsNaN()) return INDEX_NONE;
        const int32 X = FMath::FloorToInt((P.X-Origin.X)/Step), Y = FMath::FloorToInt((P.Y-Origin.Y)/Step);
        return X >= 0 && X < W && Y >= 0 && Y < H ? Y*W+X : INDEX_NONE;
    }
};

namespace OasisV24
{
    void Defaults(FName Name, FOasisV24SpeciesProfile& Out);
    bool BuildFields(const FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& P, const FOasisV24Settings& Settings, FOasisV24Result& V);
    void GroundCA(const FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& P, const FOasisV24Settings& Settings, int32 Seed, FOasisV24Result& V, bool bReverseTraversal = false);
    void Woody(FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& P, const FOasisV24Settings& Settings, int32 Seed, FOasisV24Result& V);
    void PlaceGround(FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& P, const FOasisV24Settings& Settings, int32 Seed, FOasisV24Result& V);
}
