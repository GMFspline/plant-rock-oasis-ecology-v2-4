#include "OasisV24.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "OasisEcologyCache.h"
#include "Misc/AutomationTest.h"

namespace OasisV24FieldTests
{
    constexpr uint32 Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter;

    bool Close(float A,float B) { return FMath::IsNearlyEqual(A,B,1.e-5f); }

    struct FFixture
    {
        FOasisEcologyCache C;
        TArray<FOasisSpeciesProfile> P;
        FOasisV24Settings Settings;
        FOasisV24Result V;
        FFixture(int32 W=5, int32 H=3)
        {
            auto& T=C.Terrain; auto& E=C.Environment; const int32 N=W*H;
            T.Width=W; T.Height=H; T.CellSize=100.f; T.WorldOrigin=FVector(10.f,-30.f,0.f);
            T.ValidMask.Init(1,N); T.WaterMask.Init(0,N); T.SlopeMap.Init(0.f,N);
            T.HeightMap.Init(0.f,N); T.NormalMap.Init(FVector::UpVector,N);
            E.Moisture.Init(.5f,N); E.GroundwaterPotential.Init(.5f,N); E.Salinity.Init(.5f,N);
            E.Flooding.Init(.1f,N); E.WaterDistance.Init(200.f,N);
            Settings.SimSpacing=50.f; P.SetNum(1);
            auto& A=P[0].V24;
            A.MoistureWeight=A.GroundwaterWeight=A.SalinityWeight=A.InfluenceWeight=A.SlopeWeight=0.f;
            A.DistanceWeight=A.FloodWeight=A.FlowWeight=A.HabitatWeight=0.f;
        }
        bool Build() { return OasisV24::BuildFields(C,P,Settings,V); }
        bool BuildChecked(FAutomationTestBase& Test, const TCHAR* Label)
        {
            const bool bBuilt = Build(); Test.TestTrue(Label,bBuilt); return bBuilt;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24FieldInterpolation, "OasisEcology.V24.Fields.InterpolationAndCapacity", OasisV24FieldTests::Flags)
bool FOasisV24FieldInterpolation::RunTest(const FString&)
{
    OasisV24FieldTests::FFixture X;
    auto& P=X.P[0]; P.V24.KMax=.8f; P.V24.Gamma=2.f; P.V24.MoistureWeight=1.f;
    auto* Curve=P.V23.MoistureResponse.GetRichCurve(); Curve->AddKey(0.f,0.f); Curve->AddKey(1.f,1.f);
    auto& T=X.C.Terrain;
    X.C.Habitat.Moisture.SetNum(T.Width*T.Height);
    for (int32 I=0; I<X.C.Habitat.Moisture.Num(); ++I) X.C.Habitat.Moisture[I] = float(I%T.Width)/(T.Width-1);
    if (!X.BuildChecked(*this,TEXT("Build independent half-spacing grid"))) return false;
    TestEqual(TEXT("Simulation width"),X.V.W,8); TestEqual(TEXT("Simulation height"),X.V.H,4);
    TestTrue(TEXT("World coordinate is centred inside cell"),X.V.Position(0).Equals(FVector2D(35.f,-5.f)));
    const int32 I=X.V.Index(X.V.Position(1)); TestEqual(TEXT("Position/index round trip"),I,1);
    if (I!=1) return false;
    const float Expected=.1875f;
    TestTrue(TEXT("Interpolate source before evaluating species response"),OasisV24FieldTests::Close(X.V.Fields[0].S[I],Expected));
    TestTrue(TEXT("K = KMax * S ^ Gamma, not density times cell area"), OasisV24FieldTests::Close(X.V.Fields[0].K[I],.8f*Expected*Expected));
    const auto PreviousK=X.V.Fields[0].K;
    TestTrue(TEXT("Stateless rebuild"),X.Build() && X.V.Fields[0].K==PreviousK);
    X.Settings.MaxCells=4;
    if (!X.BuildChecked(*this,TEXT("Coarsen at explicit cell budget"))) return false;
    TestTrue(TEXT("Budget applies to grid dimensions"),X.V.W*X.V.H<=4 && X.V.Step>50.f);
    X.C.Environment.Flooding.Pop();
    TestTrue(TEXT("Malformed required input clears old result and fails"),!X.Build() && X.V.Fields.Num()==0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24FieldAggregation, "OasisEcology.V24.Fields.WeightedAndMinimum", OasisV24FieldTests::Flags)
bool FOasisV24FieldAggregation::RunTest(const FString&)
{
    OasisV24FieldTests::FFixture X; auto& P=X.P[0]; P.V24.MoistureWeight=1.f; P.V24.SalinityWeight=3.f;
    P.V23.MoistureResponse.GetRichCurve()->AddKey(0.f,.25f); P.V23.SalinityResponse.GetRichCurve()->AddKey(0.f,.81f);
    P.V23.GroundwaterResponse.GetRichCurve()->AddKey(0.f,0.f);
    if (!X.BuildChecked(*this,TEXT("Build weighted profile"))) return false;
    TestTrue(TEXT("Relative weights give normalized exponents"), OasisV24FieldTests::Close(X.V.Fields[0].S[0],FMath::Pow(.25f,.25f)*FMath::Pow(.81f,.75f)));
    X.Settings.bMinimum=true;
    if (!X.BuildChecked(*this,TEXT("Build minimum profile"))) return false;
    TestTrue(TEXT("Zero-weight groundwater is ignored even in minimum mode"),OasisV24FieldTests::Close(X.V.Fields[0].S[0],.25f));
    P.V24.GroundwaterWeight=.5f; X.Settings.bMinimum=false;
    TestTrue(TEXT("A true zero response cannot produce positive carrying capacity"),X.Build() && X.V.Fields[0].K[0]==0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24FieldSafety, "OasisEcology.V24.Fields.LandAndSpeciesGates", OasisV24FieldTests::Flags)
bool FOasisV24FieldSafety::RunTest(const FString&)
{
    OasisV24FieldTests::FFixture X(12,3); X.Settings.SimSpacing=100.f;
    auto& T=X.C.Terrain; auto& E=X.C.Environment;
    FOasisWaterShape Shape; const FVector Center=T.WorldOrigin+FVector(450.f,50.f,0.f);
    Shape.Radius=15.f; Shape.Points.Add(Center); Shape.Bounds=FBox(Center-FVector(15.f),Center+FVector(15.f)); E.WaterShapes.Add(Shape);
    for (int32 Y=0;Y<T.Height;++Y)
    {
        T.ValidMask[Y*T.Width+1]=0; T.WaterMask[Y*T.Width+3]=1;
        T.SlopeMap[Y*T.Width+6]=T.SlopeMap[Y*T.Width+7]=60.f;
        E.Flooding[Y*T.Width+8]=E.Flooding[Y*T.Width+9]=1.f;
    }
    if (!X.BuildChecked(*this,TEXT("Build masked grid"))) return false;
    const auto& K=X.V.Fields[0].K;
    TestTrue(TEXT("Missing terrain has no K"),!X.V.Land[0] && K[0]==0.f);
    TestTrue(TEXT("Nearest water mask has no K"),!X.V.Land[2] && K[2]==0.f);
    TestTrue(TEXT("Sub-grid permanent spline is excluded even without any wet vertices"),!X.V.Land[4] && K[4]==0.f);
    TestTrue(TEXT("Steep land remains land but cannot support this species"),X.V.Land[6] && K[6]==0.f);
    TestTrue(TEXT("Flooded land cannot support intolerant species"),X.V.Land[8] && K[8]==0.f);
    TestTrue(TEXT("Safe land unchanged"),X.V.Land[10] && K[10]>0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24FieldHydrology, "OasisEcology.V24.Fields.TerrainRoutesAndContinuousHabitat", OasisV24FieldTests::Flags)
bool FOasisV24FieldHydrology::RunTest(const FString&)
{
    OasisV24FieldTests::FFixture X; auto& P=X.P[0];
    P.bRequireWaterSource=true; P.V24.EffectiveDistanceBlend=1.f; P.V24.DistanceWeight=1.f;
    P.V23.WaterDistanceResponse.GetRichCurve()->AddKey(0.f,1.f); P.V23.WaterDistanceResponse.GetRichCurve()->AddKey(1000.f,0.f);
    auto& Route=X.C.Influence.EffectiveWaterDistance; Route.Init(800.f,X.C.Terrain.ValidMask.Num());
    if (!X.BuildChecked(*this,TEXT("Route available"))) return false;
    TestTrue(TEXT("More expensive ridge route used even when the shore is close"),OasisV24FieldTests::Close(X.V.Fields[0].S[0],.2f));
    Route[0]=-1.f;
    TestTrue(TEXT("Negative Dijkstra sentinel is not reachable by mixing neighbours"),X.Build() && X.V.Fields[0].K[0]==0.f);
    Route[0]=800.f; X.C.Environment.WaterDistance[0]=-1.f;
    TestTrue(TEXT("Water-source requirement rejects missing physical water"),X.Build() && X.V.Fields[0].K[0]==0.f);
    P.bRequireWaterSource=false; P.V24.DistanceWeight=0.f; P.V24.HabitatWeight=2.f;
    P.HabitatPreferences=FOasisHabitatPreferences(1.f,0.f,0.f,0.f,0.f);
    X.C.Habitat.Cells.SetNum(X.C.Terrain.ValidMask.Num());
    for (auto& Cell : X.C.Habitat.Cells) { Cell.Primary=EOasisHabitat::OasisCore; Cell.Weights[0]=.4f; Cell.Weights[2]=.6f; }
    TestTrue(TEXT("Use mixed habitat rather than the primary class"),X.Build() && OasisV24FieldTests::Close(X.V.Fields[0].S[0],.4f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV24FieldDefaultNiches, "OasisEcology.V24.Fields.FiveDefaultNichesAndBounds", OasisV24FieldTests::Flags)
bool FOasisV24FieldDefaultNiches::RunTest(const FString&)
{
    OasisV24FieldTests::FFixture X(10,3);
    MakeDefaultOasisSpecies(X.P);
    TestEqual(TEXT("Use all production profiles"),X.P.Num(),5);
    if (X.P.Num()!=5) return false;
    const int32 N=X.C.Terrain.ValidMask.Num();
    auto& E=X.C.Environment; auto& H=X.C.Habitat; auto& A=X.C.Influence;
    H.Cells.SetNum(N); A.EffectiveWaterDistance.SetNum(N); A.OasisInfluence.SetNum(N);
    struct FZone { float Moisture,Salt,Ground,Flood,Shore,Influence; EOasisHabitat Habitat; };
    // Each pair of terrain columns is homogeneous; separating cells contain real interpolated transitions.
    const FZone Zones[] = {
        {.81f,.28f,.84f,.65f,90.f,.93f,EOasisHabitat::Wetland},
        {.55f,.40f,.61f,.20f,5000.f,.76f,EOasisHabitat::MoistTransition},
        {.56f,.24f,.66f,.08f,1500.f,.96f,EOasisHabitat::OasisCore},
        {.37f,.78f,.52f,.18f,4200.f,.65f,EOasisHabitat::SalineTransition},
        {.09f,.24f,.11f,.01f,15000.f,.08f,EOasisHabitat::AridFringe}};
    for (int32 I=0; I<N; ++I)
    {
        const FZone& Z=Zones[(I%X.C.Terrain.Width)/2];
        E.Moisture[I]=Z.Moisture; E.Salinity[I]=Z.Salt; E.GroundwaterPotential[I]=Z.Ground; E.Flooding[I]=Z.Flood;
        E.WaterDistance[I]=Z.Shore; A.EffectiveWaterDistance[I]=1.1f*Z.Shore; A.OasisInfluence[I]=Z.Influence;
        H.Cells[I].Primary=Z.Habitat; H.Cells[I].Weights[int32(Z.Habitat)]=1.f;
    }
    for (int32 Mode=0; Mode<2; ++Mode)
    {
        X.Settings.bMinimum=Mode==1;
        if (!X.BuildChecked(*this,TEXT("Build five default species in contrasting habitats"))) return false;
        int32 At[5];
        for (int32 Z=0; Z<5; ++Z) At[Z]=X.V.Index(FVector2D(X.C.Terrain.WorldOrigin)+FVector2D(50.f+200.f*Z,50.f));
        for (int32 S=0; S<5; ++S)
        {
            const auto& F=X.V.Fields[S]; bool Bounds=true;
            for (int32 I=0; I<F.S.Num(); ++I)
                Bounds &= FMath::IsFinite(F.S[I]) && FMath::IsFinite(F.K[I]) && F.S[I]>=0.f && F.S[I]<=1.f
                    && F.K[I]>=0.f && F.K[I]<=X.P[S].V24.KMax && OasisV24FieldTests::Close(F.K[I],X.P[S].V24.KMax*FMath::Pow(F.S[I],X.P[S].V24.Gamma));
            TestTrue(FString::Printf(TEXT("%s %s: all suitability and capacity cells within physical bounds"),*X.P[S].SpeciesName.ToString(),Mode?TEXT("min"):TEXT("geometric")),Bounds);
        }
        const auto* F=X.V.Fields.GetData();
        TestTrue(TEXT("Date palms prefer groundwater-fed core to arid fringe"),F[0].K[At[2]]>F[0].K[At[4]]);
        TestTrue(TEXT("Tamarisk prefers moist transition to arid fringe"),F[1].K[At[1]]>F[1].K[At[4]]);
        TestTrue(TEXT("Reeds favour the wet shore rather than distant moist transition"),F[2].K[At[0]]>F[2].K[At[1]]);
        TestTrue(TEXT("Halophytes favour saline flat rather than low-salt core"),F[3].K[At[3]]>F[3].K[At[2]]);
        TestTrue(TEXT("Ground cover favours moist low-salt core to hypersaline and arid sites"),F[4].K[At[2]]>F[4].K[At[3]] && F[4].K[At[2]]>F[4].K[At[4]]);
    }
    for (int32 S=2; S<5; ++S) TestEqual(TEXT("Nonwoody projections keep the legacy circular footprint"),X.P[S].V24.CrownAspect,1.f);
    return true;
}
#endif
