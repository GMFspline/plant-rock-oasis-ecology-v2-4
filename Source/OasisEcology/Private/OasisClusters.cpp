#include "OasisClusters.h"
#include "OasisDistribution.h"
#include "OasisHabitat.h"
#include "OasisInfluence.h"
#include "OasisPipeline.h"
#include "OasisSpeciesProfile.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"

bool FOasisClusterSettings::MatchesGeneration(const FOasisClusterSettings& Other) const
{
    const auto Same = [](float A, float B) { return A == B || (FMath::IsNaN(A) && FMath::IsNaN(B)); };
    return bEnabled == Other.bEnabled && (!bEnabled || (SeedOffset == Other.SeedOffset && Same(DensityMultiplier, Other.DensityMultiplier)
        && Same(BoundaryIrregularity, Other.BoundaryIrregularity) && Same(CompositionStrength, Other.CompositionStrength)
        && Same(ClusterCountMultiplier, Other.ClusterCountMultiplier) && Same(CoverageScale, Other.CoverageScale)
        && Same(LocalAggregation, Other.LocalAggregation) && Same(CoreDensityMultiplier, Other.CoreDensityMultiplier)
        && Same(MoistDensityMultiplier, Other.MoistDensityMultiplier) && Same(WetlandDensityMultiplier, Other.WetlandDensityMultiplier)
        && Same(SalineDensityMultiplier, Other.SalineDensityMultiplier) && Same(AridDensityMultiplier, Other.AridDensityMultiplier)
        && Same(GrassDensityMultiplier, Other.GrassDensityMultiplier)));
}

namespace OasisClusters
{
using namespace OasisDistribution::Private;

namespace
{
    constexpr int32 DirectionCount = 16;
    constexpr float TwoPi = 2.f * PI;

    float At(const TArray<float>& Map, int32 I, float Fallback)
    {
        return Map.IsValidIndex(I) && FMath::IsFinite(Map[I]) ? Map[I] : Fallback;
    }

    float Unit(float Value) { return Bound(Value, 0.f, 1.f, 0.f); }

    FVector2D Range(const FVector2D& Value, float Min, float Max, const FVector2D& Defaults)
    {
        const float A = Bound(Value.X, Min, Max, Defaults.X), B = Bound(Value.Y, Min, Max, Defaults.Y);
        return FVector2D(FMath::Min(A, B), FMath::Max(A, B));
    }

    float Outside(float Value, const FVector2D& Band)
    {
        return FMath::Max(0.f, FMath::Max(Band.X - Value, Value - Band.Y));
    }

    float Gaussian(float Delta, float Width) { return FMath::Exp(-.5f * FMath::Square(Delta / Width)); }

    float Smooth(float Value)
    {
        const float X = Unit(Value);
        return X * X * (3.f - 2.f * X);
    }

    void ResetClusters(FOasisSpeciesField& F)
    {
        F.Density.Reset();
        F.Centers.Reset();
        F.ClusterMask.Reset();
        F.Dispersal.Reset();
        F.Coverage.Reset();
        F.ClusterOwner.Reset();
        F.ClusterBoundaries.Reset();
        F.bUseClusters = false;
        F.CommunitySeedOffset = 0;
        F.CenterSeconds = F.BoundarySeconds = 0.;
    }

    bool IsWaterCell(const FOasisTerrainData& T, const FOasisEnvironmentField& E, int32 I)
    {
        return T.WaterMask.IsValidIndex(I) ? T.WaterMask[I] != 0 : OasisPipeline::InPermanentWater(E, T.Position(I));
    }

