#include "OasisV24.h"
#include "OasisEcologyCache.h"
#include "HAL/PlatformTime.h"

namespace OasisV24Ground
{
    // Permanent slots, not FName indices or profile order. All random draws are pure
    // functions of (world seed, slot, cell, stream); no mutable random generator.
    const TCHAR* const Names[] = { TEXT("Reeds"), TEXT("Halophytes"), TEXT("GroundCover") };
    uint32 Mix(uint32 X)
    {
        X ^= X >> 16; X *= 0x7feb352du; X ^= X >> 15; X *= 0x846ca68bu; return X ^ (X >> 16);
    }
    float Unit(uint32 X) { return float(Mix(X) >> 8) * (1.f/16777216.f); }
    FORCEINLINE float Sat(float X) { return FMath::Clamp(X,0.f,1.f); }

    struct FTransport
    {
        int32 Wind, Flow, Isotropic;
        float FlowWeight;
    };

    struct FLayer
    {
        int32 Slot, Radius, InnerRadius, LongRadius, MiddleRadius;
        float InvShort, InvInner, InvLong, InvMiddle, WindWeight;
        FVector Weights;
        const FOasisV24SpeciesProfile* A;
        FOasisV24Field* G;
        TArray<FTransport> Edges;
        TArray<float> Next;
    };

    // All kernels are normalized by their full support, including zeros beyond
    // the plot and in water. No renormalization around holes (no invented donors).
    double Area(int32 R) { const double D=2.*R+1.; return D*D; }
    int32 Landing(const FOasisV24Result& V, int32 X, int32 Y, float DX, float DY)
    {
        const int32 U = X+FMath::RoundToInt(DX), T=Y+FMath::RoundToInt(DY);
        if (U<0 || U>=V.W || T<0 || T>=V.H || (U==X && T==Y)) return INDEX_NONE;
        const int32 I=T*V.W+U;
        return V.Land[I] ? I : INDEX_NONE;
    }

