#include "OasisV24.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "OasisEcologyCache.h"
#include "Misc/AutomationTest.h"

namespace OasisV24GroundTests
{
    constexpr uint32 Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter;

    struct FPlot
    {
        FOasisEcologyCache C;
        TArray<FOasisSpeciesProfile> P;
        FOasisV24Settings Settings;
        FOasisV24Result V;

        FPlot(int32 W = 41, int32 H = 33)
        {
            Settings.bGrassOnly = true;
            Settings.MaxIterations = 8;
            Settings.Convergence = 0.f;
            Settings.StableRounds = 2;
            V.W = C.Terrain.Width = W;
            V.H = C.Terrain.Height = H;
            V.Step = C.Terrain.CellSize = 100.f;
            V.Land.Init(1, W*H);
            V.TerrainIndex.SetNumUninitialized(W*H);
            C.Terrain.FlowDirection.Init(INDEX_NONE, W*H);
            for (int32 I=0; I<W*H; ++I) V.TerrainIndex[I] = I;
            V.Shade.Init(0.f, W*H);
            Add(TEXT("GroundCover"));
        }

        void Add(FName Name)
        {
            const int32 S = P.AddDefaulted();
            P[S].SpeciesName = Name;
            auto& A = P[S].V24;
            A.SeedPerHa = 250.f; A.ShortCm = 200.f; A.LongCm = 650.f;
            A.BaseGrowth = .7f; A.Mortality = .08f; A.Facilitation = 1.f;
            A.Competition = FVector(.32f,.42f,.35f);
            A.DispersalRate = .45f; A.DispersalCm = 500.f;
            A.WindBias = .7f; A.FlowBias = .2f; A.ShadeTolerance = .5f;
            auto& G = V.Fields[V.Fields.AddDefaulted()];
            G.S.Init(.9f,V.W*V.H); G.K.Init(.85f,V.W*V.H);
        }
        void Run(int32 Seed = 917) { OasisV24::GroundCA(C,P,Settings,Seed,V); }
    };

    double Mass(const TArray<float>& A)
    {
        double Sum = 0.; for (float X : A) Sum += X; return Sum;
    }
}

// Single-species contract: a seed alone can establish; finite resources, water and
// dispersal gates still apply without either of the two other ground species.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GrassEstablish, "OasisEcology.V24.Ground.Grass.Establishment", OasisV24GroundTests::Flags)
bool FOasisV24GrassEstablish::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot;
    const int32 N = Plot.V.W*Plot.V.H;
    for (int32 I=0; I<N; ++I)
    {
        if (I % 9 == 0) Plot.V.Land[I] = 0;
        if (I % 11 == 0) Plot.V.Fields[0].K[I] = 0.f;
    }
    Plot.Run();
    const auto& G = Plot.V.Fields[0];
    if (G.B.Num()!=N || G.F.Num()!=N || G.R.Num()!=N || G.Seed.Num()!=N || G.Death.Num()!=N || G.Propagation.Num()!=N || !Plot.V.Frames.Num()) return false;
    int32 Founders=0, Colonized=0;
    bool bRange=true, bLegal=true;
    for (int32 I=0; I<N; ++I)
    {
        Founders += G.Seed[I]>0.f;
        Colonized += G.Seed[I]==0.f && G.B[I]>.005f;
        bRange &= G.B[I]>=0.f && G.B[I]<=G.K[I]+1.e-6f && G.F[I]>=0.f && G.F[I]<=1.f && G.R[I]>=0.f && G.R[I]<=1.f;
        if (!Plot.V.Land[I] || !G.K[I]) bLegal &= !G.Seed[I] && !G.B[I] && !G.F[I] && !G.R[I] && !G.Death[I] && !G.Propagation[I];
    }
    TestTrue(TEXT("Multiple independent founders, not a continuous noise field"), Founders>2 && Founders<N/5);
    TestTrue(TEXT("Local recruitment and/or dispersal colonizes previously empty sites"), Colonized>0);
    TestTrue(TEXT("Biomass bounded by local K; finite diagnostics in [0,1]"), bRange);
    TestTrue(TEXT("Water, holes and K=0 remain entirely empty"), bLegal);
    TestTrue(TEXT("Actual previous-step deaths and immigrants recorded"), Mass(G.Death)>0. && Mass(G.Propagation)>0.);
    TestTrue(TEXT("First and last snapshot are the real seed and final fields"), Plot.V.Frames[0]==G.Seed && Plot.V.Frames.Last()==G.B);
    TestTrue(TEXT("Founder field is not the final cover"), G.Seed!=G.B);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GrassConvergence, "OasisEcology.V24.Ground.Grass.Convergence", OasisV24GroundTests::Flags)
