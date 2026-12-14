#include "OasisPipeline.h"
#include "OasisDistribution.h"
#include "OasisEcologyActor.h"
#include "OasisHabitat.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    FOasisTerrainData MakeGrid(int32 W, int32 H, float Spacing)
    {
        FOasisTerrainData T;
        T.Width = W;
        T.Height = H;
        T.CellSize = Spacing;
        T.ValidMask.Init(1, W * H);
        T.HeightMap.Init(0.f, W * H);
        T.NormalMap.Init(FVector::UpVector, W * H);
        return T;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisTerrainTest, "OasisEcology.Terrain.PlaneAndSink", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisTerrainTest::RunTest(const FString& Parameters)
{
    FOasisTerrainData T = MakeGrid(7, 5, 100.f);
    for (int32 I = 0; I < T.HeightMap.Num(); ++I) T.HeightMap[I] = T.Position(I).X;
    OasisPipeline::DescribeTerrain(T);
    TestTrue(TEXT("Plane slope uses degrees"), FMath::IsNearlyEqual(T.SlopeMap[16], 45.f, .01f));
    TestTrue(TEXT("Normal points uphill along negative X"), T.NormalMap[16].Equals(FVector(-1.f, 0.f, 1.f).GetSafeNormal(), .001f));
    TestTrue(TEXT("Plane Laplacian is zero"), FMath::IsNearlyZero(T.CurvatureMap[16]));
    TestEqual(TEXT("D8 forwards to the steepest neighbor"), T.FlowDirection[16], 15);
    TestEqual(TEXT("D8 accumulates a full row at the outlet"), T.FlowAccumulationMap[14], 7.f);
    T.HeightMap.Init(100.f, 35);
    T.HeightMap[17] = 0.f;
    OasisPipeline::DescribeTerrain(T);
    TestEqual(TEXT("Sink has no outgoing edge"), T.FlowDirection[17], INDEX_NONE);
    TestTrue(TEXT("Enclosed low point is retained"), T.ClosedSinkMask[17] == 1 && T.FlowAccumulationMap[17] == 9.f);
    for (float V : T.TWIMap) if (!FMath::IsFinite(V) || V < 0.f || V > 1.f) AddError(TEXT("Invalid normalized TWI"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisWaterTest, "OasisEcology.Environment.ShoreAndSalt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisWaterTest::RunTest(const FString& Parameters)
{
    FOasisWaterShape Lake;
    Lake.bClosed = true;
    Lake.Points = {FVector(0, 0, 40), FVector(1000, 0, 40), FVector(1000, 500, 40), FVector(0, 500, 40)};
    const FOasisShoreSample Inside = Lake.Query(FVector2D(500, 100));
    TestTrue(TEXT("Lake point lies inside"), Inside.bInside);
    TestEqual(TEXT("Lake distance is to shoreline, not center"), Inside.Distance, 100.f);
    TestTrue(TEXT("Shore tangent is parallel to edge"), FMath::Abs(Inside.Tangent.X) > .99f);
    FOasisWaterShape Canal;
    Canal.Radius = 100.f;
    Canal.Points = {FVector(0, 0, 20), FVector(1000, 0, 20)};
    TestEqual(TEXT("Canal edge distance accounts for full width"), Canal.Query(FVector2D(500, 160)).Distance, 60.f);
    TestTrue(TEXT("Canal end cap is included"), Canal.Query(FVector2D(1050, 0)).bInside);
    FOasisTerrainData T = MakeGrid(5, 5, 100.f);
    T.HeightMap[12] = -100.f;
    OasisPipeline::DescribeTerrain(T);
    FOasisEnvironmentField A, B;
    FOasisEnvironmentSettings S;
    OasisPipeline::BuildEnvironment(T, {}, S, A);
    FOasisSalinityPatch Patch;
    Patch.WorldCenter = T.Position(12);
    Patch.Radius = 50.f;
    Patch.Bias = .3f;
    S.SalinityPatches.Add(Patch);
    OasisPipeline::BuildEnvironment(T, {}, S, B);
    TestEqual(TEXT("Water distance without sources is unknown"), A.WaterDistance[12], -1.f);
    TestTrue(TEXT("Local salt bias changes salinity without changing moisture"), B.Salinity[12] > A.Salinity[12] && B.Moisture == A.Moisture);
    TestEqual(TEXT("Salt bias does not affect distant cells"), B.Salinity[0], A.Salinity[0]);
    TestTrue(TEXT("An enclosed depression can flood independently of moisture"), B.Flooding[12] > B.Flooding[0]);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisDistributionTest, "OasisEcology.Distribution.SeedSpacingAndWater", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisDistributionTest::RunTest(const FString& Parameters)
{
    FOasisTerrainData T = MakeGrid(41, 31, 150.f);
    OasisPipeline::DescribeTerrain(T);
    FOasisEnvironmentField E;
    OasisPipeline::BuildEnvironment(T, {}, FOasisEnvironmentSettings(), E);
    E.Moisture.Init(.55f, T.HeightMap.Num());
    E.GroundwaterPotential.Init(.55f, T.HeightMap.Num());
    E.Salinity.Init(.27f, T.HeightMap.Num());
    E.WaterDistance.Init(650.f, T.HeightMap.Num());
    E.Flooding.Init(.09f, T.HeightMap.Num());
    FOasisWaterShape Lake;
    Lake.Radius = 750.f;
    Lake.Points = {FVector(3000, 2250, 30)};
    Lake.Bounds = FBox(FVector(2250, 1500, -100), FVector(3750, 3000, 100));
    E.WaterShapes.Add(Lake);
    for (int32 I = 0; I < T.ValidMask.Num(); ++I)
        if (OasisPipeline::InPermanentWater(E, T.Position(I))) T.WaterMask[I] = 1;
    TArray<FOasisSpeciesProfile> Profiles;
    MakeDefaultOasisSpecies(Profiles);
    TestEqual(TEXT("Five built-in species"), Profiles.Num(), 5);
    if (Profiles.Num() != 5) return false;
    const FOasisSpeciesProfile& P = Profiles[0];
    FOasisSpeciesField A, B;
    OasisDistribution::BuildSuitability(T, E, P, A);
    TestEqual(TEXT("Ordinary trees reject permanent water"), A.Suitability[15 * T.Width + 20], 0.f);
    B = A;
    OasisDistribution::BuildDensity(T, E, P, 8317, A);
    OasisDistribution::BuildDensity(T, E, P, 8317, B);
    TestTrue(TEXT("Rebuilding density with the same seed is exact"), A.Density == B.Density);
    TArray<FOasisSamplePoint> First, Second;
    OasisDistribution::Sample(T, E, P, A, 8317, First);
    OasisDistribution::Sample(T, E, P, B, 8317, Second);
    TestTrue(TEXT("Profile yields enough test points"), First.Num() > 3);
    TestEqual(TEXT("Matching seed yields equal sample counts"), First.Num(), Second.Num());
    if (First.Num() != Second.Num()) return false;
    const FVector2D Range = P.GetValidatedSpacingRange();
    for (int32 I = 0; I < First.Num(); ++I)
    {
        TestTrue(TEXT("Identical ordered positions"), First[I].Position == Second[I].Position);
        TestFalse(TEXT("No continuous point inside the lake"), OasisPipeline::InPermanentWater(E, First[I].Position));
        for (int32 J = 0; J < I; ++J)
        {
            const float R = FMath::Lerp(Range.Y, Range.X, .5f * (First[I].Density + First[J].Density));
            if (FVector2D::Distance(First[I].Position, First[J].Position) + .01f < R)
            {
                AddError(TEXT("Poisson sample pair violates the variable radius condition"));
                return false;
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisHabitatTest, "OasisEcology.Habitat.FieldsWeightsAndRepeatability", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisHabitatTest::RunTest(const FString& Parameters)
{
    FOasisTerrainData T = MakeGrid(41, 31, 150.f);
    const int32 N = T.ValidMask.Num();
    const int32 Invalid = 5 * T.Width + 5, Water = 15 * T.Width + 20;
    T.ValidMask[Invalid] = 0;
    OasisPipeline::DescribeTerrain(T);
    FOasisEnvironmentField E;
    OasisPipeline::BuildEnvironment(T, {}, FOasisEnvironmentSettings(), E);
    E.Moisture.Init(.56f, N);
    E.GroundwaterPotential.Init(.62f, N);
    E.Salinity.Init(.24f, N);
    E.Flooding.Init(.08f, N);
    E.WaterDistance.Init(650.f, N);
    FOasisWaterShape Lake;
    Lake.Radius = 750.f;
    Lake.Points = {FVector(3000, 2250, 30)};
    Lake.Bounds = FBox(FVector(2250, 1500, -100), FVector(3750, 3000, 100));
    E.WaterShapes.Add(Lake);
    for (int32 I = 0; I < N; ++I) T.WaterMask[I] = OasisPipeline::InPermanentWater(E, T.Position(I));

    FOasisHabitatSettings Settings;
    TestFalse(TEXT("Classification is opt-in"), Settings.EnableHabitatClassification);
    Settings.EnableHabitatClassification = true;
    FOasisHabitatSettings Toggle = Settings;
    Toggle.bShowPrimaryHabitat = true;
    TestTrue(TEXT("Changing visualization does not invalidate generation"), Settings.MatchesGeneration(Toggle));
    Toggle.EnableHabitatClassification = false;
    TestFalse(TEXT("Changing classification invalidates the stage cache"), Settings.MatchesGeneration(Toggle));
    Toggle = Settings;
    Toggle.WetlandThreshold += .01f;
    TestFalse(TEXT("Changing a threshold invalidates the stage cache"), Settings.MatchesGeneration(Toggle));
    FOasisHabitatData H, Repeated;
    OasisHabitat::Build(T, E, Settings, H);
    OasisHabitat::Build(T, E, Settings, Repeated);
    TestEqual(TEXT("One habitat result per terrain cell"), H.Cells.Num(), N);
    if (H.Cells.Num() != N || Repeated.Cells.Num() != N) return false;
    TestTrue(TEXT("Field calculations repeat exactly"), H.Moisture == Repeated.Moisture && H.Salinity == Repeated.Salinity && H.Groundwater == Repeated.Groundwater);
    const auto InRange = [](float V) { return FMath::IsFinite(V) && V >= 0.f && V <= 1.f; };
    for (int32 I = 0; I < N; ++I)
    {
        if (!InRange(H.Moisture[I]) || !InRange(H.Salinity[I]) || !InRange(H.Groundwater[I]))
        { AddError(TEXT("Non-finite or out-of-range environment field")); return false; }
        float Sum = 0.f;
        int32 Best = 0;
        const FOasisHabitatCell& C = H.Cells[I];
        for (int32 K = 0; K < OasisHabitatCount; ++K)
        {
            if (!InRange(C.Weights[K]) || C.Weights[K] != Repeated.Cells[I].Weights[K])
            { AddError(TEXT("Habitat weights are invalid or non-repeatable")); return false; }
            Sum += C.Weights[K];
            if (C.Weights[K] > C.Weights[Best]) Best = K;
        }
        const bool bLand = T.ValidMask[I] && !T.WaterMask[I];
        if (!FMath::IsNearlyEqual(Sum, bLand ? 1.f : 0.f, KINDA_SMALL_NUMBER)
            || C.Primary != (bLand ? static_cast<EOasisHabitat>(Best) : EOasisHabitat::None))
        {
            AddError(FString::Printf(TEXT("Cell %d: weight sum %.9f; dominant %d (highest index %d); land %d"),
                I, Sum, int32(C.Primary), Best, int32(bLand)));
            return false;
        }
    }

    FOasisHabitatSettings Fallback = Settings;
    Fallback.EnableMoistureField = false;
    Fallback.EnableGroundwaterField = false;
    Fallback.SalinityInfluence = 0.f;
    FOasisHabitatData LegacyFields;
    OasisHabitat::Build(T, E, Fallback, LegacyFields);
    TestEqual(TEXT("Disabled moisture falls back to legacy"), LegacyFields.Moisture[0], E.Moisture[0]);
    TestEqual(TEXT("Disabled groundwater falls back to legacy"), LegacyFields.Groundwater[0], E.GroundwaterPotential[0]);
    TestEqual(TEXT("Zero salinity influence falls back to legacy"), LegacyFields.Salinity[0], E.Salinity[0]);

    TArray<FOasisSpeciesProfile> Profiles;
    MakeDefaultOasisSpecies(Profiles);
    TestTrue(TEXT("Default palm prefers core to wetland"), Profiles[0].HabitatPreferences.OasisCore > Profiles[0].HabitatPreferences.Wetland);
    TestTrue(TEXT("Default reeds prefer wetland to arid"), Profiles[2].HabitatPreferences.Wetland > Profiles[2].HabitatPreferences.AridFringe);
    FOasisHabitatCell Wet, Arid, Mixed;
    Wet.Weights[0] = 1.f;
    Arid.Weights[4] = 1.f;
    Mixed.Weights[0] = .25f;
    Mixed.Weights[4] = .75f;
    const FOasisHabitatPreferences Custom(.2f, .3f, .4f, .5f, .8f);
    TestEqual(TEXT("Pure wetland uses configured wetland preference"), OasisHabitat::Modifier(Wet, Custom), .2f);
    TestEqual(TEXT("Pure arid fringe uses configured arid preference"), OasisHabitat::Modifier(Arid, Custom), .8f);
    TestEqual(TEXT("Transition uses a weighted species preference"), OasisHabitat::Modifier(Mixed, Custom), .65f);

    for (int32 Species : {0, 4})
    {
        FOasisSpeciesProfile Profile = Profiles[Species];
        Profile.MaxInstances = 256;
        FOasisSpeciesField Old, A, B;
        OasisDistribution::BuildSuitability(T, E, Profile, Old);
        OasisDistribution::BuildSuitability(T, E, Profile, A, &H);
        OasisDistribution::BuildSuitability(T, E, Profile, B, &Repeated);
        TestEqual(TEXT("Permanent water produces no suitability"), A.Suitability[Water], 0.f);
        TestEqual(TEXT("Invalid terrain produces no suitability"), A.Suitability[Invalid], 0.f);
        TestTrue(TEXT("Habitat multiplies legacy suitability once"), Old.Suitability[0] > 0.f && FMath::IsNearlyEqual(A.Suitability[0],
            Old.Suitability[0] * OasisHabitat::Modifier(H.Cells[0], Profile.HabitatPreferences)));
        OasisDistribution::BuildDensity(T, E, Profile, 8412, A);
        OasisDistribution::BuildDensity(T, E, Profile, 8412, B);
        TestTrue(TEXT("Fixed seed yields identical density"), A.Density == B.Density);
        TArray<FOasisSamplePoint> First, Second;
        OasisDistribution::Sample(T, E, Profile, A, 8412, First);
        OasisDistribution::Sample(T, E, Profile, B, 8412, Second);
        TestTrue(TEXT("Sampling checks non-empty outputs"), First.Num() > 3);
        TestEqual(TEXT("Fixed seed yields equal sample counts"), First.Num(), Second.Num());
        if (First.Num() != Second.Num()) return false;
        for (int32 I = 0; I < First.Num(); ++I)
        {
            const FOasisSamplePoint& APoint = First[I];
            const FOasisSamplePoint& BPoint = Second[I];
            if (APoint.Position != BPoint.Position || APoint.ClusterId != BPoint.ClusterId || APoint.Density != BPoint.Density
                || APoint.Suitability != BPoint.Suitability || T.NearestIndex(APoint.Position) == INDEX_NONE
                || OasisPipeline::InPermanentWater(E, APoint.Position))
            { AddError(TEXT("Non-repeatable sample or sample on water/invalid terrain")); return false; }
        }
    }
    return true;
}
#endif
