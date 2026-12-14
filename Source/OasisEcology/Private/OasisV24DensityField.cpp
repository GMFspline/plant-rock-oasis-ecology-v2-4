#include "OasisV24.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "OasisV24SpeciesProfile.h"
#include "HAL/PlatformTime.h"
#include <cmath>

namespace OasisV24
{
namespace DensityPrivate
{
    using OasisDistribution::Private::Bound;
    float Unit(float X) { return Bound(X, 0.f, 1.f, 0.f); }
    float Outside(float X, FVector2D Range) { return FMath::Max(0.f, FMath::Max(Range.X - X, X - Range.Y)); }
    float Fit(float X, float Optimum, float Tolerance) { return FMath::Exp(-.5f * FMath::Square((X - Optimum) / Tolerance)); }
    FVector2D Range(FVector2D R, float Max)
    {
        const float A = Bound(R.X, 0.f, Max, 0.f), B = Bound(R.Y, 0.f, Max, Max);
        return FVector2D(FMath::Min(A,B), FMath::Max(A,B));
    }

    // Interpolate only valid land samples. A required distance of -1 at the nearest
    // vertex stays unreachable: averaging it with a positive route would invent water.
    struct FStencil
    {
        int32 I[4], Nearest;
        float W[4];
        bool Set(const FOasisTerrainData& T, FVector2D P)
        {
            Nearest = T.NearestIndex(P);
            if (Nearest == INDEX_NONE || T.WaterMask[Nearest]) return false;
            const FVector2D G = (P - FVector2D(T.WorldOrigin)) / T.CellSize;
            const int32 X = FMath::Min(FMath::FloorToInt(G.X), T.Width-2), Y = FMath::Min(FMath::FloorToInt(G.Y), T.Height-2);
            const float U = Unit(G.X-X), V = Unit(G.Y-Y);
            I[0] = Y*T.Width+X; I[1] = I[0]+1; I[2] = I[0]+T.Width; I[3] = I[2]+1;
            W[0] = (1.f-U)*(1.f-V); W[1] = U*(1.f-V); W[2] = (1.f-U)*V; W[3] = U*V;
            float Total = 0.f;
            for (int32 J=0; J<4; ++J)
            {
                if (W[J] > 0.f && !T.ValidMask[I[J]]) return false; // hole is not an interpolation surface
                if (T.WaterMask[I[J]]) W[J] = 0.f;
                Total += W[J];
            }
            if (Total <= 0.f) return false;
            for (float& Weight : W) Weight /= Total;
            return true;
        }
        float Sample(const TArray<float>& A, float Fallback, bool bDistance = false) const
        {
            if (!A.Num()) return Fallback;
            if (!FMath::IsFinite(A[Nearest]) || (bDistance && A[Nearest] < 0.f)) return Fallback;
            float Sum = 0.f, Total = 0.f;
            for (int32 J=0; J<4; ++J)
            {
                if (!W[J]) continue;
                const float Value = A[I[J]];
                if (!FMath::IsFinite(Value)) return Fallback;
                if (bDistance && Value < 0.f) continue;
                Sum += W[J]*Value; Total += W[J];
            }
            return Total > 0.f ? Sum/Total : Fallback;
        }
    };

    enum EDriver { Moist, Salt, Ground, Influence, Slope, Flow, Habitat, Distance, Flood, DriverCount };
    struct FDrivers
    {
        float M, A, G, O, Potential, SlopeDeg, Flow01, Flood01, ShoreCm, RouteCm;
        float HabitatMix[OasisHabitatCount] = {};
        bool bHabitat = false;
    };
    struct FPlan
    {
        const FRichCurve* Curves[DriverCount];
        float Weights[DriverCount], WeightSum = 0.f;
        float HabitatPref[OasisHabitatCount];
        float KMax, Gamma, Affinity, RouteBlend, DistanceMax, DistanceFalloff;
        float MoistOpt, MoistTol, SaltOpt, SaltTol, GroundOpt, GroundTol, FloodMax;
        bool bNeedsWater;
        FVector2D Slopes, ShoreBand, FloodBand;

