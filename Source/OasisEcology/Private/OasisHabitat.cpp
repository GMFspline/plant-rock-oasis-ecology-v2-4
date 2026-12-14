#include "OasisHabitat.h"
#include "OasisDistribution.h"
#include "OasisEnvironmentField.h"
#include "OasisTerrainData.h"

bool FOasisHabitatSettings::MatchesGeneration(const FOasisHabitatSettings& Other) const
{
    if (EnableHabitatClassification != Other.EnableHabitatClassification) return false;
    if (!EnableHabitatClassification) return true;
    const auto Same = [](float A, float B) { return A == B || (FMath::IsNaN(A) && FMath::IsNaN(B)); };
    return EnableMoistureField == Other.EnableMoistureField && EnableSalinityField == Other.EnableSalinityField
        && EnableGroundwaterField == Other.EnableGroundwaterField && Same(MoistureInfluence, Other.MoistureInfluence)
        && Same(SalinityInfluence, Other.SalinityInfluence) && Same(GroundwaterInfluence, Other.GroundwaterInfluence)
        && Same(EnvironmentSmoothingRadius, Other.EnvironmentSmoothingRadius) && Same(WetlandThreshold, Other.WetlandThreshold)
        && Same(MoistTransitionThreshold, Other.MoistTransitionThreshold) && Same(OasisCoreThreshold, Other.OasisCoreThreshold)
        && Same(SalineThreshold, Other.SalineThreshold) && Same(AridThreshold, Other.AridThreshold)
        && Same(HabitatTransitionWidth, Other.HabitatTransitionWidth);
}

namespace
{
    float HabitatUnit(float Value, float Fallback = 0.f)
    {
        return OasisDistribution::Private::Bound(Value, 0.f, 1.f, Fallback);
    }

    float At(const TArray<float>& Map, int32 I, float Fallback = 0.f)
    {
        return Map.IsValidIndex(I) && FMath::IsFinite(Map[I]) ? Map[I] : Fallback;
    }

    bool Water(const FOasisTerrainData& T, int32 I)
    {
        return T.WaterMask.IsValidIndex(I) && T.WaterMask[I] != 0;
    }

    float Step(float Value, float Center, float Width)
    {
        const float X = HabitatUnit((Value - Center) / Width + .5f);
        return X * X * (3.f - 2.f * X);
    }

    struct FDrivers
    {
        float Recharge, Flow, TWI, Lowland, Retention, Evaporation;
    };

    FDrivers Drivers(const FOasisTerrainData& T, const FOasisEnvironmentField& E, int32 I)
    {
        const float Flow = HabitatUnit(FMath::Loge(FMath::Max(1.f, At(T.FlowAccumulationMap, I))) / 6.f);
        const float TWI = HabitatUnit(At(T.TWIMap, I));
        const float Slope = HabitatUnit(At(T.SlopeMap, I) / 28.f);
        const float Sink = T.ClosedSinkMask.IsValidIndex(I) && T.ClosedSinkMask[I] ? 1.f : 0.f;
        const float Low = HabitatUnit(.45f * HabitatUnit(At(T.CurvatureMap, I)) + .35f * TWI + .2f * Sink);
        const float Retain = HabitatUnit(.64f * At(E.PoorDrainage, I) + .36f * Low);
        const float Evap = HabitatUnit(.48f + .4f * At(E.SolarExposure, I, .5f) + .12f * Slope);
        const float ShoreDistance = At(E.WaterDistance, I, -1.f);
        // Legacy proxies include distance and relative elevation for each lake/river/canal/spring.
        const float Near = ShoreDistance >= 0.f ? FMath::Exp(-ShoreDistance / 950.f) : 0.f;
        const float Recharge = HabitatUnit(.58f * At(E.GroundwaterPotential, I) + .28f * At(E.Moisture, I) + .14f * Near);
        return {Recharge, Flow, TWI, Low, Retain, Evap};
    }

    void FollowDrainage(const FOasisTerrainData& T, TArray<float>& Ground)
    {
        if (T.FlowDirection.Num() != Ground.Num()) return;
        TArray<float> Next;
        const float Reach = FMath::Exp(-T.CellSize / 2100.f);
        for (int32 Pass = 0; Pass < 4; ++Pass)
        {
            Next = Ground;
            for (int32 I = 0; I < Ground.Num(); ++I)
            {
                const int32 J = T.FlowDirection[I];
                if (!T.ValidMask[I] || !Ground.IsValidIndex(J) || !T.ValidMask[J] || Water(T, I) || Water(T, J)) continue;
                const float Drop = FMath::Max(0.f, At(T.HeightMap, I) - At(T.HeightMap, J));
                const float Flat = FMath::Exp(-Drop / FMath::Max(35.f, T.CellSize * .14f));
                const float Flow = HabitatUnit(FMath::Loge(FMath::Max(1.f, At(T.FlowAccumulationMap, J))) / 6.f);
                const float Conductance = Reach * Flat * (.72f + .28f * Flow);
                Next[J] = FMath::Max(Next[J], Conductance * Ground[I]);
                Next[I] = FMath::Max(Next[I], .82f * Conductance * Ground[J]);
            }
            Swap(Ground, Next);
        }
    }

