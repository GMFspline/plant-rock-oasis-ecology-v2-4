#include "OasisCoverageClassification.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "OasisV23.h"
#include "HAL/PlatformTime.h"

namespace OasisV23
{
namespace
{
    using namespace OasisDistribution::Private;

    float Unit(float Value) { return Bound(Value, 0.f, 1.f, 0.f); }

    struct FCandidate
    {
        int32 Id;
        float Fractal, Coverage, Suitability;
    };

    // A bin width at least as large as the tested radius makes a 3x3 walk sufficient.
    class FSpacingIndex
    {
    public:
        float Step = 1.f;
        FVector2D Origin = FVector2D::ZeroVector;

        void Add(const FVector2D& P, float Clearance = 0.f)
        {
            FIntPoint Cell;
            if (Key(P, Cell)) Bins.FindOrAdd(Cell).Add(FEntry{P, Clearance});
        }

        bool Allows(const FVector2D& P, float Distance) const
        {
            FIntPoint Cell;
            if (!Key(P, Cell)) return false;
            for (int32 Y = Cell.Y - 1; Y <= Cell.Y + 1; ++Y)
                for (int32 X = Cell.X - 1; X <= Cell.X + 1; ++X)
                    if (const auto* Near = Bins.Find(FIntPoint(X, Y)))
                        for (const FEntry& Other : *Near)
                            if (FVector2D::DistSquared(P, Other.Position) < FMath::Square(FMath::Max(Distance, Other.Clearance)))
                                return false;
            return true;
        }

    private:
        bool Key(const FVector2D& P, FIntPoint& Out) const
        {
            const FVector2D Local = (P - Origin) / Step;
            if (!FMath::IsFinite(Local.X) || !FMath::IsFinite(Local.Y)
                || FMath::Abs(Local.X) > 1.e9f || FMath::Abs(Local.Y) > 1.e9f) return false;
            Out = FIntPoint(FMath::FloorToInt(Local.X), FMath::FloorToInt(Local.Y));
            return true;
        }

        struct FEntry { FVector2D Position; float Clearance; };
        TMap<FIntPoint, TArray<FEntry, TInlineAllocator<2>>> Bins;
    };

    struct FSpeciesPass
    {
        int32 Species = INDEX_NONE;
        float StemClearance = 0.f, PriorClearance = 0.f;
        bool bHasStem = false;
        FSpacingIndex Spacing;
        TArray<FCandidate> Ascending;
    };

    template <typename At>
    float Quantile(int32 Count, float C, At ValueAt)
    {
        if (Count <= 0) return 1.f;
        const float Rank = float(Count - 1) * (1.f - C);
        const int32 Low = FMath::FloorToInt(Rank), High = FMath::Min(Low + 1, Count - 1);
        return FMath::Lerp(ValueAt(Low), ValueAt(High), Rank - Low);
    }