bool FOasisV24GrassConvergence::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot; Plot.P[0].V24.SeedPerHa = 0.f; Plot.Settings.StableRounds = 3;
    Plot.Run();
    TestEqual(TEXT("Exactly three stationary rounds required"), Plot.V.Iterations, 3);
    TestTrue(TEXT("Empty landscape converged without spontaneous biomass"), Plot.V.bConverged && Mass(Plot.V.Fields[0].B)==0.);
    TestTrue(TEXT("No fabricated future snapshots"), Plot.V.FrameSteps.Num()>1 && Plot.V.FrameSteps[0]==0 && Plot.V.FrameSteps.Last()==3 && Plot.V.Frames.Num()==Plot.V.FrameSteps.Num());
    Plot.P[0].V24.SeedPerHa=500.f; Plot.Settings.MaxIterations=1; Plot.Run();
    TestTrue(TEXT("Re-running resets convergence and old timing history"), !Plot.V.bConverged && Plot.V.Iterations==1 && Plot.V.IterationSeconds.Num()==1 && Plot.V.FrameSteps.Last()==1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GrassKernels, "OasisEcology.V24.Ground.Grass.TwoScaleImpulse", OasisV24GroundTests::Flags)
bool FOasisV24GrassKernels::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot(23,23); auto& A=Plot.P[0].V24; auto& G=Plot.V.Fields[0];
    const int32 Center=11*23+11;
    A.SeedPerHa=1.e7f; A.DispersalRate=0.f; A.ShortCm=200.f; A.LongCm=600.f;
    A.Competition=FVector::ZeroVector; A.SelfInhibition=1.f;
    G.S.Init(0.f,23*23); G.S[Center]=1.f;
    Plot.Settings.MaxIterations=1; Plot.Settings.bTentKernel=false; Plot.Run();
    if (G.F.Num()!=23*23 || G.Seed[Center]<=0.f) return false;
    const float Founder=G.Seed[Center];
    TestTrue(TEXT("Normalized 5x5 near kernel excludes the focal plant"), G.F[Center]==0.f && FMath::IsNearlyEqual(G.F[Center+1],Founder/24.f,1.e-6f));
    TestTrue(TEXT("Competition occupies the annulus, not near field or its exterior"), !G.R[Center+1] && FMath::IsNearlyEqual(G.R[Center+4],Founder/144.f,1.e-6f) && !G.R[Center+7]);
    TestTrue(TEXT("Near recruitment counted as realized propagation; no second-hop growth in one tick"), G.Propagation[Center+2]>0.f && G.B[Center+2]>0.f && G.B[Center+3]==0.f);
    const float BoxInner=G.F[Center+1], BoxOuter=G.F[Center+2];
    Plot.Settings.bTentKernel=true; Plot.Run();
    TestTrue(TEXT("Tent concentrates recruitment inside near support"), G.F[Center+1]>BoxInner && G.F[Center+2]<BoxOuter);
    A.Facilitation=0.f; Plot.Run();
    TestTrue(TEXT("No edge expansion when both facilitation and remote dispersal are disabled"), !G.B[Center+1] && !Mass(G.Propagation));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GroundTransport, "OasisEcology.V24.Ground.Grass.SourceDirectedTransport", OasisV24GroundTests::Flags)
