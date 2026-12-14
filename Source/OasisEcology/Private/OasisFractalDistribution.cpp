#include "OasisFractalDistribution.h"
#include "OasisEcologyCache.h"
#include "HAL/PlatformTime.h"

namespace OasisV23
{
namespace FractalPrivate
{
    using OasisDistribution::Private::Bound;
    float FractalUnit(float V) { return Bound(V, 0.f, 1.f, 0.f); }

    uint32 Mix(uint32 H)
    {
        H = (H ^ (H >> 16)) * 0x7feb352du;
        H = (H ^ (H >> 15)) * 0x846ca68bu;
        return H ^ (H >> 16);
    }

    float Contribution(int32 X, int32 Y, float U, float V, uint32 Seed)
    {
        const float T = .5f - U * U - V * V;
        if (T <= 0.f) return 0.f;
        const FVector2D Grad[] = { {1,1}, {-1,1}, {1,-1}, {-1,-1}, {1,0}, {-1,0}, {0,1}, {0,-1} };
        const auto& G = Grad[Mix(Seed ^ (uint32(X) * 0x9e3779b9u) ^ (uint32(Y) * 0x85ebca6bu)) & 7u];
        return T * T * T * T * (G.X * U + G.Y * V);
    }

    struct FFractalPlan
    {
        struct FScale { float LogArea, Frequency; };
        TArray<FScale, TInlineAllocator<16>> Scales;
        float Base, Lacunarity, Amplitude, RoughnessScale, Sigma, Nyquist;
        int32 Octaves;

        FFractalPlan(const FOasisV23Settings& S, float CellSize)
            : Base(Bound(S.FractalBaseFrequency, .1f, 8.f, 1.f)),
              Lacunarity(Bound(S.FractalFrequencyMultiplier, 1.1f, 4.f, 2.f)),
              Amplitude(Bound(S.FractalAmplitude, .01f, 1.f, .6f)),
              RoughnessScale(Bound(S.FractalRoughnessScale, 0.f, 2.f, 1.f)),
              Sigma(Bound(S.ScaleBlendSigma, .1f, 4.f, .65f)),
              Nyquist(CellSize > 0.f ? .5f / CellSize : MAX_flt), Octaves(FMath::Clamp(S.FractalOctaves, 1, 8))
        {
            TArray<float, TInlineAllocator<16>> Anchors;
            for (float Area : S.PatchScales)
            {
                if (FMath::IsFinite(Area) && Area >= 1.f) Anchors.AddUnique(FMath::Min(Area, 1000000.f));
                if (Anchors.Num() >= 16) break;
            }
            if (!Anchors.Num()) Anchors.Add(144.f);
            Anchors.Sort();
            for (float Area : Anchors) Scales.Add(FScale{FMath::Loge(Area), Base / (100.f * FMath::Sqrt(Area))});
        }

        float Eval(const FVector2D& Position, float Area, float Roughness, uint32 Seed) const
        {
            const float LogArea = FMath::Loge(Bound(Area, 1.f, 1000000.f, 144.f));
            float MinDelta2 = MAX_flt;
            for (const auto& S : Scales) MinDelta2 = FMath::Min(MinDelta2, FMath::Square(LogArea - S.LogArea));
            const float Persist = FMath::Clamp(Amplitude * (.12f + .88f * FractalUnit(Roughness * RoughnessScale)), .01f, .85f);
            float Sum = 0.f, Weight = 0.f;
            for (const auto& S : Scales)
            {
                const float W = FMath::Exp((MinDelta2 - FMath::Square(LogArea - S.LogArea)) / (2.f * Sigma * Sigma));
                if (W < 1.e-6f) continue;
                float Frequency = FMath::Min(Nyquist, S.Frequency), A = 1.f, F = 0.f, Norm = 0.f;
                for (int32 K = 0; K < Octaves; ++K)
                {
                    if (K > 0 && Frequency > Nyquist) break;
                    F += A * Simplex2D(Position * Frequency, Mix(Seed + uint32(K) * 0x9e3779b9u));
                    Norm += A;
                    Frequency *= Lacunarity;
                    A *= Persist;
                }
                Sum += W * (F / Norm);
                Weight += W;
            }
            return FractalUnit(.5f + .5f * Sum / Weight);
        }
    };

    float Curve(const FRuntimeFloatCurve& C, float X, float Fallback)
    {
        const FRichCurve* R = C.GetRichCurveConst();
        return FractalUnit(R && R->GetNumKeys() ? R->Eval(X) : Fallback);
    }

    float Gaussian(float X, float Center, float Width)
    {
        const float D = (X - Center) / Bound(Width, .01f, 10.f, .3f);
        return FMath::Exp(-.5f * D * D);
    }

