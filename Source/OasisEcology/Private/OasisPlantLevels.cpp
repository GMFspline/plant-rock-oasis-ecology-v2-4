#include "OasisV23.h"
#include "OasisCoverageClassification.h"
#include "OasisDeformationKernel.h"
#include "OasisEcologyCache.h"
#include "Engine/StaticMesh.h"

int32 OasisV23::Layer(const FOasisSpeciesProfile& Profile)
{
    return FMath::Clamp(int32(Profile.V23.PlantLayer), 0, 2);
}

void OasisV23::GenerateLevels(FOasisEcologyCache& Cache, const TArray<FOasisSpeciesProfile>& Profiles,
    const FOasisV23Settings& Settings, int32 Seed)
{
    FOasisV23Result& Result = Cache.V23;
    Result.LevelsSeconds = Result.ClassificationSeconds = Result.RefillSeconds = Result.KernelSeconds = 0.;
    const FOasisTerrainData& T = Cache.Terrain;
    const int32 Count = T.ValidMask.Num();
    const float Spacings[] = { Settings.CanopySpacing, Settings.ShrubSpacing, Settings.GroundCoverSpacing };
    TArray<int32> Groups[3], Sources;
    for (int32 S = 0; S < Profiles.Num(); ++S)
    {
        auto& Field = Result.Species[S];
        Field.KernelCoverage = Field.Coverage;
        Field.KernelInfluence.Init(0.f, Count);
        Field.Threshold.Reset();
        Field.Classification.Reset();
        Field.CandidateCount = Field.TargetCount = Field.InitialCount = Field.FinalCount = Field.PreKernelTarget = 0;
        Field.PromotedCells = Field.InhibitedCells = 0;
        Field.KernelMassBefore = Field.KernelMassRaw = Field.KernelMassAfter = 0.;
        bool bHasMesh = false;
        for (UStaticMesh* Mesh : Profiles[S].MeshVariants) if (IsValid(Mesh)) { bHasMesh = true; break; }
        if (bHasMesh) Groups[Settings.bEnableMultiplePlantLevels ? Layer(Profiles[S]) : 2].Add(S);
    }
    for (auto& Level : Result.Levels) Level.Init(0.f, Count);
    TArray<FOasisSamplePoint> Reusable;
    TArray<FVector2D> Occupied;
    TArray<float> Domain;
    for (int32 L = 0; L < 3; ++L)
    {
        const TArray<int32>& Targets = Groups[L];
        if (!Targets.Num()) continue;
        if (Settings.bEnableDeformationKernel) ApplyKernel(T, Profiles, Cache.Points, Sources, Targets, Settings, Result);
        const double Start = FPlatformTime::Seconds();
        Domain.Init(0.f, Count);
        int32 Attempts = 4;
        for (int32 S : Targets)
        {
            const auto& Field = Result.Species[S];
            for (int32 I = 0; I < Count; ++I)
                if (Field.Eligible[I] > 0.f && Field.Coverage[I] > 0.f) Domain[I] = 1.f;
            Attempts = FMath::Max(Attempts, Profiles[S].BridsonAttempts);
        }
        TArray<FOasisSamplePoint> Candidates;
        const int32 LayerSeed = static_cast<int32>(uint32(Seed) ^ (0xb8274e35u * uint32(L + 1)));
        OasisDistribution::SampleLevel(T, Cache.Environment, Domain, Spacings[L], Settings.LayerCandidateLimit,
            Attempts, LayerSeed, Reusable, Occupied, Candidates);
        UE_LOG(LogTemp, Display, TEXT("V2.3 layer %d: raw candidates=%d layer limit=%d reached=%d"),
            L, Candidates.Num(), Settings.LayerCandidateLimit, int32(Candidates.Num() == FMath::Clamp(Settings.LayerCandidateLimit, 0, 50000)));
        Result.LevelsSeconds += FPlatformTime::Seconds() - Start;
        TArray<uint8> Assigned;
        Classify(Cache, Profiles, Targets, Candidates, Settings, Result, Cache.Points, Assigned);
        const double Finish = FPlatformTime::Seconds();
        TArray<FOasisSamplePoint> NextReusable;
        for (int32 J = 0; J < Candidates.Num(); ++J)
        {
            if (!Assigned[J]) NextReusable.Add(Candidates[J]);
        }
        for (const FOasisSamplePoint& Old : Reusable)
        {
            const int32 Cell = T.NearestIndex(Old.Position);
            if (Cell != INDEX_NONE && Domain[Cell] <= 0.f) NextReusable.Add(Old);
        }
        Reusable = MoveTemp(NextReusable);
        for (int32 S : Targets)
        {
            Sources.Add(S);
            for (const auto& Point : Cache.Points[S])
            {
                Occupied.Add(Point.Position);
                const int32 Index = T.NearestIndex(Point.Position);
                if (Index != INDEX_NONE) Result.Levels[Layer(Profiles[S])][Index] = 1.f;
            }
        }
        Result.LevelsSeconds += FPlatformTime::Seconds() - Finish;
    }
    Result.bPointsReady = true;
}