bool FOasisV24GroundTransport::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot(31,31); const int32 N=31*31, Center=15*31+15;
    auto& G=Plot.V.Fields[0]; auto& A=Plot.P[0].V24;
    G.S.Init(0.f,N); G.S[Center]=1.f; A.SeedPerHa=1.e7f;
    A.Facilitation=0.f; A.BaseGrowth=0.f; A.DispersalRate=.75f; A.DispersalCm=800.f;
    A.WindBias=1.f; A.FlowBias=0.f; Plot.Settings.MaxIterations=1; Plot.Settings.WindDegrees=0.f;
    auto SingleArrival=[&]()
    {
        int32 Count=0, Location=INDEX_NONE;
        for (int32 I=0; I<G.Propagation.Num(); ++I) if(G.Propagation[I]>0.f) { ++Count; Location=I; }
        return Count==1 ? Location : INDEX_NONE;
    };
    Plot.Run(); const int32 East=SingleArrival();
    Plot.Settings.WindDegrees=180.f; Plot.Run(); const int32 West=SingleArrival();
    TestTrue(TEXT("Wind reversal mirrors remote colonization beyond short radius"), East>Center+2 && East/31==Center/31 && West!=INDEX_NONE && West+East==2*Center);
    A.WindBias=0.f; A.FlowBias=1.f; Plot.C.Terrain.FlowDirection[Center]=Center+31;
    Plot.Run(); const int32 South=SingleArrival();
    TestTrue(TEXT("Source D8 river reaches the actual downstream bank independently of wind"), South>=Center+3*31 && South%31==Center%31);
    if (South==INDEX_NONE) return false;
    Plot.V.Land[South]=0; Plot.Run();
    TestTrue(TEXT("Remote landing on water is lost, not relocated or written to the water grid"), Mass(G.Propagation)==0. && !G.B[South]);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GroundShade, "OasisEcology.V24.Ground.Grass.CanopyResponse", OasisV24GroundTests::Flags)
bool FOasisV24GroundShade::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot; auto& G=Plot.V.Fields[0]; auto& A=Plot.P[0].V24;
    Plot.Settings.MaxIterations=1; A.ShadeTolerance=0.f; A.Mortality=0.f; A.CompetitionMortality=0.f;
    A.ShadeEstablishment=.7f; Plot.Run();
    const double Open=Mass(G.B); const auto Initial=G.Seed, OriginalS=G.S, OriginalK=G.K;
    Plot.V.Shade.Init(.9f,Plot.V.Land.Num()); Plot.Run(); const double SunLoving=Mass(G.B);
    A.ShadeTolerance=1.f; Plot.Run(); const double Tolerant=Mass(G.B);
    TestTrue(TEXT("Canopy modifies establishment even when all mortality is switched off"), SunLoving<Open && Open<Tolerant && SunLoving>0.);
    TestTrue(TEXT("Canopy preserves K, abiotic S and founder locations"), Initial==G.Seed && OriginalS==G.S && OriginalK==G.K);
    A.BaseGrowth=0.f; A.DispersalRate=0.f; A.Mortality=.4f; A.ShadeMortality=.8f; Plot.Run(); const double TolerantD=Mass(G.Death);
    A.ShadeTolerance=0.f; Plot.Run();
    TestTrue(TEXT("Shade-dependent mortality always leaves a valid surviving understorey"), TolerantD<Mass(G.Death) && Mass(G.B)>0.);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GroundCommunity, "OasisEcology.V24.Ground.Community.SeedsOrderingAndFrames", OasisV24GroundTests::Flags)