    void Prepare(const FOasisEcologyCache& C, FOasisV24Result& V, FVector2D Wind, int32 Seed, FLayer& L)
    {
        const FOasisV24SpeciesProfile& A=*L.A;
        FOasisV24Field& G=*L.G;
        const int32 N=V.Land.Num(), Limit=FMath::Max(2, FMath::Max(V.W,V.H));
        L.Radius=FMath::Clamp(FMath::RoundToInt(FMath::Clamp(A.ShortCm/V.Step,1.f,float(Limit-1))),1,Limit-1);
        L.InnerRadius=FMath::Max(1,L.Radius/2);
        L.LongRadius=FMath::Clamp(FMath::RoundToInt(FMath::Clamp(A.LongCm/V.Step,1.f,float(Limit))),L.Radius+1,Limit);
        L.MiddleRadius=FMath::Max(L.Radius+1,(L.LongRadius+L.Radius)/2);
        L.InvShort=float(1./(Area(L.Radius)-1.)); L.InvInner=float(1./(Area(L.InnerRadius)-1.));
        L.InvLong=float(1./(Area(L.LongRadius)-Area(L.Radius))); L.InvMiddle=float(1./(Area(L.MiddleRadius)-Area(L.Radius)));
        L.Weights=FVector(FMath::Max(0.f,A.Competition.X),FMath::Max(0.f,A.Competition.Y),FMath::Max(0.f,A.Competition.Z));
        L.Weights[L.Slot]+=FMath::Max(0.f,A.SelfInhibition); // long-range resource inhibition even in a monoculture
        L.WindWeight=Sat(A.WindBias);
        G.Seed.Init(0.f,N); G.B.Init(0.f,N); G.F.Init(0.f,N); G.R.Init(0.f,N);
        G.Death.Init(0.f,N); G.Propagation.Init(0.f,N); L.Next.Init(0.f,N);
        L.Edges.SetNumUninitialized(N);
        const float Lambda=FMath::Max(0.f,A.SeedPerHa)*V.Step*V.Step/100000000.f; // cm^2 / ha
        const float Reach=FMath::Clamp(A.DispersalCm/V.Step,0.f,float(Limit));
        const float Diag=.70710678f;
        const FVector2D Dirs[8]={FVector2D(1,0),FVector2D(Diag,Diag),FVector2D(0,1),FVector2D(-Diag,Diag),FVector2D(-1,0),FVector2D(-Diag,-Diag),FVector2D(0,-1),FVector2D(Diag,-Diag)};
        const uint32 Salt=Mix(uint32(Seed)^((uint32(L.Slot)+1u)*0x9e3779b9u));
        for (int32 Y=0,I=0;Y<V.H;++Y) for(int32 X=0;X<V.W;++X,++I)
        {
            FTransport& E=L.Edges[I]; E.Wind=E.Flow=E.Isotropic=INDEX_NONE; E.FlowWeight=0.f;
            if (!V.Land[I] || G.K[I]<=0.f) continue;
            const uint32 Key=Mix(uint32(I)^Salt);
            const float P=1.f-FMath::Exp(-Lambda*Sat(G.S[I]));
            if (Unit(Key^0xa796bf31u)<P) G.B[I]=G.Seed[I]=Sat(G.K[I])*(.35f+.4f*Unit(Key^0xe93da214u));
            if (Reach<=0.f || A.DispersalRate<=0.f) continue;
            const float Dist=Reach*(.58f+.42f*Unit(Key^0x5b564e21u));
            E.Wind=Landing(V,X,Y,Wind.X*Dist,Wind.Y*Dist);
            const FVector2D& D=Dirs[Mix(Key^0x5f976439u)&7u];
            E.Isotropic=Landing(V,X,Y,D.X*Dist,D.Y*Dist);
            const int32 T=V.TerrainIndex.IsValidIndex(I)?V.TerrainIndex[I]:INDEX_NONE;
            if (C.Terrain.Width<=0 || !C.Terrain.FlowDirection.IsValidIndex(T)) continue;
            const int32 J=C.Terrain.FlowDirection[T];
            if (J==T || !C.Terrain.FlowDirection.IsValidIndex(J)) continue;
            // Terrain.FlowDirection contains the downstream D8 cell INDEX, not a direction code.
            const FVector2D Flow=FVector2D(float(J%C.Terrain.Width-T%C.Terrain.Width),float(J/C.Terrain.Width-T/C.Terrain.Width)).GetSafeNormal();
            E.Flow=Landing(V,X,Y,Flow.X*Dist,Flow.Y*Dist); E.FlowWeight=Sat(A.FlowBias);
        }
    }

    // Two reusable summed-area tables per target: short conspecific biomass and
    // long competitor biomass. The matrix has exactly three named ecological slots.
    void Prefix(const FOasisV24Result& V, const FLayer& L, const float* const BySlot[3], TArray<double>& Short, TArray<double>& Long)
    {
        const int32 Pitch=V.W+1;
        const float* Own=L.G->B.GetData();
        for (int32 Y=0;Y<V.H;++Y)
        {
            double A=0., B=0.;
            int32 I=Y*V.W, U=Y*Pitch+1;
            for (int32 X=0;X<V.W;++X,++I,++U)
            {
                A+=Own[I];
                B+=L.Weights.X*BySlot[0][I]+L.Weights.Y*BySlot[1][I]+L.Weights.Z*BySlot[2][I];
                Short[U+Pitch]=Short[U]+A; Long[U+Pitch]=Long[U]+B;
            }
        }
    }
    FORCEINLINE double Box(const TArray<double>& P,int32 X,int32 Y,int32 R,int32 W,int32 H)
    {
        const int32 A=FMath::Max(0,X-R),B=FMath::Min(W,X+R+1);
        const int32 T=FMath::Max(0,Y-R)*(W+1),U=FMath::Min(H,Y+R+1)*(W+1);
        return (P[U+B]-P[T+B])-(P[U+A]-P[T+A]);
    }