    float Read(const TArray<float>& A, int32 I, float Fallback)
    {
        return A.IsValidIndex(I) && FMath::IsFinite(A[I]) ? A[I] : Fallback;
    }
}

float AggregateCoverageFactors(const float (&Factors)[8], EOasisV23Aggregation Mode)
{
    using FractalPrivate::FractalUnit;
    float Sum = 0.f, Product = 1.f, Minimum = 1.f;
    for (float V : Factors)
    {
        V = FractalUnit(V);
        Sum += V;
        Product *= V;
        Minimum = FMath::Min(Minimum, V);
    }
    if (Mode == EOasisV23Aggregation::Mean) return Sum / 8.f;
    if (Mode == EOasisV23Aggregation::GeometricMean) return FMath::Pow(Product, .125f);
    return Minimum;
}

float Simplex2D(const FVector2D& Position, uint32 Seed)
{
    using FractalPrivate::Contribution;
    if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y)
        || FMath::Abs(Position.X) > 1.e8f || FMath::Abs(Position.Y) > 1.e8f) return 0.f;
    constexpr float Skew = .366025403784f, Unskew = .211324865405f;
    const float S = (Position.X + Position.Y) * Skew;
    const int32 I = FMath::FloorToInt(Position.X + S), J = FMath::FloorToInt(Position.Y + S);
    const float G = float(I + J) * Unskew;
    const float X = Position.X - (I - G), Y = Position.Y - (J - G);
    const int32 A = X > Y ? 1 : 0, B = 1 - A;
    return FMath::Clamp(70.f * (Contribution(I, J, X, Y, Seed)
        + Contribution(I + A, J + B, X - A + Unskew, Y - B + Unskew, Seed)
        + Contribution(I + 1, J + 1, X - 1.f + 2.f * Unskew, Y - 1.f + 2.f * Unskew, Seed)), -1.f, 1.f);
}

float FractalFBM(const FVector2D& LocalPositionCm, float PatchAreaM2, float Roughness,
    const FOasisV23Settings& Settings, uint32 Seed, float CellSizeCm)
{
    return FractalPrivate::FFractalPlan(Settings, CellSizeCm).Eval(LocalPositionCm, PatchAreaM2, Roughness, Seed);
}

