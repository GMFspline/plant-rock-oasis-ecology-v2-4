#pragma once

#include "OasisV24.h"
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "Math/RandomStream.h"
#include <cmath>

// Candidate generation shares geometry and units, never a point index between species.
namespace OasisV24Sampling
{
    inline float Bounded(float X, float L, float H, float Default = 0.f)
    { return FMath::IsFinite(X) ? FMath::Clamp(X, L, H) : Default; }

    inline bool Ready(const FOasisEcologyCache& C, const FOasisV24Result& V)
    {
        const FOasisTerrainData& T = C.Terrain;
        return V.Step > 0.f && FMath::IsFinite(V.Step) && V.W > 0 && V.H > 0 && int64(V.W)*V.H == V.Land.Num()
            && V.Land.Num() <= 1000000 && T.Width >= 2 && T.Height >= 2 && T.CellSize > 0.f
            && int64(T.Width)*T.Height == T.ValidMask.Num() && T.ValidMask.Num() == T.WaterMask.Num()
            && T.ValidMask.Num() == T.NormalMap.Num() && T.ValidMask.Num() == T.HeightMap.Num();
    }

    inline bool LandAt(const FOasisEcologyCache& C, const FOasisV24Result& V, const FOasisSpeciesProfile& P,
        const FVector2D& Pos, int32& Cell)
    {
        Cell = V.Index(Pos);
        if (!V.Land.IsValidIndex(Cell) || !V.Land[Cell]) return false;
        const FOasisTerrainData& T = C.Terrain;
        const int32 I = T.NearestIndex(Pos);
        if (I == INDEX_NONE || T.WaterMask[I] || OasisPipeline::InPermanentWater(C.Environment, Pos)) return false;
        float Z; FVector N;
        if (!T.Surface(Pos, Z, N) || !FMath::IsFinite(Z) || N.ContainsNaN() || N.IsNearlyZero()) return false;
        const FVector2D SlopeRange = OasisDistribution::Private::SlopeRange(P);
        const float Slope = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(N.Z, -1.f, 1.f)));
        const float GridSlope = T.Sample(T.SlopeMap, Pos);
        const float Flood=T.Sample(C.Environment.Flooding,Pos);
        return Slope >= SlopeRange.X && Slope <= SlopeRange.Y && GridSlope >= SlopeRange.X && GridSlope <= SlopeRange.Y
            && FMath::IsFinite(Flood) && Flood <= OasisDistribution::Private::FloodLimit(P);
    }

    // CDF of weight x clipped cell area, in cm². Inverse sampling has no scan-order bias at a cap.
    struct FCells
    {
        TArray<double> Prefix;
        TArray<int32> Indices;
        FVector2D Min, Max;
        double Mass = 0.;
        FCells(const FOasisTerrainData& T) : Min(T.WorldOrigin.X, T.WorldOrigin.Y),
            Max(Min + FVector2D((T.Width-1)*T.CellSize, (T.Height-1)*T.CellSize)) {}

        void Box(const FOasisV24Result& V, int32 I, FVector2D& Lo, FVector2D& Hi) const
        {
            const FVector2D Mid = V.Position(I), H(.5f*V.Step, .5f*V.Step);
            Lo = FVector2D(FMath::Max(Min.X, Mid.X-H.X), FMath::Max(Min.Y, Mid.Y-H.Y));
            Hi = FVector2D(FMath::Min(Max.X, Mid.X+H.X), FMath::Min(Max.Y, Mid.Y+H.Y));
        }
        template<class Fn> void Build(const FOasisV24Result& V, Fn Weight)
        {
            for (int32 I=0; I<V.Land.Num(); ++I) if (V.Land[I])
            {
                const float W = Weight(I);
                if (!(W>0.f) || !FMath::IsFinite(W)) continue;
                FVector2D Lo, Hi; Box(V,I,Lo,Hi);
                if (Hi.X<=Lo.X || Hi.Y<=Lo.Y) continue;
                Mass += double(W)*(Hi.X-Lo.X)*(Hi.Y-Lo.Y); Prefix.Add(Mass); Indices.Add(I);
            }
        }
        int32 Sample(const FOasisV24Result& V, FRandomStream& R, FVector2D& Pos) const
        {
            if (!Indices.Num()) return INDEX_NONE;
            const double Pick = ((double(R.GetUnsignedInt())+.5)/4294967296.)*Mass;
            int32 A=0, B=Indices.Num()-1;
            while (A<B) { const int32 M=A+(B-A)/2; if (Pick<Prefix[M]) B=M; else A=M+1; }
            const int32 I = Indices[A]; FVector2D Lo, Hi; Box(V,I,Lo,Hi);
            const float X = R.FRandRange(Lo.X,Hi.X); const float Y = R.FRandRange(Lo.Y,Hi.Y);
            Pos=FVector2D(X,Y); return I;
        }
    };

    inline int32 Count(double Value)
    { return Value > 0. ? int32(FMath::Min<double>(Value, MAX_int32)) : 0; }

    inline int32 Cap(const FOasisV24Settings& S) { return FMath::Clamp(S.MaxInstancesPerSpecies, 0, 200000); }
    inline int32 LimitAttempts(int32 Goal) { return FMath::Min(1200000, 24*Goal); }

    // Per-species, fixed-distance spatial hash, logical O(1) nearby comparisons.
    struct FScatter
    {
        const FOasisEcologyCache& C; const FOasisV24Result& V;
        const FOasisSpeciesProfile& P; FOasisV24Field& F; TArray<FOasisSamplePoint>& Out;
        TMap<FIntPoint,int32> Heads; TArray<int32> Next;
        float Gap; FVector2D ScaleRange;
        FScatter(const FOasisEcologyCache& InC, const FOasisV24Result& InV, const FOasisSpeciesProfile& InP,
            FOasisV24Field& InF, TArray<FOasisSamplePoint>& InOut)
            : C(InC), V(InV), P(InP), F(InF), Out(InOut), Gap(Bounded(P.V24.SpacingCm,1.f,1000000.f,49.f)), ScaleRange(P.GetValidatedScaleRange()) {}

        bool Add(FVector2D Pos, int32 Cluster, const TArray<float>& Density, float Threshold, FRandomStream& R, bool Woody,
            bool ThinOffspring=false, bool* HabitatLoss=nullptr)
        {
            ++F.Attempts;
            int32 I;
            if (!LandAt(C,V,P,Pos,I) || !Density.IsValidIndex(I) || !F.K.IsValidIndex(I)) { ++F.LandRejected; return false; }
            if (!(Density[I]>0.f) || Density[I]<Threshold || !(F.K[I]>0.f) || (ThinOffspring && R.FRand()>=Bounded(F.K[I],0.f,1.f)))
            {
                ++F.HabitatRejected;
                if (HabitatLoss) *HabitatLoss=true;
                return false;
            }
            const FVector2D Local=(Pos-V.Origin)/Gap;
            if (FMath::Abs(Local.X)>1.e9f || FMath::Abs(Local.Y)>1.e9f) { ++F.LandRejected; return false; }
            const FIntPoint Key(FMath::FloorToInt(Local.X),FMath::FloorToInt(Local.Y));
            for (int32 DY=-1; DY<=1; ++DY) for (int32 DX=-1; DX<=1; ++DX)
                if (const int32* Head=Heads.Find(FIntPoint(Key.X+DX,Key.Y+DY)))
                    for (int32 J=*Head; J!=INDEX_NONE; J=Next[J]) if (FVector2D::DistSquared(Pos,Out[J].Position)<Gap*Gap)
                        { ++F.SpacingRejected; return false; }
            FOasisSamplePoint A; A.Position=Pos; A.ClusterId=Cluster; A.Suitability=F.S.IsValidIndex(I)?F.S[I]:0.f; A.Density=Density[I];
            const float T=R.FRand();
            if (Woody)
            {
                // Habitat quality changes the age distribution, not just count. Cohorts occupy disjoint portions
                // of the authored scale interval. Independent X/Y/Z variation never enlarges the mesh asset.
                const float Bias=Bounded(P.V24.AgeHabitatBias,0.f,1.f);
                const float Q=.65f*Bounded(A.Suitability,0.f,1.f)+.35f*Bounded(F.K[I],0.f,1.f);
                const float J=Bounded(P.V24.AgeWeights.X,0.f,100.f)*(1.f+Bias*(1.f-2.f*Q));
                const float M=Bounded(P.V24.AgeWeights.Y,0.f,100.f);
                const float O=Bounded(P.V24.AgeWeights.Z,0.f,100.f)*(1.f+Bias*(2.f*Q-1.f));
                const float Pick=R.FRand()*(J+M+O);
                const int32 Age=(J+M+O<=0.f || (Pick>=J && Pick<J+M)) ? 1 : (Pick<J ? 0 : 2);
                const float Low[]={0.f,.34f,.74f}, High[]={.22f,.63f,1.f};
                const auto Axis=[&](float Variation)
                {
                    const float Relative=FMath::Clamp(T+R.FRandRange(-1.f,1.f)*Bounded(Variation,0.f,1.f),0.f,1.f);
                    return FMath::Lerp(ScaleRange.X,ScaleRange.Y,FMath::Lerp(Low[Age],High[Age],Relative));
                };
                const float X=Axis(P.V24.AxisVariation.X), Y=Axis(P.V24.AxisVariation.Y), Z=Axis(P.V24.AxisVariation.Z);
                A.V24Scale=FVector(X,Y,Z);
            }
            else A.V24Scale=FVector(FMath::Lerp(ScaleRange.X,ScaleRange.Y,T));
            A.V24Yaw=R.FRandRange(-PI,PI);
            const int32* Old=Heads.Find(Key); Next.Add(Old?*Old:INDEX_NONE); Heads.Add(Key,Out.Add(A)); return true;
        }
    };

    inline void Reset(FOasisV24Field& F)
    {
        F.Target=F.Truncated=F.SpacingRejected=F.LandRejected=F.GroundPatches=0;
        F.Attempts=F.ParentAttempts=F.ParentLandRejected=F.HabitatRejected=0; F.Centers.Reset();
    }

    inline void ScatterWeighted(FScatter& Scatter, const FCells& Cells, const TArray<float>& Density,
        float Threshold, const TArray<int32>* Patches, FRandomStream& R, int32 CapCount, bool IsWoody)
    {
        FOasisV24Field& F=Scatter.F;
        const int32 Goal=FMath::Min(F.Target,CapCount); F.Truncated=F.Target-Goal;
        for (int32 N=0; N<LimitAttempts(Goal) && Scatter.Out.Num()<Goal; ++N)
        {
            FVector2D Pos; const int32 I=Cells.Sample(Scatter.V,R,Pos);
            if (I==INDEX_NONE) break;
            const int32 Actual=Scatter.V.Index(Pos); // Float rounding at a shared cell boundary must not mislabel components.
            if (I!=Actual) { ++F.Attempts; ++F.LandRejected; continue; }
            Scatter.Add(Pos,Patches?(*Patches)[I]:INDEX_NONE,Density,Threshold,R,IsWoody);
        }
    }
}