        explicit FPlan(const FOasisSpeciesProfile& P)
        {
            const auto& A = P.V24; const auto& B = P.V23;
            const FRuntimeFloatCurve* CurveList[] = {&B.MoistureResponse,&B.SalinityResponse,&B.GroundwaterResponse,&B.InfluenceResponse,
                &B.SlopeResponse,&B.FlowResponse,&B.HabitatResponse,&B.WaterDistanceResponse,&A.FloodResponse};
            const float Raw[] = {A.MoistureWeight,A.SalinityWeight,A.GroundwaterWeight,A.InfluenceWeight,A.SlopeWeight,A.FlowWeight,
                A.HabitatWeight,A.DistanceWeight,A.FloodWeight};
            for (int32 J=0; J<DriverCount; ++J)
            {
                const FRichCurve* RC = CurveList[J]->GetRichCurveConst();
                Curves[J] = RC && RC->GetNumKeys() ? RC : nullptr;
                Weights[J] = Bound(Raw[J],0.f,100.f,0.f); WeightSum += Weights[J];
            }
            const auto& H = P.HabitatPreferences;
            const float Pref[] = {H.Wetland,H.MoistTransition,H.OasisCore,H.SalineTransition,H.AridFringe};
            for (int32 J=0; J<OasisHabitatCount; ++J) HabitatPref[J] = Unit(Pref[J]);
            KMax = Unit(A.KMax); Gamma = Bound(A.Gamma,.1f,12.f,2.f);
            Affinity = Unit(P.WaterAffinity); RouteBlend = Unit(A.EffectiveDistanceBlend); bNeedsWater = P.bRequireWaterSource;
            DistanceMax = Bound(P.ClusterProfile.MaxWaterDistance,0.f,1.e6f,0.f);
            DistanceFalloff = Bound(P.ClusterProfile.WaterDistanceFalloff,1.f,1.e6f,3500.f);
            ShoreBand = Range(P.ClusterProfile.WaterDistanceRange,1.e6f); FloodBand = Range(P.FloodingRange,1.f);
            Slopes = OasisDistribution::Private::SlopeRange(P); FloodMax = OasisDistribution::Private::FloodLimit(P);
            MoistOpt = Unit(P.MoistureOptimum); SaltOpt = Unit(P.SalinityOptimum); GroundOpt = Unit(P.GroundwaterPreference);
            MoistTol = Bound(P.MoistureTolerance,.01f,1.f,.28f); SaltTol = Bound(P.SalinityTolerance,.01f,1.f,.3f);
            GroundTol = Bound(P.GroundwaterTolerance,.01f,1.f,.5f);
        }
        float Suitability(const FDrivers& D, bool bMinimum) const
        {
            if (D.SlopeDeg < Slopes.X || D.SlopeDeg > Slopes.Y || D.Flood01 > FloodMax) return 0.f;
            const bool bReachable = D.ShoreCm >= 0.f && (RouteBlend == 0.f || D.RouteCm >= 0.f);
            if (bNeedsWater && !bReachable) return 0.f;
            const float Dist = bReachable ? FMath::Lerp(D.ShoreCm, D.RouteCm >= 0.f ? D.RouteCm : D.ShoreCm, RouteBlend) : D.ShoreCm;
            if (DistanceMax > 0.f && Dist > DistanceMax) return 0.f;
            float Hab = D.bHabitat ? 0.f : 1.f;
            if (D.bHabitat) for (int32 J=0; J<OasisHabitatCount; ++J) Hab += D.HabitatMix[J]*HabitatPref[J];
            const float Falloff = bReachable ? FMath::Exp(-Outside(Dist,ShoreBand)/DistanceFalloff) : 0.f;
            const float Args[] = {D.M,D.A,D.G,D.O,D.SlopeDeg,D.Flow01,Hab,FMath::Max(0.f,Dist),D.Flood01};
            const float Default[] = {Fit(D.M,MoistOpt,MoistTol),Fit(D.A,SaltOpt,SaltTol),Fit(D.G,GroundOpt,GroundTol),
                FMath::Lerp(1.f,.08f+.92f*(.7f*D.O+.3f*D.Potential),Affinity),1.f-.60f*Unit(D.SlopeDeg/FMath::Max(1.f,Slopes.Y)),
                .55f+.45f*D.Flow01,Hab,FMath::Lerp(1.f,Falloff,Affinity),
                Fit(Outside(D.Flood01,FloodBand),0.f,FMath::Max(.08f,.6f*(FloodBand.Y-FloodBand.X)))};
            float L = 0.f, Min = 1.f;
            for (int32 J=0; J<DriverCount; ++J)
            {
                if (Weights[J] == 0.f) continue;
                // A missing distance is not a shore at 0 cm, including for custom curves.
                const float R = Unit(Curves[J] && (J != Distance || bReachable) ? Curves[J]->Eval(Args[J]) : Default[J]);
                if (R <= 0.f) return 0.f;
                if (bMinimum) Min = FMath::Min(Min,R); else L += Weights[J]*FMath::Loge(R);
            }
            return bMinimum || WeightSum == 0.f ? Min : Unit(FMath::Exp(L/WeightSum));
        }
    };
}

void Defaults(FName Name, FOasisV24SpeciesProfile& A)
{
    A = FOasisV24SpeciesProfile();
    if (Name == TEXT("DatePalm") || Name == TEXT("Tamarisk"))
    {
        const bool Palm = Name == TEXT("DatePalm");
        A.KMax = Palm ? .92f : .90f; A.Gamma = Palm ? 2.1f : 2.15f;
        A.GroundwaterWeight = Palm ? 2.5f : 1.4f; A.HabitatWeight = Palm ? 1.6f : 1.4f;
        A.DistanceWeight = Palm ? 2.4f : 2.f; A.EffectiveDistanceBlend = Palm ? .95f : .85f;
        A.SeedPerHa = A.GroundDensityM2 = 0.f; A.SpacingCm = Palm ? 270.f : 185.f;
        // Potential / ha of fully suitable habitat, before suitability, recruitment and spacing losses.
        A.ParentsPerHa = Palm ? 64.f : 22.f; A.IndividualsPerHa = Palm ? 620.f : 540.f; A.OffspringMean = Palm ? 24.f : 34.f;
        A.AlongCm = Palm ? 610.f : 560.f; A.AcrossCm = Palm ? 385.f : 230.f;
        A.OutlierFraction = Palm ? .10f : .14f; A.CrownAspect = Palm ? .84f : .76f;
        A.CrownOpacity = Palm ? .60f : .44f;
    }
    else if (Name == TEXT("Reeds"))
    {
        A.KMax = .98f; A.Gamma = 1.6f; A.MoistureWeight = 2.5f; A.GroundwaterWeight = 1.3f;
        A.DistanceWeight = 4.f; A.HabitatWeight = 2.f; A.FloodWeight = .8f; A.EffectiveDistanceBlend = .10f;
        A.SeedPerHa = 90.f; A.ShortCm = 200.f; A.LongCm = 650.f; A.Facilitation = 1.15f; A.BaseGrowth = .72f; A.Mortality = .09f;
        A.Competition = FVector(0.f,.25f,.40f); A.DispersalCm = 340.f; A.DispersalRate = .34f; A.WindBias = .18f; A.FlowBias = .87f;
        A.ShadeTolerance = .26f; A.GroundDensityM2 = 4.5f; A.SpacingCm = 33.f;
    }
    else if (Name == TEXT("Halophytes"))
    {
        A.KMax = .91f; A.Gamma = 2.35f; A.MoistureWeight = .85f; A.SalinityWeight = 4.f;
        A.HabitatWeight = 3.f; A.DistanceWeight = .8f; A.EffectiveDistanceBlend = .78f;
        A.SeedPerHa = 38.f; A.ShortCm = 240.f; A.LongCm = 850.f; A.Facilitation = .83f; A.BaseGrowth = .59f; A.Mortality = .10f;
        A.Competition = FVector(.60f,0.f,.37f); A.DispersalCm = 430.f; A.DispersalRate = .23f; A.WindBias = .70f; A.FlowBias = .16f;
        A.ShadeTolerance = .20f; A.GroundDensityM2 = .8f; A.SpacingCm = 64.f;
    }
    else if (Name == TEXT("GroundCover"))
    {
        A.KMax = .94f; A.Gamma = 2.30f; A.HabitatWeight = 3.3f; A.MoistureWeight = 1.45f; A.SalinityWeight = 1.60f;
    }
}

bool BuildFields(const FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV24Settings& Settings, FOasisV24Result& V)
{
    using namespace DensityPrivate;
    const double Start = FPlatformTime::Seconds();
    V = FOasisV24Result();
    const auto& T = C.Terrain; const auto& E = C.Environment; const auto& H = C.Habitat; const auto& A = C.Influence;
    const int32 N = OasisDistribution::Private::CellCount(T);
    if (!N || !Profiles.Num() || T.WaterMask.Num()!=N || T.SlopeMap.Num()!=N || E.Flooding.Num()!=N || E.WaterDistance.Num()!=N) return false;
    const auto& M = H.Moisture.Num() ? H.Moisture : E.Moisture;
    const auto& SaltMap = H.Salinity.Num() ? H.Salinity : E.Salinity;
    const auto& GroundMap = H.Groundwater.Num() ? H.Groundwater : E.GroundwaterPotential;
    if (M.Num()!=N || SaltMap.Num()!=N || GroundMap.Num()!=N) return false;
    for (const TArray<float>* Optional : {&T.FlowAccumulationMap,&A.EffectiveWaterDistance,&A.OasisInfluence,&A.VegetationPotential})
        if (Optional->Num() && Optional->Num()!=N) return false;
    if (H.Cells.Num() && H.Cells.Num()!=N) return false;
    if (T.NativeHeight.Num() && (T.NativeSize.X<2 || T.NativeSize.Y<2 || int64(T.NativeSize.X)*T.NativeSize.Y != T.NativeHeight.Num()
        || T.NativeQuads.Num()!=T.NativeHeight.Num())) return false;

    const double LX = double(T.Width-1)*T.CellSize, LY = double(T.Height-1)*T.CellSize;
    // In addition to the user's pixel cap, reserve room for later per-species CA maps.
    constexpr int64 WorkingBytes = 256ll*1024*1024;
    const int32 Budget = int32(FMath::Min<int64>(FMath::Clamp(Settings.MaxCells,1,1000000), WorkingBytes/(32ll+40ll*Profiles.Num())));
    if (Budget < 1) return false;
    const float Requested = Bound(Settings.SimSpacing,25.f,1.e6f,100.f);
    V.Step = float(FMath::Max(double(Requested), FMath::Max(FMath::Max(LX,LY)/Budget, std::sqrt(LX*LY/Budget))));
    // Keep only whole cells at upper bounds. An axis narrower than one cell has one
    // centre exactly midway along that axis; actual surface checks still clip candidates.
    for (;;)
    {
        V.W = FMath::Max(1,FMath::FloorToInt(float(LX/V.Step))); V.H = FMath::Max(1,FMath::FloorToInt(float(LY/V.Step)));
        const int64 Count = int64(V.W)*V.H;
        if (Count <= Budget) break;
        V.Step *= FMath::Max(1.001f,FMath::Sqrt(float(Count)/Budget));
    }
    V.Origin = FVector2D(T.WorldOrigin) + FVector2D(FMath::Min(0.f,float(LX)-V.Step),FMath::Min(0.f,float(LY)-V.Step))*.5f;
    const int32 Cells = V.W*V.H;
    V.Land.Init(0,Cells); V.TerrainIndex.Init(INDEX_NONE,Cells); V.Shade.Init(0.f,Cells); V.Fields.SetNum(Profiles.Num());
    TArray<FPlan> Plans; Plans.Reserve(Profiles.Num());
    for (int32 S=0; S<Profiles.Num(); ++S)
    {
        V.Fields[S].S.Init(0.f,Cells); V.Fields[S].K.Init(0.f,Cells); Plans.Emplace(Profiles[S]);
    }
    float FlowMax = 1.f;
    for (float Q : T.FlowAccumulationMap) if (FMath::IsFinite(Q)) FlowMax = FMath::Max(FlowMax,Q);
    const float FlowNorm = FMath::Loge(1.f+FlowMax);
    for (int32 I=0; I<Cells; ++I)
    {
        const FVector2D P = V.Position(I);
        FStencil St;
        if (!St.Set(T,P) || OasisPipeline::InPermanentWater(E,P)) continue;
        float NativeSlope = -1.f;
        if (T.NativeHeight.Num())
        {
            float Z; FVector Normal;
            if (!T.Surface(P,Z,Normal) || !FMath::IsFinite(Z) || Normal.ContainsNaN()) continue;
            NativeSlope = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Normal.Z,0.f,1.f)));
        }
        FDrivers D;
        D.M = St.Sample(M,-1.f); D.A = St.Sample(SaltMap,-1.f); D.G = St.Sample(GroundMap,-1.f);
        D.Flood01 = St.Sample(E.Flooding,-1.f); D.SlopeDeg = St.Sample(T.SlopeMap,-1.f);
        if (D.M<0.f || D.A<0.f || D.G<0.f || D.SlopeDeg<0.f || D.Flood01<0.f) continue;
        D.ShoreCm = St.Sample(E.WaterDistance,-1.f,true);
        D.RouteCm = A.EffectiveWaterDistance.Num() ? St.Sample(A.EffectiveWaterDistance,-1.f,true) : D.ShoreCm;
        D.O = Unit(St.Sample(A.OasisInfluence,.6f*D.M+.4f*D.G)); D.Potential = Unit(St.Sample(A.VegetationPotential,D.O));
        D.Flow01 = Unit(FMath::Loge(1.f+FMath::Max(0.f,St.Sample(T.FlowAccumulationMap,0.f)))/FlowNorm);
        D.bHabitat = H.Cells.Num()!=0;
        if (D.bHabitat) for (int32 J=0; J<4; ++J) if (St.W[J]>0.f)
            for (int32 Hx=0; Hx<OasisHabitatCount; ++Hx) D.HabitatMix[Hx] += St.W[J]*Unit(H.Cells[St.I[J]].Weights[Hx]);
        V.Land[I] = 1; V.TerrainIndex[I] = St.Nearest;
        for (int32 S=0; S<Plans.Num(); ++S)
        {
            const FPlan& Plan = Plans[S];
            if (NativeSlope>=0.f && (NativeSlope<Plan.Slopes.X || NativeSlope>Plan.Slopes.Y)) continue;
            const float Score = Plan.Suitability(D,Settings.bMinimum);
            V.Fields[S].S[I] = Score; V.Fields[S].K[I] = Plan.KMax*FMath::Pow(Score,Plan.Gamma);
        }
    }
    V.FieldSeconds = FPlatformTime::Seconds()-Start;
    return true;
}
}