    void SmoothLand(const FOasisTerrainData& T, float Radius, TArray<float>& Map)
    {
        const float GridRadius = FMath::Min(8.f, Radius / T.CellSize);
        const int32 Extent = FMath::FloorToInt(GridRadius);
        if (Extent < 1) return;
        float Kernel[9] = {};
        for (int32 D = 1; D <= Extent; ++D)
            Kernel[D] = .80f * FMath::Exp(-2.f * FMath::Square(D / GridRadius));
        TArray<float> Next;
        Next.SetNumUninitialized(Map.Num());
        for (int32 Axis = 0; Axis < 2; ++Axis)
        {
            const int32 Limit = Axis == 0 ? T.Width : T.Height;
            const int32 Stride = Axis == 0 ? 1 : T.Width;
            for (int32 I = 0; I < Map.Num(); ++I)
            {
                Next[I] = Map[I];
                if (!T.ValidMask[I] || Water(T, I)) continue;
                const int32 Coord = Axis == 0 ? I % T.Width : I / T.Width;
                float Sum = Map[I], Weight = 1.f;
                const float Height = At(T.HeightMap, I);
                for (int32 Sign = -1; Sign <= 1; Sign += 2)
                    for (int32 D = 1; D <= Extent; ++D)
                    {
                        const int32 C = Coord + Sign * D;
                        if (C < 0 || C >= Limit) break;
                        const int32 J = I + Sign * D * Stride;
                        if (!T.ValidMask[J] || Water(T, J)) break;
                        const float Edge = FMath::Abs(Map[J] - Map[I]) * 3.f
                            + FMath::Abs(At(T.HeightMap, J) - Height) / FMath::Max(55.f, T.CellSize * .20f);
                        const float W = Kernel[D] / (1.f + FMath::Square(Edge));
                        Sum += W * Map[J];
                        Weight += W;
                    }
                Next[I] = HabitatUnit(Sum / Weight);
            }
            Swap(Map, Next);
        }
    }
}