    float InfluenceScore(const FOasisInfluenceData& A, EOasisClusterLayer Layer, int32 I)
    {
        const float Source = Unit(At(A.LocalWaterInfluence, I, 0.f));
        const float Ground = Unit(At(A.GroundwaterInfluence, I, 0.f));
        const float Terrain = Unit(At(A.TerrainInfluence, I, 0.f));
        const float Potential = Unit(At(A.VegetationPotential, I, 0.f));
        const float Oasis = Unit(At(A.OasisInfluence, I, 0.f));
        const float Connected = Unit(At(A.Connectivity, I, 0.f));
        switch (Layer)
        {
        case EOasisClusterLayer::Canopy:      return .55f * Oasis + .25f * Ground + .20f * Connected;
        case EOasisClusterLayer::Shrub:       return .34f * Ground + .29f * Potential + .20f * Connected + .17f * Terrain;
        case EOasisClusterLayer::Wetland:     return .70f * Source + .20f * Ground + .10f * Potential;
        case EOasisClusterLayer::Halophyte:   return .40f * Terrain + .35f * Ground + .25f * Potential;
        case EOasisClusterLayer::GroundCover: return .54f * Potential + .28f * Terrain + .18f * Ground;
        default:                            return .55f * Potential + .30f * Oasis + .15f * Connected;
        }
    }

    float HabitatDensity(const FOasisHabitatData& H, int32 I, const float* Multipliers)
    {
        if (!H.Cells.IsValidIndex(I)) return 1.f;
        float Total = 0.f, Weighted = 0.f;
        for (int32 J = 0; J < OasisHabitatCount; ++J)
        {
            const float W = Unit(H.Cells[I].Weights[J]);
            Total += W;
            Weighted += W * Multipliers[J];
        }
        return Total > SMALL_NUMBER ? Weighted / Total : 1.f;
    }

    float Composition(const TArray<const FOasisSpeciesField*>& Guides, EOasisClusterLayer Layer, int32 I)
    {
        float Canopy = 0.f, Shrub = 0.f, Wetland = 0.f, Salt = 0.f;
        for (const FOasisSpeciesField* Guide : Guides)
        {
            if (!Guide || !Guide->bUseClusters || !Guide->ClusterMask.IsValidIndex(I)) continue;
            const float M = Guide->ClusterMask[I];
            switch (Guide->ClusterLayer)
            {
            case EOasisClusterLayer::Canopy:    Canopy = FMath::Max(Canopy, M); break;
            case EOasisClusterLayer::Shrub:     Shrub = FMath::Max(Shrub, M); break;
            case EOasisClusterLayer::Wetland:   Wetland = FMath::Max(Wetland, M); break;
            case EOasisClusterLayer::Halophyte: Salt = FMath::Max(Salt, M); break;
            default: break;
            }
        }
        const float TreeEdge = 4.f * Canopy * (1.f - Canopy);
        switch (Layer)
        {
        case EOasisClusterLayer::Shrub:       return 1.f + .32f * TreeEdge - .28f * Canopy * Canopy;
        case EOasisClusterLayer::Halophyte:   return 1.f + .12f * Shrub - .18f * Canopy - .52f * Wetland;
        case EOasisClusterLayer::GroundCover: return 1.f + .28f * FMath::Max(TreeEdge, Shrub) - .55f * Wetland - .36f * Salt;
        default:                            return 1.f;
        }
    }

    uint32 Mix(uint32 V)
    {
        V ^= V >> 16;
        V *= 0x7feb352du;
        V ^= V >> 15;
        V *= 0x846ca68bu;
        return V ^ (V >> 16);
    }

    float NoiseCorner(int32 X, int32 Y, uint32 Seed)
    {
        return float(Mix(Seed ^ (uint32(X) * 0x8da6b343u) ^ (uint32(Y) * 0xd8163841u)) >> 8) / 16777215.f;
    }

    float Noise(float X, float Y, uint32 Seed)
    {
        const int32 IX = FMath::FloorToInt(X), IY = FMath::FloorToInt(Y);
        return FMath::BiLerp(NoiseCorner(IX, IY, Seed), NoiseCorner(IX + 1, IY, Seed),
            NoiseCorner(IX, IY + 1, Seed), NoiseCorner(IX + 1, IY + 1, Seed), Smooth(X - IX), Smooth(Y - IY));
    }