    // Source-forward (actual flow at donor), with a fixed-point gather. Colliding
    // arrivals sum exactly in ANY traversal order; there is no in-place spreading.
    void Transport(const FLayer& L, TArray<uint64>& Incoming)
    {
        FMemory::Memzero(Incoming.GetData(),Incoming.Num()*sizeof(uint64));
        const float Rate=Sat(L.A->DispersalRate);
        if (Rate<=0.f || L.A->DispersalCm<=0.f) return;
        for (int32 I=0;I<Incoming.Num();++I)
        {
            const float B=L.G->B[I]; if (B<=0.f) continue;
            const FTransport& E=L.Edges[I];
            const float Wind=L.WindWeight, Flow=E.FlowWeight, Sum=FMath::Max(1.f,Wind+Flow);
            const float Flux=B*Rate*16777216.f/Sum;
            if (E.Wind!=INDEX_NONE) Incoming[E.Wind]+=uint32(Flux*Wind+.5f);
            if (E.Flow!=INDEX_NONE) Incoming[E.Flow]+=uint32(Flux*Flow+.5f);
            if (E.Isotropic!=INDEX_NONE) Incoming[E.Isotropic]+=uint32(Flux*FMath::Max(0.f,Sum-Wind-Flow)+.5f);
        }
    }

    void Capture(FOasisV24Result& V,const TArray<FLayer>& Layers,int32 Round)
    {
        if (V.FrameSteps.Num() && V.FrameSteps.Last()==Round) return;
        V.FrameSteps.Add(Round);
        TArray<float>& Frame=V.Frames[V.Frames.AddDefaulted()]; Frame.Init(0.f,V.Land.Num());
        for (const FLayer& L:Layers) for(int32 I=0;I<Frame.Num();++I) Frame[I]+=(1.f-Frame[I])*L.G->B[I];
    }
}