void OasisHabitat::Build(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisHabitatSettings& S, FOasisHabitatData& Out)
{
    Out = FOasisHabitatData();
    const int32 N = OasisDistribution::Private::CellCount(T);
    if (!N) return;
    Out.Cells.SetNum(N);
    Out.Moisture.Init(0.f, N);
    Out.Salinity.Init(0.f, N);
    Out.Groundwater.Init(0.f, N);
    const float SmoothRadius = OasisDistribution::Private::Bound(S.EnvironmentSmoothingRadius, 0.f, 2400.f, 450.f);
    const float GroundMix = S.EnableGroundwaterField ? HabitatUnit(S.GroundwaterInfluence, 1.f) : 0.f;
    const float MoistMix = S.EnableMoistureField ? HabitatUnit(S.MoistureInfluence, 1.f) : 0.f;
    const float SaltMix = S.EnableSalinityField ? HabitatUnit(S.SalinityInfluence, 1.f) : 0.f;

    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        const FDrivers D = Drivers(T, E, I);
        Out.Groundwater[I] = Water(T, I) ? 1.f : HabitatUnit(.77f * D.Recharge + .15f * D.TWI + .16f * D.Flow
            + .14f * D.Lowland + .20f * D.Recharge * D.Flow);
    }
    if (GroundMix > 0.f)
    {
        FollowDrainage(T, Out.Groundwater);
        SmoothLand(T, SmoothRadius, Out.Groundwater);
    }
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        const FDrivers D = Drivers(T, E, I);
        Out.Groundwater[I] = FMath::Lerp(HabitatUnit(At(E.GroundwaterPotential, I)), Out.Groundwater[I], GroundMix);
        const float G = Out.Groundwater[I];
        const float Moist = .35f * D.Recharge + .32f * G + .22f * D.TWI + .12f * D.Flow
            + .20f * D.Retention + .12f * HabitatUnit(At(E.Flooding, I)) - .11f * D.Evaporation * (1.f - G);
        Out.Moisture[I] = Water(T, I) ? 1.f : HabitatUnit(Moist);
    }
    if (MoistMix > 0.f) SmoothLand(T, SmoothRadius, Out.Moisture);
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        const FDrivers D = Drivers(T, E, I);
        Out.Moisture[I] = FMath::Lerp(HabitatUnit(At(E.Moisture, I)), Out.Moisture[I], MoistMix);
        const float G = Out.Groundwater[I], M = Out.Moisture[I];
        const float Accumulate = D.Evaporation * G * (.20f + .80f * D.Retention) * (1.f - .40f * M);
        const float Flush = (.65f * D.Recharge + .35f * D.Flow) * (1.f - D.Retention);
        Out.Salinity[I] = HabitatUnit(.03f + .83f * At(E.Salinity, I) + .8f * Accumulate + .24f * D.Lowland - .11f * Flush);
    }
    if (SaltMix > 0.f) SmoothLand(T, SmoothRadius, Out.Salinity);

    const float Width = OasisDistribution::Private::Bound(S.HabitatTransitionWidth, .02f, .5f, .14f);
    const FOasisHabitatSettings Defaults;
    const float WetThreshold = HabitatUnit(S.WetlandThreshold, Defaults.WetlandThreshold);
    const float TransitionThreshold = HabitatUnit(S.MoistTransitionThreshold, Defaults.MoistTransitionThreshold);
    const float CoreThreshold = HabitatUnit(S.OasisCoreThreshold, Defaults.OasisCoreThreshold);
    const float SaltThreshold = HabitatUnit(S.SalineThreshold, Defaults.SalineThreshold);
    const float AridThreshold = HabitatUnit(S.AridThreshold, .32f);
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        Out.Salinity[I] = FMath::Lerp(HabitatUnit(At(E.Salinity, I)), Out.Salinity[I], SaltMix);
        if (Water(T, I)) continue;
        const float M = Out.Moisture[I], G = Out.Groundwater[I], Salt = Out.Salinity[I];
        const float Flood = HabitatUnit(At(E.Flooding, I)), TWI = HabitatUnit(At(T.TWIMap, I));
        const float Flat = 1.f - Step(At(T.SlopeMap, I), 14.f, 20.f);
        const float Drainage = HabitatUnit(At(E.PoorDrainage, I));
        const float Evap = HabitatUnit(At(E.SolarExposure, I, .5f));
        const float StableWater = .58f * M + .42f * G;
        const float WetScore = .50f * M + .19f * G + .21f * Flood + .10f * TWI;
        const float SaltGate = Step(Salt, SaltThreshold, Width);
        const float FloodGate = Step(Flood, .25f, .36f);
        const float CoreScore = .79f * StableWater + .14f * Flat + .07f * (1.f - Drainage);
        FOasisHabitatCell& Cell = Out.Cells[I];
        float* W = Cell.Weights;
        W[0] = Step(WetScore, WetThreshold, Width) * (.22f + .78f * FloodGate) * (.4f + .6f * Flat) * (1.f - .55f * SaltGate);
        W[1] = .74f * Step(StableWater, TransitionThreshold, Width) * (1.f - .62f * FloodGate)
            * (1.f - .74f * SaltGate) * (.72f + .28f * (1.f - Drainage));
        W[2] = Step(CoreScore, CoreThreshold, Width) * Step(StableWater, TransitionThreshold, Width)
            * Flat * (1.f - .78f * FloodGate) * (1.f - .93f * SaltGate);
        W[3] = SaltGate * (1.f - .58f * FloodGate) * (.65f + .35f * Drainage);
        W[4] = .04f + (1.f - Step(StableWater, AridThreshold, Width)) * (.75f + .25f * Evap) * (1.f - .74f * SaltGate);
        float Sum = 0.f;
        int32 Best = 0;
        for (int32 H = 0; H < OasisHabitatCount; ++H)
        {
            Sum += W[H];
            if (W[H] > W[Best]) Best = H;
        }
        Cell.Primary = static_cast<EOasisHabitat>(Best);
        for (int32 H = 0; H < OasisHabitatCount; ++H) W[H] /= Sum;
    }
}

float OasisHabitat::Modifier(const FOasisHabitatCell& Cell, const FOasisHabitatPreferences& P)
{
    const float Match[] = {P.Wetland, P.MoistTransition, P.OasisCore, P.SalineTransition, P.AridFringe};
    float Sum = 0.f;
    for (int32 H = 0; H < OasisHabitatCount; ++H) Sum += Cell.Weights[H] * HabitatUnit(Match[H], 1.f);
    return HabitatUnit(Sum);
}