    bool Participates(int32 Id, uint32 Salt, float Density)
    {
        if (Density >= 1.f) return true;
        uint32 Hash = uint32(Id) ^ Salt;
        Hash = (Hash ^ (Hash >> 16)) * 0x7feb352du;
        Hash = (Hash ^ (Hash >> 15)) * 0x846ca68bu;
        Hash ^= Hash >> 16;
        return float(Hash >> 8) * (1.f / 16777216.f) < Density;
    }
}

int32 UpperTailStart(int32 Count, float Coverage)
{
    if (Count <= 0) return 0;
    const float C = Unit(Coverage);
    if (C <= 0.f) return Count;
    return FMath::CeilToInt(float(Count - 1) * (1.f - C));
}

float CoverageQuantile(const TArray<float>& Ascending, float Coverage)
{
    return Quantile(Ascending.Num(), Unit(Coverage), [&](int32 Rank) { return Ascending[Rank]; });
}

void Classify(const FOasisEcologyCache& Cache, const TArray<FOasisSpeciesProfile>& Profiles,
    const TArray<int32>& Targets, const TArray<FOasisSamplePoint>& Candidates, const FOasisV23Settings& Settings,
    FOasisV23Result& Result, TArray<TArray<FOasisSamplePoint>>& OutPoints, TArray<uint8>& Assigned)
{
    const double Start = FPlatformTime::Seconds();
    const FOasisTerrainData& T = Cache.Terrain;
    const FOasisEnvironmentField& E = Cache.Environment;
    const int32 Count = CellCount(T);
    Assigned.Init(0, Candidates.Num());
    if (OutPoints.Num() < Profiles.Num()) OutPoints.SetNum(Profiles.Num());

    const FVector2D Origin(T.WorldOrigin.X, T.WorldOrigin.Y);
    TArray<FSpeciesPass> Passes;
    TSet<int32> TargetIds;
    FSpacingIndex PriorStems;
    FSpacingIndex CurrentStems;
    PriorStems.Origin = CurrentStems.Origin = Origin;
    const float LevelSpacings[] = {Settings.CanopySpacing, Settings.ShrubSpacing, Settings.GroundCoverSpacing};
    const auto StemDistance = [&](int32 S, float Spacing)
    {
        const float Cells = Bound(Profiles[S].ClusterProfile.StemClearanceCells, 0.f, 2.f, .60f);
        return FMath::Min(Cells * T.CellSize, .55f * Spacing);
    };
    for (int32 S : Targets)
    {
        if (!Profiles.IsValidIndex(S) || !Result.Species.IsValidIndex(S) || TargetIds.Contains(S)) continue;
        TargetIds.Add(S);
        OutPoints[S].Reset();
        auto& F = Result.Species[S];
        F.Threshold.Init(1.f, Count);
        F.Classification.Init(0.f, Count);
        F.CandidateCount = F.TargetCount = F.PreKernelTarget = F.InitialCount = F.FinalCount = 0;
        if (!Count || !Cache.Species.IsValidIndex(S) || Cache.Species[S].Suitability.Num() != Count
            || F.Eligible.Num() != Count || F.Fractal.Num() != Count || F.Coverage.Num() != Count) continue;
        FSpeciesPass& Pass = Passes[Passes.AddDefaulted()];
        Pass.Species = S;
        Pass.Spacing.Step = Profiles[S].GetValidatedSpacingRange().X;
        Pass.Spacing.Origin = Origin;
        const int32 SpeciesLevel = OasisV23::Layer(Profiles[S]);
        Pass.bHasStem = SpeciesLevel < 2;
        if (Pass.bHasStem)
        {
            Pass.StemClearance = StemDistance(S, Pass.Spacing.Step);
            CurrentStems.Step = FMath::Max(CurrentStems.Step, Pass.StemClearance);
        }
        const int32 SamplingLevel = Settings.bEnableMultiplePlantLevels ? SpeciesLevel : 2;
        const float LevelGap = Bound(LevelSpacings[SamplingLevel], 10.f, 100000.f, 100.f);
        Pass.PriorClearance = FMath::Max(LevelGap, Pass.StemClearance);
        PriorStems.Step = FMath::Max(PriorStems.Step, Pass.PriorClearance);
    }

    for (int32 S = 0; S < Profiles.Num(); ++S)
    {
        if (TargetIds.Contains(S) || !OutPoints[S].Num()) continue;
        const float Gap = OasisV23::Layer(Profiles[S]) < 2 ? StemDistance(S, Profiles[S].GetValidatedSpacingRange().X) : 0.f;
        PriorStems.Step = FMath::Max(PriorStems.Step, Gap);
    }
    for (int32 S = 0; S < Profiles.Num(); ++S)
    {
        if (TargetIds.Contains(S) || !OutPoints[S].Num()) continue;
        const float Gap = OasisV23::Layer(Profiles[S]) < 2 ? StemDistance(S, Profiles[S].GetValidatedSpacingRange().X) : 0.f;
        for (const FOasisSamplePoint& P : OutPoints[S]) PriorStems.Add(P.Position, Gap);
    }

    // Geometry and environmental samples are shared by all species on this layer.
    struct FGeometry
    {
        int32 Cell = INDEX_NONE;
        float Slope = 0.f, Flooding = 0.f, WaterDistance = -1.f;
    };
    TArray<FGeometry> Geometry;
    Geometry.SetNum(Candidates.Num());
    if (Passes.Num() && (T.NativeHeight.Num() || T.NormalMap.Num() == Count))
    {
        for (int32 I = 0; I < Candidates.Num(); ++I)
        {
            const FVector2D& P = Candidates[I].Position;
            if (!FMath::IsFinite(P.X) || !FMath::IsFinite(P.Y)) continue;
            const int32 Cell = T.NearestIndex(P);
            if (Cell == INDEX_NONE || (T.WaterMask.IsValidIndex(Cell) && T.WaterMask[Cell])) continue;
            float Z;
            FVector Normal;
            if (!T.Surface(P, Z, Normal) || !FMath::IsFinite(Z) || Normal.ContainsNaN()
                || OasisPipeline::InPermanentWater(E, P)) continue;
            const float Slope = T.Sample(T.SlopeMap, P), Flooding = T.Sample(E.Flooding, P);
            if (!FMath::IsFinite(Slope) || !FMath::IsFinite(Flooding)) continue;
            auto& G = Geometry[I];
            G.Cell = Cell;
            G.Slope = Slope;
            G.Flooding = Flooding;
            if (E.WaterDistance.Num() == Count && E.WaterDistance[Cell] >= 0.f)
            {
                const float Distance = T.Sample(E.WaterDistance, P);
                if (FMath::IsFinite(Distance) && Distance >= 0.f) G.WaterDistance = Distance;
            }
        }
    }

    struct FOffer { int32 Pass, Rank; };
    TArray<FOffer> Offers;
    for (int32 Slot = 0; Slot < Passes.Num(); ++Slot)
    {
        auto& Pass = Passes[Slot];
        const int32 S = Pass.Species;
        auto& F = Result.Species[S];
        const auto& P = Profiles[S];
        const auto& Legacy = Cache.Species[S];
        const auto& Coverage = Settings.bEnableDeformationKernel && F.KernelCoverage.Num() == Count ? F.KernelCoverage : F.Coverage;
        const int32 Limit = FMath::Clamp(P.MaxInstances, 0, 50000);
        const FVector2D Slopes = SlopeRange(P);
        const float Minimum = SuitabilityLimit(P), FloodMax = FloodLimit(P);
        const float Density = Bound(P.V23.CandidateDensity, .01f, 1.f, 1.f);
        const uint32 Salt = SpeciesSeed(0, P.SpeciesName, 0xa3bdd5ebu);
        const bool bWetland = P.ClusterProfile.Layer == EOasisClusterLayer::Wetland;
        const float DistanceLimit = bWetland ? Bound(P.ClusterProfile.MaxWaterDistance, 0.f, 1000000.f, 0.f) : 0.f;
        double Desired = 0., Before = 0.;
        for (int32 I = 0; I < Geometry.Num(); ++I)
        {
            const auto& G = Geometry[I];
            const int32 Cell = G.Cell;
            if (Cell == INDEX_NONE || F.Eligible[Cell] <= 0.f || G.Flooding > FloodMax || G.Slope < Slopes.X || G.Slope > Slopes.Y
                || ((bWetland || P.bRequireWaterSource) && G.WaterDistance < 0.f)
                || (DistanceLimit > 0.f && G.WaterDistance > DistanceLimit) || !Participates(I, Salt, Density)) continue;
            const FVector2D& Position = Candidates[I].Position;
            if (!PriorStems.Allows(Position, Pass.PriorClearance)) continue;
            const float Suitability = T.Sample(Legacy.Suitability, Position);
            if (!(Legacy.Suitability[Cell] > 0.f && Legacy.Suitability[Cell] >= Minimum && Suitability > 0.f && Suitability >= Minimum)) continue;
            const float C = Unit(T.Sample(Coverage, Position));
            Before += Unit(T.Sample(F.Coverage, Position));
            Desired += C;
            Pass.Ascending.Add(FCandidate{I, Unit(T.Sample(F.Fractal, Position)), C, Suitability});
        }
        F.CandidateCount = Pass.Ascending.Num();
        F.PreKernelTarget = FMath::Min(Limit, FMath::RoundToInt(float(Before)));
        F.TargetCount = FMath::Min(Limit, FMath::RoundToInt(float(Desired)));
        Pass.Ascending.Sort([](const FCandidate& A, const FCandidate& B)
        {
            // When the tail cuts a tie, the earlier candidate is inside it first.
            return A.Fractal != B.Fractal ? A.Fractal < B.Fractal : A.Id > B.Id;
        });
        if (Settings.bEnableCoverageClassification)
        {
            for (int32 Cell = 0; Cell < Count; ++Cell)
            {
                if (!(F.Eligible[Cell] > 0.f)) continue;
                F.Threshold[Cell] = Quantile(F.CandidateCount, Unit(Coverage[Cell]),
                    [&](int32 Rank) { return Pass.Ascending[Rank].Fractal; });
            }
        }
        else
        {
            F.Threshold.Init(0.f, Count);
        }
        if (!F.TargetCount) continue;
        for (int32 Rank = 0; Rank < F.CandidateCount; ++Rank)
        {
            const auto& C = Pass.Ascending[Rank];
            if (C.Coverage > 0.f && (!Settings.bEnableCoverageClassification || Rank >= UpperTailStart(F.CandidateCount, C.Coverage)))
                Offers.Add(FOffer{Slot, Rank});
        }
    }

    // An offer only wins if the candidate is still free and that species can accept it.
    // Stable candidate/species tie-breaks thus also apply when the fractal is disabled.
    Offers.Sort([&](const FOffer& A, const FOffer& B)
    {
        const auto& CA = Passes[A.Pass].Ascending[A.Rank];
        const auto& CB = Passes[B.Pass].Ascending[B.Rank];
        if (!Settings.bEnableCoverageClassification && CA.Id != CB.Id) return CA.Id < CB.Id;
        if (CA.Fractal != CB.Fractal) return CA.Fractal > CB.Fractal;
        return CA.Id != CB.Id ? CA.Id < CB.Id : A.Pass < B.Pass;
    });
    const auto CanPlace = [&](const FSpeciesPass& Pass, const FCandidate& Choice)
    {
        if (Assigned[Choice.Id]) return false;
        const FVector2D& Position = Candidates[Choice.Id].Position;
        return Pass.Spacing.Allows(Position, Pass.Spacing.Step)
            && (!Pass.bHasStem || CurrentStems.Allows(Position, Pass.StemClearance));
    };
    const auto Place = [&](FSpeciesPass& Pass, const FCandidate& Choice)
    {
        auto& F = Result.Species[Pass.Species];
        if (OutPoints[Pass.Species].Num() >= F.TargetCount || !CanPlace(Pass, Choice)) return false;
        FOasisSamplePoint Point = Candidates[Choice.Id];
        Point.Suitability = Choice.Suitability;
        Point.Density = Choice.Coverage;
        Point.ClusterId = INDEX_NONE;
        Pass.Spacing.Add(Point.Position);
        // Canopy/shrub bases respect the larger of the two species' clearances.
        if (Pass.bHasStem) CurrentStems.Add(Point.Position, Pass.StemClearance);
        OutPoints[Pass.Species].Add(Point);
        Assigned[Choice.Id] = 1;
        F.Classification[Geometry[Choice.Id].Cell] = 1.f;
        return true;
    };
    for (const FOffer& Offer : Offers)
    {
        auto& Pass = Passes[Offer.Pass];
        Place(Pass, Pass.Ascending[Offer.Rank]);
    }
    for (const auto& Pass : Passes) Result.Species[Pass.Species].InitialCount = OutPoints[Pass.Species].Num();
    Result.ClassificationSeconds += FPlatformTime::Seconds() - Start;

    if (Settings.bEnableCoverageClassification && Settings.bEnableCoverageRefill)
    {
        const double RefillStart = FPlatformTime::Seconds();
        const float Tolerance = Unit(Settings.CoverageTolerance);
        const int32 Iterations = FMath::Clamp(Settings.RefillIterations, 0, 8);
        TArray<int32> Remaining;
        for (int32 Iteration = 0; Iteration < Iterations; ++Iteration)
        {
            bool bProgress = false;
            for (auto& Pass : Passes)
            {
                const auto& F = Result.Species[Pass.Species];
                const int32 Deficit = F.TargetCount - OutPoints[Pass.Species].Num();
                if (Deficit <= FMath::FloorToInt(Tolerance * F.CandidateCount)) continue;
                Remaining.Reset();
                for (int32 Rank = 0; Rank < F.CandidateCount; ++Rank)
                {
                    const auto& C = Pass.Ascending[Rank];
                    if (C.Coverage > 0.f && CanPlace(Pass, C)) Remaining.Add(Rank);
                }
                if (!Remaining.Num()) continue;
                // Recompute the threshold rank for the exact shortage in the remaining distribution.
                const int32 Cut = FMath::Max(0, Remaining.Num() - Deficit);
                for (int32 I = Remaining.Num() - 1; I >= Cut; --I)
                    bProgress |= Place(Pass, Pass.Ascending[Remaining[I]]);
            }
            if (!bProgress) break;
        }
        Result.RefillSeconds += FPlatformTime::Seconds() - RefillStart;
    }
    for (const auto& Pass : Passes) Result.Species[Pass.Species].FinalCount = OutPoints[Pass.Species].Num();
}
}