    // Draw a non-uniform Poisson process on the grid (one candidate at most per cell),
    // then randomly order and thin it using a variable-distance hard-core exclusion hash.
    void BuildCenters(const FOasisTerrainData& T, const FOasisEnvironmentField& E, const FOasisSpeciesProfile& P,
        const FOasisClusterSettings& S, int32 Seed, FOasisSpeciesField& F)
    {
        const float CountScale = Bound(S.ClusterCountMultiplier, 0.f, 4.f, 1.f);
        const int32 Wanted = FMath::Min(128, FMath::RoundToInt(CountScale * FMath::Clamp(P.ClusterCount, 0, 128)));
        if (!Wanted) return;
        const float Minimum = SuitabilityLimit(P);
        const float Gamma = Bound(P.CenterGamma, .1f, 8.f, 2.f) * Bound(S.LocalAggregation, .25f, 4.f, 1.f);
        const float BaseGap = FMath::Max(.75f * T.CellSize, Bound(P.MinClusterSeparation, 0.f, 200000.f, 600.f));
        const float Alignment = Bound(P.ShoreAlignment, 0.f, 1.f, 0.f);
        const float AreaScale = Bound(S.CoverageScale, .1f, 4.f, 1.f)
            * Bound(P.ClusterProfile.RadiusMultiplier, .25f, 4.f, 1.f);
        const FVector2D Radius = Range(P.ClusterRadiusRange, 10.f, 200000.f, FVector2D(650.f, 1500.f)) * AreaScale;
        const FVector2D Origin(T.WorldOrigin.X, T.WorldOrigin.Y);
        const FVector2D End = T.Position(F.Suitability.Num() - 1);
        const auto Fitness = [&](int32 I) -> float
        {
            return F.Suitability[I] >= Minimum && F.Dispersal[I] > 0.f
                ? F.Suitability[I] * FMath::Lerp(.25f, 1.f, F.Dispersal[I]) : 0.f;
        };
        float Peak = 0.f;
        for (int32 I = 0; I < F.Suitability.Num(); ++I) Peak = FMath::Max(Peak, Fitness(I));
        if (!(Peak > 0.f)) return;

        TArray<float> Weights;
        Weights.SetNumUninitialized(F.Suitability.Num());
        double Sum = 0.;
        for (int32 I = 0; I < Weights.Num(); ++I)
        {
            const float Fit = Fitness(I);
            Weights[I] = Fit > 0.f ? FMath::Pow(Fit / Peak, Gamma) : 0.f;
            Sum += Weights[I];
        }
        if (!(Sum > 0.)) return;
        FRandomStream Random(static_cast<int32>(SpeciesSeed(Seed, P.SpeciesName, 0x9873ce5au)));
        // ClusterCount is the requested mean. Exponential arrivals draw the actual budget,
        // capped at 128, so even homogeneous terrain need not produce identical counts.
        int32 Budget = 0;
        float Arrival = 0.f;
        while (Budget < 128)
        {
            Arrival -= FMath::Loge(1.f - Random.FRand());
            if (Arrival > Wanted) break;
            ++Budget;
        }
        if (!Budget) return;
        const float LambdaScale = float(2.8 * Wanted / Sum); // oversample before hard-core thinning
        TArray<int32> Candidates;
        for (int32 I = 0; I < Weights.Num(); ++I)
            if (Weights[I] > 0.f && Random.FRand() < 1.f - FMath::Exp(-LambdaScale * Weights[I])) Candidates.Add(I);

        const float Bin = BaseGap * 1.55f; // maximum pair reach
        const auto Key = [&](const FVector2D& Position)
        {
            const FVector2D Local = (Position - Origin) / Bin;
            return FIntPoint(FMath::FloorToInt(Local.X), FMath::FloorToInt(Local.Y));
        };
        TArray<float> Gaps;
        TMap<FIntPoint, TArray<int32, TInlineAllocator<4>>> Hash;
        while (Candidates.Num() && F.Centers.Num() < Budget)
        {
            const int32 Slot = Random.RandRange(0, Candidates.Num() - 1);
            const int32 I = Candidates[Slot];
            Candidates.RemoveAtSwap(Slot, 1, false);
            const float Preference = Unit(Fitness(I) / Peak);
            const float JX = Random.FRandRange(-.28f, .28f) * T.CellSize;
            const float JY = Random.FRandRange(-.28f, .28f) * T.CellSize;
            const FVector2D Jittered = T.Position(I) + FVector2D(JX, JY);
            const FVector2D Position(FMath::Clamp(Jittered.X, Origin.X, End.X), FMath::Clamp(Jittered.Y, Origin.Y, End.Y));
            if (T.NearestIndex(Position) != I || OasisPipeline::InPermanentWater(E, Position)) continue;
            const float Gap = BaseGap * FMath::Lerp(1.55f, 1.f, Preference);
            const FIntPoint K = Key(Position);
            bool bFree = true;
            for (int32 Y = K.Y - 1; Y <= K.Y + 1 && bFree; ++Y)
                for (int32 X = K.X - 1; X <= K.X + 1 && bFree; ++X)
                    if (const auto* Near = Hash.Find(FIntPoint(X, Y)))
                        for (int32 J : *Near)
                            if (FVector2D::DistSquared(Position, F.Centers[J].Position) < FMath::Square(.5f * (Gap + Gaps[J])))
                            {
                                bFree = false;
                                break;
                            }
            if (!bFree) continue;
            FOasisClusterCenter C;
            C.Position = Position;
            C.Radius = Random.FRandRange(Radius.X, Radius.Y);
            C.Strength = Random.FRandRange(.76f, 1.f) * FMath::Lerp(.68f, 1.f, Preference);
            C.Rotation = Random.FRandRange(-PI, PI);
            if (Alignment > 0.f && E.ShoreTangent.IsValidIndex(I) && At(E.WaterDistance, I, -1.f) >= 0.f)
            {
                const FVector2D Tangent = E.ShoreTangent[I];
                if (FMath::IsFinite(Tangent.X) && FMath::IsFinite(Tangent.Y) && Tangent.SizeSquared() > SMALL_NUMBER)
                {
                    float Turn = FMath::UnwindRadians(FMath::Atan2(Tangent.Y, Tangent.X) - C.Rotation);
                    if (Turn > .5f * PI) Turn -= PI;
                    if (Turn < -.5f * PI) Turn += PI;
                    C.Rotation += Turn * Alignment;
                }
            }
            Hash.FindOrAdd(K).Add(F.Centers.Add(C));
            Gaps.Add(Gap);
        }
    }

