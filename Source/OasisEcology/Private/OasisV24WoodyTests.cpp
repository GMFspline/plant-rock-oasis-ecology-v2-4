#include "OasisV24.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "OasisEcologyCache.h"
#include "OasisPipeline.h"
#include "Misc/AutomationTest.h"

namespace OasisV24PlacementTests
{
    constexpr uint32 Flags=EAutomationTestFlags::EditorContext|EAutomationTestFlags::CommandletContext|EAutomationTestFlags::EngineFilter;
    struct FSite
    {
        FOasisEcologyCache C; FOasisV24Result V; FOasisV24Settings Settings; TArray<FOasisSpeciesProfile> P;
        FSite(int32 W, int32 H)
        {
            MakeDefaultOasisSpecies(P); V.W=W; V.H=H; V.Step=100.f;
            V.Origin=FVector2D(-12000.f,4710.f);
            auto& T=C.Terrain; T.WorldOrigin=FVector(V.Origin,0.f); T.Width=W+1; T.Height=H+1; T.CellSize=V.Step;
            const int32 M=T.Width*T.Height; T.ValidMask.Init(1,M); T.WaterMask.Init(0,M); T.HeightMap.Init(0.f,M);
            T.SlopeMap.Init(0.f,M); T.NormalMap.Init(FVector::UpVector,M); C.Environment.GroundwaterPotential.Init(.7f,M);
            T.FlowDirection.Init(INDEX_NONE,M); T.FlowAccumulationMap.Init(12.f,M); C.Environment.Flooding.Init(0.f,M);
            for (int32 I=0; I<M; ++I) T.FlowDirection[I]=(I%T.Width<T.Width-1)?I+1:I-1;
            C.Environment.WaterDistance.Init(300.f,M); C.Environment.ShoreTangent.Init(FVector2D(1,0),M); C.Influence.Connectivity.Init(.8f,M);
            V.Land.Init(1,W*H); V.TerrainIndex.SetNum(W*H); V.Fields.SetNum(P.Num());
            for (int32 I=0; I<V.Land.Num(); ++I) V.TerrainIndex[I]=T.NearestIndex(V.Position(I));
            for (int32 S=0; S<P.Num(); ++S)
            {
                auto& F=V.Fields[S]; F.S.Init(1.f,W*H); F.K.Init(1.f,W*H); F.B.Init(1.f,W*H);
                P[S].MaxInstances=0; // A legacy quota cannot supply the new population target.
                P[S].V24.SpacingCm=48.f; P[S].V24.IndividualsPerHa=400.f;
                P[S].V24.ParentsPerHa=90.f; P[S].V24.OffspringMean=6.f; P[S].V24.AlongCm=530.f;
                P[S].V24.AcrossCm=95.f; P[S].V24.OutlierFraction=.16f; P[S].V24.GroundDensityM2=.65f;
            }
            Settings.Mode=EOasisV24Mode::Full; Settings.PatchThreshold=.2f;
        }
        void Water(int32 I,float Radius)
        {
            FOasisWaterShape Shape; const FVector Center(V.Position(I),0.f); Shape.Points.Add(Center); Shape.Radius=Radius;
            Shape.Bounds=FBox(Center-FVector(Radius),Center+FVector(Radius)); C.Environment.WaterShapes.Add(Shape);
        }
        bool Valid(int32 S) const
        {
            const auto& Set=C.Points[S];
            for (int32 I=0; I<Set.Num(); ++I)
            {
                const auto& A=Set[I]; const int32 Cell=V.Index(A.Position), J=C.Terrain.NearestIndex(A.Position);
                float Z; FVector Normal;
                if (!V.Land.IsValidIndex(Cell) || !V.Land[Cell] || J==INDEX_NONE || C.Terrain.WaterMask[J] || V.Fields[S].K[Cell]<=0.f
                    || C.Terrain.Sample(C.Environment.Flooding,A.Position)>OasisDistribution::Private::FloodLimit(P[S])
                    || !C.Terrain.Surface(A.Position,Z,Normal) || OasisPipeline::InPermanentWater(C.Environment,A.Position)) return false;
                for (int32 K=0; K<I; ++K)
                    if (FVector2D::DistSquared(Set[K].Position,A.Position)<FMath::Square(P[S].V24.SpacingCm)) return false;
            }
            const auto& F=V.Fields[S];
            return F.Attempts==Set.Num()+F.SpacingRejected+F.LandRejected+F.HabitatRejected && F.ParentAttempts==F.Centers.Num()+F.ParentLandRejected;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24ThomasTest,"OasisEcology.V24.Woody.Thomas",OasisV24PlacementTests::Flags)
bool FOasisV24ThomasTest::RunTest(const FString&)
{
    using namespace OasisV24PlacementTests;
    FSite T(80,120); T.Water(57*T.V.W+41,910.f);
    for (int32 Y=48;Y<59;++Y) for (int32 X=49;X<56;++X) T.C.Environment.Flooding[Y*T.C.Terrain.Width+X]=.97f;
    T.C.Terrain.ValidMask[71*T.C.Terrain.Width+30]=0; T.C.Terrain.WaterMask[14*T.C.Terrain.Width+23]=1;
    for (int32 I=0; I<T.V.Land.Num(); ++I) if (I%T.V.W<15) T.V.Fields[0].K[I]=0.f;
    OasisV24::Woody(T.C,T.P,T.Settings,8412,T.V);
    TestTrue(TEXT("Palm and shrub sample only valid terrain and respect individual same-species clearance and accounting"),T.Valid(0)&&T.Valid(1));
    const auto& F=T.V.Fields[0]; const auto Saved=T.C.Points[0]; const auto Parents=F.Centers;
    int32 Solo=0, Young=0, Old=0, Linked=0, InvalidLinks=0; double XX=0., YY=0.;
    for (const auto& A : Saved)
    {
        Young+=A.V24Scale.X<.9f; Old+=A.V24Scale.X>1.1f;
        if (A.ClusterId==INDEX_NONE) { ++Solo; continue; }
        if (!F.Centers.IsValidIndex(A.ClusterId)) { ++InvalidLinks; continue; }
        const FVector2D D=A.Position-F.Centers[A.ClusterId]; XX+=D.X*D.X; YY+=D.Y*D.Y; ++Linked;
    }
    TestTrue(TEXT("Inhomogeneous parents and labelled Gaussian offspring coexist with a background outlier process"),Parents.Num()>10 && Solo>0 && Linked>60 && InvalidLinks==0);
    TestTrue(TEXT("Elongated offspring kernel follows the D8 corridor; actual cohorts differ in scale"),XX>4.*YY && Young>0 && Old>0);
    bool ExactShade=true; int32 Lit=0;
    for (int32 I=0; I<T.V.Land.Num() && ExactShade; ++I)
    {
        bool Expected=false;
        for (int32 S=0; S<2 && !Expected; ++S) for (const auto& A:T.C.Points[S])
        {
            float Sin,Cos; FMath::SinCos(&Sin,&Cos,A.V24Yaw); const FVector2D D=T.V.Position(I)-A.Position;
            const float U=(Cos*D.X+Sin*D.Y)/(T.P[S].V23.ProjectionRadius*A.V24Scale.X);
            const float W=(-Sin*D.X+Cos*D.Y)/(T.P[S].V23.ProjectionRadius*A.V24Scale.Y*T.P[S].V24.CrownAspect);
            if (U*U+W*W<1.f) { Expected=true; break; }
        }
        ExactShade=(Expected==(T.V.Shade[I]>0.f)); Lit+=Expected;
    }
    TestTrue(TEXT("Shade equals union of rotated, per-individual ellipses (transposed grid)"),ExactShade && Lit>0 && Lit<T.V.Land.Num());
    OasisV24::Woody(T.C,T.P,T.Settings,8412,T.V);
    bool Same=Saved.Num()==T.C.Points[0].Num() && Parents==T.V.Fields[0].Centers;
    for (int32 I=0; Same && I<Saved.Num(); ++I) { const auto& B=T.C.Points[0][I]; Same=Saved[I].Position==B.Position && Saved[I].V24Scale==B.V24Scale && Saved[I].V24Yaw==B.V24Yaw && Saved[I].ClusterId==B.ClusterId; }
    TestTrue(TEXT("Same seed reproduces parent, individual and crown attributes"),Same);
    T.C.Terrain.FlowAccumulationMap.Init(1.f,T.C.Terrain.ValidMask.Num()); // the remaining water shape is a lake, not a channel
    T.V.Fields[0].K.Init(.68f,T.V.Land.Num()); T.P[0].V24.OutlierFraction=0.f;
    double IsotropicX=0., IsotropicY=0.; int32 Trials=0, Losses=0;
    for (int32 Trial=0; Trial<4; ++Trial)
    {
        OasisV24::Woody(T.C,T.P,T.Settings,51+Trial,T.V); Losses+=T.V.Fields[0].HabitatRejected;
        for (const auto& A:T.C.Points[0]) if (T.V.Fields[0].Centers.IsValidIndex(A.ClusterId))
        {
            const FVector2D D=A.Position-T.V.Fields[0].Centers[A.ClusterId]; IsotropicX+=D.X*D.X; IsotropicY+=D.Y*D.Y; ++Trials;
        }
    }
    TestTrue(TEXT("Lake-only sites without a reliable D8 corridor use isotropic offsets, and subunit K actually thins recruits"),Trials>150 && Losses>0 && IsotropicX>.55*IsotropicY && IsotropicX<1.8*IsotropicY);
    const float Individuals=T.P[0].V24.IndividualsPerHa; T.P[0].V24.IndividualsPerHa=0.f;
    OasisV24::Woody(T.C,T.P,T.Settings,51,T.V);
    TestTrue(TEXT("Zero potential individual intensity disables clustered as well as background recruits"),T.C.Points[0].Num()==0 && T.V.Fields[0].Target==0);
    T.P[0].V24.IndividualsPerHa=Individuals;
    T.Settings.Mode=EOasisV24Mode::Fields; T.Settings.MaxInstancesPerSpecies=29;
    OasisV24::Woody(T.C,T.P,T.Settings,8412,T.V);
    bool Static=true; for (const auto& A:T.C.Points[0]) Static&=A.ClusterId==INDEX_NONE;
    TestTrue(TEXT("Fields-only uses integrated individual intensity; cap is a ceiling and never creates parents"),Static && T.V.Fields[0].Centers.Num()==0 && T.C.Points[0].Num()==29 && T.V.Fields[0].Truncated==T.V.Fields[0].Target-29);
    T.Settings.MaxInstancesPerSpecies=2000; T.P[0].V24.AgeWeights=FVector(1,0,1); T.P[0].V24.AgeHabitatBias=1.f;
    T.P[0].V24.AxisVariation=FVector(.35f,.45f,.25f);
    for (int32 I=0; I<T.V.Land.Num(); ++I) { T.V.Fields[0].K[I]=(I%T.V.W<T.V.W/2) ? .25f : 1.f; T.V.Fields[0].S[I]=(I%T.V.W<T.V.W/2) ? .05f : 1.f; }
    OasisV24::Woody(T.C,T.P,T.Settings,419,T.V);
    double Sums[2]={0.,0.}; int32 N[2]={0,0}; bool DifferentAxes=false;
    for (const auto& A:T.C.Points[0])
    {
        const int32 Half=(T.V.Index(A.Position)%T.V.W>=T.V.W/2); Sums[Half]+=A.V24Scale.Z; ++N[Half];
        DifferentAxes|=A.V24Scale.X!=A.V24Scale.Y && A.V24Scale.X!=A.V24Scale.Z;
    }
    TestTrue(TEXT("Higher habitat quality favors mature cohorts; crown width and stem height vary independently"),N[0]>10 && N[1]>50 && Sums[1]/N[1]>Sums[0]/N[0]+.12 && DifferentAxes);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24PatchPlaceTest,"OasisEcology.V24.Placement.PatchesAndCap",OasisV24PlacementTests::Flags)
bool FOasisV24PatchPlaceTest::RunTest(const FString&)
{
    using namespace OasisV24PlacementTests;
    FSite T(30,18); T.Settings.MaxInstancesPerSpecies=64;
    for (int32 S=2; S<5; ++S)
        for (int32 I=0; I<T.V.Land.Num(); ++I) T.V.Fields[S].B[I]=(I%30<7 || I%30>=23) ? .8f : .01f;
    T.Water(9*30+4,170.f); T.C.Terrain.ValidMask[6*31+26]=0;
    OasisV24::PlaceGround(T.C,T.P,T.Settings,8412,T.V);
    int32 Totals[2]={0,0}; bool OK=true;
    for (int32 S=2; S<5; ++S)
    {
        const auto& F=T.V.Fields[S]; OK &= T.Valid(S) && F.GroundPatches==2 && F.Target>=130 && F.Target<=132 && F.Truncated==F.Target-64 && T.C.Points[S].Num()==64;
        for (const auto& A:T.C.Points[S])
        {
            const int32 X=T.V.Index(A.Position)%30, Group=X<7 ? 0 : 1;
            OK &= (X<7 || X>=23) && A.ClusterId==Group; ++Totals[Group];
        }
    }
    TestTrue(TEXT("Capped global samples from B reach both disconnected components and retain component IDs, exact land and metric clearance"),OK && Totals[0]>30 && Totals[1]>30);
    T.Settings.Mode=EOasisV24Mode::Fields; T.Settings.bGrassOnly=true;
    OasisV24::Woody(T.C,T.P,T.Settings,8412,T.V); OasisV24::PlaceGround(T.C,T.P,T.Settings,8412,T.V);
    bool Alone=true; for (int32 S=0; S<4; ++S) Alone &= T.C.Points[S].Num()==0;
    for (float Shade:T.V.Shade) Alone &= Shade==0.f;
    TestTrue(TEXT("Independent grass-only run has no other layer; static B is K, not a simulated trajectory"),Alone && T.V.Fields[4].B==T.V.Fields[4].K && T.V.Fields[4].GroundPatches==1 && T.V.Iterations==0);
    // Single tiny patch: three species still coexist beneath trees; only same-species spacing blocks proposals.
    T.Settings.bGrassOnly=false; T.Settings.Mode=EOasisV24Mode::Ground;
    for (int32 S=2; S<5; ++S)
    {
        T.V.Fields[S].B.Init(0.f,T.V.Land.Num()); T.V.Fields[S].B[11]=1.f;
        T.P[S].V24.GroundDensityM2=8.f; T.P[S].V24.SpacingCm=300.f;
    }
    T.V.Shade.Init(1.f,T.V.Land.Num()); OasisV24::PlaceGround(T.C,T.P,T.Settings,8412,T.V);
    TestTrue(TEXT("Shared cell and dense shade impose no cross-layer exclusion at placement"),T.C.Points[2].Num()==1 && T.C.Points[3].Num()==1 && T.C.Points[4].Num()==1 && T.Valid(2) && T.V.Fields[2].SpacingRejected>0);
    return true;
}
#endif