void OasisV24::GroundCA(const FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV24Settings& Settings, int32 Seed, FOasisV24Result& V, bool bReverseTraversal)
{
    using namespace OasisV24Ground;
    const double Start=FPlatformTime::Seconds();
    V.Iterations=0; V.bConverged=false; V.CASeconds=0.; V.Frames.Reset(); V.FrameSteps.Reset(); V.IterationSeconds.Reset();
    const int32 N=V.Land.Num();
    if (V.W<=0 || V.H<=0 || int64(V.W)*V.H!=N || (int64(V.W)+1)*(int64(V.H)+1)>MAX_int32 || !(V.Step>0.f)) return;
    TArray<FLayer> Layers;
    const float Angle=FMath::DegreesToRadians(Settings.WindDegrees);
    const FVector2D Wind(FMath::Cos(Angle),FMath::Sin(Angle));
    for (int32 Slot=0; Slot<3; ++Slot)
    {
        const FName Name(Names[Slot]);
        for (int32 S=0; S<Profiles.Num() && S<V.Fields.Num(); ++S)
        {
            if (Profiles[S].SpeciesName!=Name) continue;
            FOasisV24Field& G=V.Fields[S];
            if ((Settings.bGrassOnly && Slot!=2) || G.S.Num()!=N || G.K.Num()!=N)
            {
                G.Seed.Reset(); G.B.Reset(); G.F.Reset(); G.R.Reset(); G.Death.Reset(); G.Propagation.Reset(); break;
            }
            FLayer& L=Layers[Layers.AddDefaulted()]; L.Slot=Slot; L.A=&Profiles[S].V24; L.G=&G;
            Prepare(C,V,Wind,Seed,L); break;
        }
    }
    if (!Layers.Num()) { V.CASeconds=FPlatformTime::Seconds()-Start; return; }
    Capture(V,Layers,0);
    TArray<float> Zero; Zero.Init(0.f,N);
    TArray<uint64> Incoming; Incoming.SetNumUninitialized(N);
    TArray<double> Short,Long; Short.Init(0.,(V.W+1)*(V.H+1)); Long.Init(0.,Short.Num());
    const bool bShade=V.Shade.Num()==N;
    const int32 Max=FMath::Clamp(Settings.MaxIterations,1,128), Required=FMath::Max(1,Settings.StableRounds);
    int32 Stable=0;
    for (int32 Round=1; Round<=Max; ++Round)
    {
        const double Tick=FPlatformTime::Seconds();
        const float* Prev[3]={Zero.GetData(),Zero.GetData(),Zero.GetData()};
        for(const FLayer& L:Layers) Prev[L.Slot]=L.G->B.GetData();
        float MaxChange=0.f;
        for(FLayer& L:Layers)
        {
            FOasisV24Field& G=*L.G; const FOasisV24SpeciesProfile& A=*L.A;
            Prefix(V,L,Prev,Short,Long); Transport(L,Incoming);
            const float ShadeResponse=1.f-2.f*Sat(A.ShadeTolerance);
            for (int32 Row=0; Row<V.H; ++Row) for(int32 Col=0; Col<V.W; ++Col)
            {
                const int32 Y=bReverseTraversal ? V.H-1-Row : Row, X=bReverseTraversal ? V.W-1-Col : Col, I=Y*V.W+X;
                const float K=Sat(G.K[I]); if (!V.Land[I] || K<=0.f) continue;
                const float B=G.B[I], S=Sat(G.S[I]);
                const double Inner=Box(Long,X,Y,L.Radius,V.W,V.H);
                float Near=float((Box(Short,X,Y,L.Radius,V.W,V.H)-B)*L.InvShort);
                float Far=float((Box(Long,X,Y,L.LongRadius,V.W,V.H)-Inner)*L.InvLong);
                if (Settings.bTentKernel) // stepped tent/annulus, a convex sum of two normalized boxes (not a Gaussian)
                {
                    Near=.40f*Near+.60f*float((Box(Short,X,Y,L.InnerRadius,V.W,V.H)-B)*L.InvInner);
                    Far=.55f*Far+.45f*float((Box(Long,X,Y,L.MiddleRadius,V.W,V.H)-Inner)*L.InvMiddle);
                }
                const float F=G.F[I]=Sat(FMath::Max(0.f,A.Facilitation)*Near), R=G.R[I]=Sat(Far);
                // Shade affects growth suitability and survival, not the cached abiotic S and K; no hard exclusion.
                const float Shadow=ShadeResponse*(bShade?Sat(V.Shade[I]):0.f);
                const float ShadeFactor=1.f+Sat(A.ShadeMortality)*Shadow;
                const float GrowthS=Sat(S*(1.f-Sat(A.ShadeEstablishment)*Shadow));
                const float Death=G.Death[I]=B*Sat((FMath::Max(0.f,A.Mortality)*(.45f+1.5f*(1.f-S))+FMath::Max(0.f,A.CompetitionMortality)*R)*ShadeFactor);
                const float Survivor=B-Death, Room=FMath::Max(0.f,K-Survivor), Vacancy=Room/K;
                const float Establish=(.12f+.88f*GrowthS)*Vacancy*(1.f-Sat(A.RecruitmentInhibition)*R);
                const float Growth=FMath::Max(0.f,A.BaseGrowth)*Establish;
                const float OwnBirth=FMath::Min(Room,Growth*B);
                const float LocalSpread=FMath::Min(Room-OwnBirth,Growth*.82f*F);
                const float Birth=OwnBirth+LocalSpread;
                const float Move=FMath::Min(FMath::Max(0.f,Room-Birth),float(double(Incoming[I])/16777216.)*Establish);
                // Last step's realized short-range expansion AND remote immigration, excluding in-place growth.
                G.Propagation[I]=LocalSpread+Move;
                L.Next[I]=FMath::Clamp(Survivor+Birth+Move,0.f,K);
                MaxChange=FMath::Max(MaxChange,FMath::Abs(L.Next[I]-B));
            }
        }
        // Only here do all three species advance to t+1. No new donor is observed during this tick.
        for(FLayer& L:Layers) Swap(L.G->B,L.Next);
        V.Iterations=Round;
        Stable=MaxChange<=FMath::Max(0.f,Settings.Convergence)?Stable+1:0;
        V.bConverged=Stable>=Required;
        if (Round==1 || (Round>=4 && (Round&(Round-1))==0) || Round==Max || V.bConverged) Capture(V,Layers,Round);
        V.IterationSeconds.Add(FPlatformTime::Seconds()-Tick);
        if (V.bConverged) break;
    }
    V.CASeconds=FPlatformTime::Seconds()-Start;
}