bool FOasisV24GroundCommunity::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot; Plot.Add(TEXT("Reeds")); Plot.Add(TEXT("Halophytes")); Plot.Add(TEXT("Tamarisk"));
    Plot.Settings.bGrassOnly=false; Plot.Run();
    const int32 N=Plot.V.Land.Num();
    const auto Reference=Plot.V.Fields; const auto Frames=Plot.V.Frames; const auto Steps=Plot.V.FrameSteps;
    if (Reference[0].Seed.Num()!=N || Reference[1].Seed.Num()!=N || Reference[2].Seed.Num()!=N || !Frames.Num()) return false;
    TestTrue(TEXT("Species-specific deterministic seed streams; no woody CA"), Reference[0].Seed!=Reference[1].Seed && Reference[1].Seed!=Reference[2].Seed && !Reference[3].B.Num());
    OasisV24::GroundCA(Plot.C,Plot.P,Plot.Settings,917,Plot.V,true);
    bool bTraversal = Plot.V.Frames==Frames;
    for (int32 S=0; S<3; ++S) bTraversal &= Reference[S].B==Plot.V.Fields[S].B && Reference[S].Propagation==Plot.V.Fields[S].Propagation;
    TestTrue(TEXT("Reverse every cell update traversal: same continuous fields, realized propagation and all frames"),bTraversal);
    bool bUnion=true;
    for (int32 I=0; I<N; ++I)
    {
        float Uncovered=1.f;
        for(int32 S=0; S<3; ++S) Uncovered*=1.f-Reference[S].B[I];
        bUnion &= FMath::IsNearlyEqual(Frames.Last()[I],1.f-Uncovered,1.e-6f);
    }
    TestTrue(TEXT("Final snapshot is the actual union of three biomass layers"),bUnion);
    Plot.P.Swap(0,2); Plot.V.Fields.Swap(0,2); Plot.Run();
    bool bOrder=true;
    for(int32 S=0;S<3;++S) bOrder &= Reference[2-S].B==Plot.V.Fields[S].B && Reference[2-S].F==Plot.V.Fields[S].F && Reference[2-S].R==Plot.V.Fields[S].R;
    TestTrue(TEXT("Profile reordering cannot change any continuous outcome or snapshot"), bOrder && Plot.V.Frames==Frames);
    for (int32 K=1; K<Steps.Num(); ++K)
    {
        Plot.Settings.MaxIterations=Steps[K]; Plot.Run();
        TestTrue(TEXT("A replay truncated at a keyframe reproduces that exact field"), Plot.V.Frames.Last()==Frames[K]);
    }
    Plot.Run(918); TestTrue(TEXT("Another world seed changes the grass biomass"),Plot.V.Fields[2].B!=Reference[0].B);
    Plot.Settings.bGrassOnly=true; Plot.Run();
    TestTrue(TEXT("Grass-only re-run resets both previously active competitors"), !Plot.V.Fields[0].B.Num() && !Plot.V.Fields[1].B.Num() && Plot.V.Fields[2].B.Num()==N);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24GroundCompetition, "OasisEcology.V24.Ground.Community.AsymmetricCompetition", OasisV24GroundTests::Flags)
bool FOasisV24GroundCompetition::RunTest(const FString& Parameters)
{
    using namespace OasisV24GroundTests;
    FPlot Plot; Plot.Add(TEXT("Reeds")); Plot.Settings.bGrassOnly=false; Plot.Settings.MaxIterations=1;
    // Only reeds change the competitive pressure on grass; reeds do not respond to grass.
    for(auto& P: Plot.P) { P.V24.Competition=FVector::ZeroVector; P.V24.SelfInhibition=0.f; P.V24.SeedPerHa=3500.f; }
    Plot.Run(); const auto Grass=Plot.V.Fields[0].B, Reeds=Plot.V.Fields[1].B;
    TestTrue(TEXT("Pressure zero when all inhibition weights are zero"), Mass(Plot.V.Fields[0].R)==0.);
    Plot.P[0].V24.Competition.X=1.75f; Plot.Run();
    TestTrue(TEXT("Named donor column suppresses the recipient only"), Mass(Plot.V.Fields[0].R)>0. && Mass(Plot.V.Fields[0].B)<Mass(Grass) && Plot.V.Fields[1].B==Reeds);
    return true;
}

#endif
