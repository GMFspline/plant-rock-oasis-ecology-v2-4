#include "OasisV24SamplingPrivate.h"

namespace OasisV24GroundPlacement
{
    // 8-connected live biomass: IDs are assigned only to eligible cells, not a rectangular patch envelope.
    int32 Label(const FOasisV24Result& V, const FOasisV24Field& F, float Threshold, TArray<int32>& IDs)
    {
        IDs.Init(INDEX_NONE,V.Land.Num()); TArray<int32> Stack; int32 Patches=0;
        const auto Live=[&](int32 I){return V.Land[I] && F.K[I]>0.f && F.B[I]>0.f && F.B[I]>=Threshold;};
        for (int32 I=0; I<V.Land.Num(); ++I) if (IDs[I]==INDEX_NONE && Live(I))
        {
            const int32 ID=Patches++; IDs[I]=ID; Stack.Add(I);
            while (Stack.Num())
            {
                const int32 J=Stack.Pop(false), X=J%V.W, Y=J/V.W;
                for (int32 DY=-1; DY<=1; ++DY) for (int32 DX=-1; DX<=1; ++DX)
                {
                    const int32 XX=X+DX, YY=Y+DY;
                    if (XX<0 || XX>=V.W || YY<0 || YY>=V.H) continue;
                    const int32 K=YY*V.W+XX;
                    if (IDs[K]==INDEX_NONE && Live(K)) { IDs[K]=ID; Stack.Add(K); }
                }
            }
        }
        return Patches;
    }
}

void OasisV24::PlaceGround(FOasisEcologyCache& C, const TArray<FOasisSpeciesProfile>& P,
    const FOasisV24Settings& Settings, int32 Seed, FOasisV24Result& V)
{
    using namespace OasisV24Sampling;
    const double Start=FPlatformTime::Seconds();
    if (Settings.Mode==EOasisV24Mode::Disabled || !Ready(C,V)) return;
    const bool CA=Settings.Mode==EOasisV24Mode::Ground || Settings.Mode==EOasisV24Mode::Full;
    const float Threshold=Bounded(Settings.PatchThreshold,0.f,1.f,.02f);
    C.Points.SetNum(P.Num());
    for (int32 S=0; S<P.Num() && S<V.Fields.Num(); ++S)
    {
        const FName Name=P[S].SpeciesName;
        if (Name!=TEXT("Reeds") && Name!=TEXT("Halophytes") && Name!=TEXT("GroundCover")) continue;
        TArray<FOasisSamplePoint>& Out=C.Points[S]; Out.Reset();
        FOasisV24Field& F=V.Fields[S]; Reset(F);
        if (Settings.bGrassOnly && Name!=TEXT("GroundCover")) { F.B.Init(0.f,V.Land.Num()); continue; }
        if (F.K.Num()!=V.Land.Num()) continue;
        if (!CA) F.B=F.K; // Static density proxy only; no seed, growth or iteration is synthesized.
        if (F.B.Num()!=V.Land.Num()) continue;
        TArray<int32> Patches;
        F.GroundPatches=OasisV24GroundPlacement::Label(V,F,Threshold,Patches);
        FCells Cells(C.Terrain); Cells.Build(V,[&](int32 I){ return Patches[I]!=INDEX_NONE ? F.B[I] : 0.f; });
        FRandomStream R(int32(OasisDistribution::Private::SpeciesSeed(Seed,Name,0xea172ba4u)));
        // Density in plants/m² at unit B, spatially integrated over the actual foreground, NOT the old quota.
        F.Target=Count(Cells.Mass*Bounded(P[S].V24.GroundDensityM2,0.f,1000000.f)/10000.+R.FRand());
        FScatter Scatter(C,V,P[S],F,Out);
        ScatterWeighted(Scatter,Cells,F.B,Threshold,&Patches,R,Cap(Settings),false);
    }
    V.PlacementSeconds=FPlatformTime::Seconds()-Start;
}