void BuildFields(const FOasisEcologyCache& Cache, const TArray<FOasisSpeciesProfile>& Profiles,
    const FOasisV23Settings& Settings, int32 Seed, FOasisV23Result& Out)
{
    using namespace FractalPrivate;
    const auto& T = Cache.Terrain;
    const auto& E = Cache.Environment;
    const auto& H = Cache.Habitat;
    const auto& W = Cache.Influence;
    const int32 Count = OasisDistribution::Private::CellCount(T);
    Out = FOasisV23Result();
    Out.Species.SetNum(Profiles.Num());
    if (!Count || Cache.Species.Num() != Profiles.Num()) return;
    const FFractalPlan Plan(Settings, T.CellSize);
    const FVector2D Origin(T.WorldOrigin.X, T.WorldOrigin.Y);
    float MaximumFlow = 1.f;
    for (float Flow : T.FlowAccumulationMap) if (FMath::IsFinite(Flow)) MaximumFlow = FMath::Max(MaximumFlow, Flow);
    const float FlowDenominator = FMath::Loge(1.f + MaximumFlow);
    for (int32 S = 0; S < Profiles.Num(); ++S)
    {
        const auto& P = Profiles[S];
        const auto& V = P.V23;
        const auto& Suit = Cache.Species[S].Suitability;
        auto& F = Out.Species[S];
        const uint32 Key = OasisDistribution::Private::SpeciesSeed(int32(uint32(Seed) + uint32(Settings.FractalSeed) + uint32(V.SeedOffset)), P.SpeciesName, 0x5a42af1bu);
        const float Minimum = OasisDistribution::Private::SuitabilityLimit(P);
        const float LowArea = Bound(FMath::Min(V.PatchAreaMin, V.PatchAreaMax), 1.f, 1000000.f, 45.f);
        const float HighArea = Bound(FMath::Max(V.PatchAreaMin, V.PatchAreaMax), LowArea, 1000000.f, FMath::Max(450.f, LowArea));
        const float NoiseScale = Bound(V.RoughnessNoiseScale, 1.f, 1000000.f, 1600.f);
        const float LowRough = FractalUnit(FMath::Min(V.RoughnessMin, V.RoughnessMax));
        const float HighRough = FractalUnit(FMath::Max(V.RoughnessMin, V.RoughnessMax));
        const auto Moisture = [&](int32 I) { return FractalUnit(Read(H.Moisture, I, Read(E.Moisture, I, 0.f))); };
        const auto Salt = [&](int32 I) { return FractalUnit(Read(H.Salinity, I, Read(E.Salinity, I, 0.f))); };
        const auto Ground = [&](int32 I) { return FractalUnit(Read(H.Groundwater, I, Read(E.GroundwaterPotential, I, 0.f))); };
        double Start = FPlatformTime::Seconds();
        F.Eligible.Init(0.f, Count);
        F.Coverage.Init(0.f, Count);
        for (auto& Factor : F.Factors) Factor.Init(0.f, Count);
        for (int32 I = 0; I < Count; ++I)
        {
            if (!T.ValidMask[I] || (T.WaterMask.IsValidIndex(I) && T.WaterMask[I])) continue;
            const float M = Moisture(I), A = Salt(I), G = Ground(I), Slope = Read(T.SlopeMap, I, 0.f);
            const float Influence = FractalUnit(Read(W.OasisInfluence, I, 0.f));
            const float Potential = FractalUnit(Read(W.VegetationPotential, I, Influence));
            const float Flow = FractalUnit(FMath::Loge(1.f + FMath::Max(0.f, Read(T.FlowAccumulationMap, I, 0.f))) / FlowDenominator);
            const float Habitat = H.Cells.IsValidIndex(I) ? FractalUnit(OasisHabitat::Modifier(H.Cells[I], P.HabitatPreferences)) : 1.f;
            const float Distance = FMath::Max(0.f, Read(W.EffectiveWaterDistance, I, Read(E.WaterDistance, I, -1.f)));
            const float LegacyDistance = Read(E.WaterDistance, I, -1.f);
            const float WaterDistance = P.ClusterProfile.Layer == EOasisClusterLayer::Wetland ? FMath::Max(0.f, LegacyDistance) : Distance;
            const auto& R = P.ClusterProfile.WaterDistanceRange;
            const float Outside = FMath::Max(0.f, FMath::Max(FMath::Min(R.X,R.Y) - WaterDistance, WaterDistance - FMath::Max(R.X,R.Y)));
            const float Falloff = Bound(P.ClusterProfile.WaterDistanceFalloff, 1.f, 1000000.f, 3000.f);
            const float DScore = FMath::Exp(-Outside / Falloff);
            const float SaltFit = Gaussian(A, P.SalinityOptimum, P.SalinityTolerance);
            const float Factors[8] = {
                Curve(V.MoistureResponse, M, .28f + .72f * Gaussian(M, P.MoistureOptimum, P.MoistureTolerance)),
                Curve(V.SalinityResponse, A, (P.ClusterProfile.Layer == EOasisClusterLayer::Halophyte ? .05f : .20f) + (P.ClusterProfile.Layer == EOasisClusterLayer::Halophyte ? .95f : .80f) * SaltFit),
                Curve(V.GroundwaterResponse, G, .35f + .65f * Gaussian(G, P.GroundwaterPreference, P.GroundwaterTolerance)),
                Curve(V.InfluenceResponse, Influence, FMath::Lerp(1.f, .32f + .68f * (.6f * Influence + .4f * Potential), FractalUnit(P.WaterAffinity))),
                Curve(V.SlopeResponse, Slope, 1.f - .48f * FractalUnit(Slope / FMath::Max(1.f, P.MaxSlopeDegrees))),
                Curve(V.FlowResponse, Flow, .78f + .22f * Flow),
                Curve(V.HabitatResponse, Habitat, .21f + .79f * Habitat),
                Curve(V.WaterDistanceResponse, WaterDistance, FMath::Lerp(1.f, .12f + .88f * DScore, FractalUnit(P.WaterAffinity)))
            };
            for (int32 J = 0; J < 8; ++J) F.Factors[J][I] = Factors[J];
            if (!Suit.IsValidIndex(I) || !(Suit[I] > 0.f && Suit[I] >= Minimum)) continue;
            F.Eligible[I] = 1.f;
            F.Coverage[I] = FractalUnit(V.CoverageMax) * AggregateCoverageFactors(Factors, Settings.CoverageAggregationMode);
        }
        F.KernelCoverage = F.Coverage;
        Out.CoverageSeconds += FPlatformTime::Seconds() - Start;
        Start = FPlatformTime::Seconds();
        F.PatchArea.Init(0.f, Count);
        F.Roughness.Init(0.f, Count);
        for (int32 I = 0; I < Count; ++I)
        {
            if (F.Eligible[I] <= 0.f) continue;
            const float M = Moisture(I), A = Salt(I), G = Ground(I);
            const float Patch = (.50f * Curve(V.PatchMoistureResponse, M, FractalUnit(M * 1.35f))
                + .22f * Curve(V.PatchSalinityResponse, A, Gaussian(A, P.SalinityOptimum, P.SalinityTolerance))
                + .28f * Curve(V.PatchGroundwaterResponse, G, FractalUnit(G * 1.2f)));
            F.PatchArea[I] = FMath::Exp(FMath::Lerp(FMath::Loge(LowArea), FMath::Loge(HighArea), Patch));
            const float Noise = .5f + .5f * Simplex2D((T.Position(I) - Origin) / NoiseScale, Key ^ 0x8e172416u);
            F.Roughness[I] = FMath::Lerp(LowRough, HighRough, FractalUnit(.72f * (1.f - Patch) + .28f * Noise));
        }
        Out.PatchSeconds += FPlatformTime::Seconds() - Start;
        Start = FPlatformTime::Seconds();
        F.Fractal.Init(0.f, Count);
        for (int32 I = 0; I < Count; ++I)
            if (F.Eligible[I] > 0.f)
                F.Fractal[I] = Settings.bEnableFractalDistribution ? Plan.Eval(T.Position(I), F.PatchArea[I], F.Roughness[I], Key) : .5f;
        Out.FractalSeconds += FPlatformTime::Seconds() - Start;
    }
}
}