    float RadialScale(const FOasisClusterBoundary& B, float Angle)
    {
        if (B.RadialScale.Num() != DirectionCount) return 1.f;
        float U = FMath::Fmod(Angle, TwoPi) * (float(DirectionCount) / TwoPi);
        if (U < 0.f) U += DirectionCount;
        const int32 I = FMath::FloorToInt(U);
        return FMath::Lerp(B.RadialScale[I % DirectionCount], B.RadialScale[(I + 1) % DirectionCount], Smooth(U - I));
    }

    void BuildBoundaries(const FOasisTerrainData& T, const FOasisSpeciesProfile& P, const FOasisClusterSettings& S, int32 Seed,
        FOasisSpeciesField& F)
    {
        F.ClusterBoundaries.SetNum(F.Centers.Num());
        const float Roughness = FMath::Min(.45f, Bound(P.ClusterProfile.BoundaryRoughness, 0.f, .45f, .22f)
            * Bound(S.BoundaryIrregularity, 0.f, 2.f, 1.f));
        const float Aspect = ClusterAspect(P);
        const float Minimum = SuitabilityLimit(P);
        FRandomStream Random(static_cast<int32>(SpeciesSeed(Seed, P.SpeciesName, 0x4af0a129u)));
        for (int32 C = 0; C < F.Centers.Num(); ++C)
        {
            const FOasisClusterCenter& Center = F.Centers[C];
            FOasisClusterBoundary& B = F.ClusterBoundaries[C];
            B.Aspect = Aspect;
            FMath::SinCos(&B.Sin, &B.Cos, Center.Rotation);
            const float PhaseA = Random.FRandRange(-PI, PI), PhaseB = Random.FRandRange(-PI, PI), PhaseC = Random.FRandRange(-PI, PI);
            float OuterScale = 1.f;
            if (Roughness > 0.f)
            {
                B.RadialScale.SetNumUninitialized(DirectionCount);
                for (int32 I = 0; I < DirectionCount; ++I)
                {
                    const float A = I * (TwoPi / DirectionCount);
                    const float Signed = .49f * FMath::Sin(3.f * A + PhaseA) + .32f * FMath::Cos(5.f * A + PhaseB)
                        + .19f * FMath::Sin(7.f * A + PhaseC);
                    B.RadialScale[I] = 1.f + Signed * Roughness;
                    OuterScale = FMath::Max(OuterScale, B.RadialScale[I]);
                }
            }
            const float GX = (Center.Position.X - T.WorldOrigin.X) / T.CellSize;
            const float GY = (Center.Position.Y - T.WorldOrigin.Y) / T.CellSize;
            const float Extent = Center.Radius * OuterScale / T.CellSize;
            const float RX = FMath::Min(Extent * FMath::Sqrt(FMath::Square(B.Cos) + FMath::Square(B.Sin * Aspect)), float(T.Width));
            const float RY = FMath::Min(Extent * FMath::Sqrt(FMath::Square(B.Sin) + FMath::Square(B.Cos * Aspect)), float(T.Height));
            const float InvMajor = 1.f / Center.Radius, InvMinor = InvMajor / Aspect;
            for (int32 Y = FMath::Max(0, FMath::FloorToInt(GY - RY)); Y <= FMath::Min(T.Height - 1, FMath::CeilToInt(GY + RY)); ++Y)
                for (int32 X = FMath::Max(0, FMath::FloorToInt(GX - RX)); X <= FMath::Min(T.Width - 1, FMath::CeilToInt(GX + RX)); ++X)
                {
                    const int32 I = Y * T.Width + X;
                    if (F.Suitability[I] <= 0.f || F.Suitability[I] < Minimum || F.Dispersal[I] <= 0.f) continue;
                    const FVector2D D = T.Position(I) - Center.Position;
                    const float U = (D.X * B.Cos + D.Y * B.Sin) * InvMajor;
                    const float V = (D.Y * B.Cos - D.X * B.Sin) * InvMinor;
                    const float R2 = U * U + V * V;
                    if (R2 >= FMath::Square(OuterScale)) continue;
                    const float Rim = B.RadialScale.Num() ? RadialScale(B, FMath::Atan2(V, U)) : 1.f;
                    if (R2 >= FMath::Square(Rim)) continue;
                    const float Mask = Center.Strength * (1.f - Smooth(FMath::Sqrt(R2) / Rim));
                    if (Mask > F.ClusterMask[I])
                    {
                        F.ClusterMask[I] = Mask;
                        F.ClusterOwner[I] = C;
                    }
                }
        }
    }
}

void BuildSuitability(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisHabitatData* H, const FOasisInfluenceData* A, const FOasisSpeciesProfile& P, FOasisSpeciesField& F)
{
    const double Start = FPlatformTime::Seconds();
    ResetClusters(F);
    F.bUseExtendedSuitability = true;
    F.ClusterLayer = P.ClusterProfile.Layer;
    const int32 Count = CellCount(T);
    F.Suitability.Init(0.f, Count);
    const FOasisSpeciesClusterProfile& C = P.ClusterProfile;
    const FVector2D Water = Range(C.WaterDistanceRange, 0.f, 1000000.f, FVector2D(0.f, 5500.f));
    const FVector2D SaltRange = Range(C.SalinityRange, 0.f, 1.f, FVector2D(0.f, 1.f));
    const FVector2D Flood = Range(P.FloodingRange, 0.f, 1.f, FVector2D(0.f, .25f));
    const FVector2D Sun = Range(P.SolarExposureRange, 0.f, 1.f, FVector2D(0.f, 1.f));
    const FVector2D Slopes = SlopeRange(P);
    const float MaxDistance = Bound(C.MaxWaterDistance, 0.f, 1000000.f, 0.f);
    const float WaterFalloff = Bound(C.WaterDistanceFalloff, 1.f, 1000000.f, 3500.f);
    const float WaterAffinity = Bound(P.WaterAffinity, 0.f, 1.f, .45f);
    const float MaxFlood = FloodLimit(P);
    const float MoistOpt = Bound(P.MoistureOptimum, 0.f, 1.f, .47f), MoistTol = Bound(P.MoistureTolerance, .01f, 1.f, .28f);
    const float SaltOpt = Bound(P.SalinityOptimum, 0.f, 1.f, .25f), SaltTol = Bound(P.SalinityTolerance, .01f, 1.f, .3f);
    const float GroundOpt = Bound(P.GroundwaterPreference, 0.f, 1.f, .50f), GroundTol = Bound(P.GroundwaterTolerance, .01f, 1.f, .75f);
    const float DrainagePenalty = Bound(P.PoorDrainageSensitivity, 0.f, 1.f, .2f);
    const bool bWetland = C.Layer == EOasisClusterLayer::Wetland;
    const bool bCore = C.Layer == EOasisClusterLayer::Canopy;
    for (int32 I = 0; I < Count; ++I)
    {
        if (!T.ValidMask[I] || IsWaterCell(T, E, I)) continue;
        const float Shore = At(E.WaterDistance, I, -1.f);
        const float Effective = A ? At(A->EffectiveWaterDistance, I, Shore) : Shore;
        const float Distance = bWetland ? Shore : Effective;
        const float HardDistance = Distance >= 0.f ? Distance : Shore;
        if ((P.bRequireWaterSource && Distance < 0.f) || (MaxDistance > 0.f && HardDistance > MaxDistance)) continue;
        const float Slope = At(T.SlopeMap, I, 0.f);
        const float Flooding = Unit(At(E.Flooding, I, 0.f));
        if (Slope < Slopes.X || Slope > Slopes.Y || Flooding > MaxFlood) continue;
        const float Salt = Unit(H ? At(H->Salinity, I, At(E.Salinity, I, 0.f)) : At(E.Salinity, I, 0.f));
        if (Salt < SaltRange.X || Salt > SaltRange.Y) continue;
        const float Moisture = Unit(H ? At(H->Moisture, I, At(E.Moisture, I, 0.f)) : At(E.Moisture, I, 0.f));
        const float Ground = Unit(H ? At(H->Groundwater, I, At(E.GroundwaterPotential, I, 0.f)) : At(E.GroundwaterPotential, I, 0.f));
        const float Near = Distance >= 0.f ? Gaussian(Outside(Distance, Water), WaterFalloff) : 0.f;
        const float WaterScore = FMath::Lerp(1.f, Near, WaterAffinity) * (bCore ? (.12f + .88f * Near) : 1.f);
        const float Source = A ? InfluenceScore(*A, C.Layer, I) : FMath::Max(.45f, .60f * Moisture + .40f * Ground);
        // Retain a local microhabitat component even for species that use broad source gradients.
        const float Soil = Gaussian(Moisture - MoistOpt, MoistTol) * Gaussian(Salt - SaltOpt, SaltTol)
            * FMath::Lerp(.40f, 1.f, Gaussian(Ground - GroundOpt, GroundTol));
        const float Terrain = Gaussian(Outside(Flooding, Flood), FMath::Max(.05f, .5f * (Flood.Y - Flood.X)))
            * Gaussian(Slope - Slopes.X, FMath::Max(1.f, .85f * (Slopes.Y - Slopes.X)))
            * Gaussian(Outside(At(E.SolarExposure, I, .5f), Sun), .35f)
            * (1.f - DrainagePenalty * Unit(At(E.PoorDrainage, I, 0.f)));
        const float HabitatFit = H && H->Cells.IsValidIndex(I)
            ? FMath::Lerp(.35f, 1.f, OasisHabitat::Modifier(H->Cells[I], P.HabitatPreferences)) : 1.f;
        F.Suitability[I] = Unit(Soil * Terrain * HabitatFit * WaterScore * FMath::Lerp(bCore ? .32f : .54f, 1.f, Source));
    }
    F.SuitabilitySeconds = FPlatformTime::Seconds() - Start;
}

void Build(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisHabitatData& H, const FOasisInfluenceData* A, const FOasisSpeciesProfile& P, const FOasisClusterSettings& S,
    int32 Seed, const TArray<const FOasisSpeciesField*>& Guides, FOasisSpeciesField& F)
{
    const int32 Count = CellCount(T);
    if (!S.bEnabled)
    {
        if (A && (F.Suitability.Num() != Count || !F.bUseExtendedSuitability)) BuildSuitability(T, E, &H, A, P, F);
        if (!A && (F.Suitability.Num() != Count || F.bUseExtendedSuitability))
        {
            F.bUseExtendedSuitability = false;
            F.SuitabilitySeconds = 0.;
            OasisDistribution::BuildSuitability(T, E, P, F, H.Cells.Num() == Count ? &H : nullptr);
        }
        ResetClusters(F);
        OasisDistribution::BuildDensity(T, E, P, Seed, F);
        return;
    }
    if (F.Suitability.Num() != Count) BuildSuitability(T, E, &H, A, P, F);
    ResetClusters(F);
    if (!Count) return;
    F.ClusterLayer = P.ClusterProfile.Layer;
    F.bUseClusters = F.bUseExtendedSuitability = true;
    F.CommunitySeedOffset = S.SeedOffset;
    const int32 CommunitySeed = static_cast<int32>(uint32(Seed) + uint32(S.SeedOffset));
    const double CenterStart = FPlatformTime::Seconds();
    F.ClusterMask.Init(0.f, Count);
    F.ClusterOwner.Init(INDEX_NONE, Count);
    F.Dispersal.Init(0.f, Count);
    F.Coverage.Init(0.f, Count);
    F.Density.Init(0.f, Count);
    const float Minimum = SuitabilityLimit(P);
    const float Blend = Bound(S.CompositionStrength, 0.f, 1.f, 1.f);
    const float Multipliers[] = {Bound(S.WetlandDensityMultiplier, 0.f, 4.f, 1.f), Bound(S.MoistDensityMultiplier, 0.f, 4.f, 1.f),
        Bound(S.CoreDensityMultiplier, 0.f, 4.f, 1.f), Bound(S.SalineDensityMultiplier, 0.f, 4.f, 1.f),
        Bound(S.AridDensityMultiplier, 0.f, 4.f, 1.f)};
    const bool bUniform = Multipliers[0] == Multipliers[1] && Multipliers[0] == Multipliers[2]
        && Multipliers[0] == Multipliers[3] && Multipliers[0] == Multipliers[4];
    const auto LocalDensity = [&](int32 I) { return bUniform ? Multipliers[0] : HabitatDensity(H, I, Multipliers); };
    for (int32 I = 0; I < Count; ++I)
    {
        if (!T.ValidMask[I] || F.Suitability[I] <= 0.f || F.Suitability[I] < Minimum || IsWaterCell(T, E, I)) continue;
        const float Source = A ? InfluenceScore(*A, F.ClusterLayer, I) : F.Suitability[I];
        const float Ambient = F.ClusterLayer == EOasisClusterLayer::Canopy ? .20f : .43f;
        const float Layering = Blend > 0.f ? FMath::Lerp(1.f, Composition(Guides, F.ClusterLayer, I), Blend) : 1.f;
        F.Dispersal[I] = Unit(FMath::Lerp(Ambient, 1.f, Source) * Layering * FMath::Sqrt(LocalDensity(I)));
    }
    BuildCenters(T, E, P, S, CommunitySeed, F);
    F.CenterSeconds = FPlatformTime::Seconds() - CenterStart;

    const double BoundaryStart = FPlatformTime::Seconds();
    BuildBoundaries(T, P, S, CommunitySeed, F);
    const bool bGrass = F.ClusterLayer == EOasisClusterLayer::GroundCover;
    const float Base = Bound(P.BaseDensity, 0.f, 1.f, .8f) * Bound(S.DensityMultiplier, 0.f, 4.f, 1.f)
        * Bound(P.ClusterProfile.DensityMultiplier, 0.f, 4.f, 1.f) * (bGrass ? Bound(S.GrassDensityMultiplier, 0.f, 4.f, 1.f) : 1.f);
    const float Background = Bound(P.ClusterProfile.BackgroundCoverage, 0.f, 1.f, .30f);
    const float Alpha = Bound(P.DensityAlpha, .1f, 8.f, 1.25f);
    const float Beta = Bound(P.DensityBeta, .1f, 8.f, 1.f) * Bound(S.LocalAggregation, .25f, 4.f, 1.f);
    const float NoiseWeight = Bound(P.NoiseWeight, 0.f, 1.f, .6f);
    const float NoiseThreshold = Bound(P.NoiseThreshold, 0.f, .95f, .2f);
    const float NoiseScale = Bound(P.ClusterProfile.NoiseScaleMultiplier, .25f, 4.f, 1.f);
    const float Wavelength = FMath::Max(2.f * T.CellSize, NoiseScale * Bound(P.NoiseScale, 1.f, 200000.f, 2600.f));
    const int32 Octaves = FMath::Clamp(P.NoiseOctaves, 1, 6);
    const uint32 NoiseSeed = SpeciesSeed(CommunitySeed, P.SpeciesName, 0xa24b01d7u);
    for (int32 I = 0; I < Count; ++I)
    {
        const float Spread = F.Dispersal[I];
        if (Spread <= 0.f) continue;
        float Texture = 1.f;
        if (NoiseWeight > 0.f)
        {
            float Sum = 0.f, Total = 0.f, Scale = T.CellSize / Wavelength, Amp = 1.f;
            for (int32 O = 0; O < Octaves && Scale <= .5f; ++O, Scale *= 2.f, Amp *= .5f)
            {
                Sum += Amp * Noise((I % T.Width) * Scale, (I / T.Width) * Scale, Mix(NoiseSeed + uint32(O)));
                Total += Amp;
            }
            const float N = Total > 0.f ? Unit((Sum / Total - NoiseThreshold) / (1.f - NoiseThreshold)) : 0.f;
            Texture = FMath::Lerp(1.f, FMath::Lerp(.18f, 1.f, N), NoiseWeight);
        }
        const float Cluster = FMath::Lerp(Background * Spread, 1.f, FMath::Sqrt(F.ClusterMask[I]));
        const float Habitat = FMath::Pow(F.Suitability[I], bGrass ? .8f * Alpha : Alpha);
        F.Coverage[I] = Unit(Habitat * FMath::Pow(Cluster, Beta) * Texture);
        F.Density[I] = Unit(Base * LocalDensity(I) * F.Coverage[I]);
    }
    F.BoundarySeconds = FPlatformTime::Seconds() - BoundaryStart;
}

FVector2D BoundaryPoint(const FOasisSpeciesField& F, int32 C, float Angle)
{
    if (!F.Centers.IsValidIndex(C)) return FVector2D::ZeroVector;
    const FOasisClusterCenter& Center = F.Centers[C];
    if (!FMath::IsFinite(Angle)) return Center.Position;
    float Sin, Cos;
    FMath::SinCos(&Sin, &Cos, FMath::Fmod(Angle, TwoPi));
    if (!F.ClusterBoundaries.IsValidIndex(C)) return Center.Position + Center.Radius * FVector2D(Cos, Sin);
    const FOasisClusterBoundary& B = F.ClusterBoundaries[C];
    const float U = Cos, V = Sin * B.Aspect;
    return Center.Position + (Center.Radius * RadialScale(B, Angle)) * FVector2D(U * B.Cos - V * B.Sin, U * B.Sin + V * B.Cos);
}

float StemClearance(const FOasisTerrainData& T, const FOasisSpeciesProfile& P)
{
    const EOasisClusterLayer Layer = P.ClusterProfile.Layer;
    if (Layer != EOasisClusterLayer::Canopy && Layer != EOasisClusterLayer::Shrub) return 0.f;
    const float CellFraction = Bound(P.ClusterProfile.StemClearanceCells, 0.f, 2.f, .60f);
    return FMath::Min(CellFraction * T.CellSize, .55f * P.GetValidatedSpacingRange().X);
}
}
