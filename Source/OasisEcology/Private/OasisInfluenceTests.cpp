#include "OasisInfluence.h"
#include "OasisEnvironmentField.h"
#include "OasisHabitat.h"
#include "OasisTerrainData.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    FOasisTerrainData InfluenceGrid(int32 W, int32 H, float Spacing)
    {
        FOasisTerrainData T;
        T.Width = W;
        T.Height = H;
        T.CellSize = Spacing;
        T.ValidMask.Init(1, W * H);
        T.HeightMap.Init(0.f, W * H);
        return T;
    }

    FOasisWaterShape InfluencePool(float X, float Y, float Radius)
    {
        FOasisWaterShape S;
        S.Points.Add(FVector(X, Y, 0.f));
        S.Radius = Radius;
        return S;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisInfluenceTest, "OasisEcology.Influence.MultiscaleAndRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisInfluenceTest::RunTest(const FString& Parameters)
{
    FOasisTerrainData T = InfluenceGrid(127, 17, 400.f); // 504 m across
    const auto Cell = [&](int32 X) { return 8 * T.Width + X; };
    const int32 N = T.ValidMask.Num();
    const int32 Invalid = 0;
    T.ValidMask[Invalid] = 0;
    FOasisEnvironmentField E;
    E.WaterShapes.Add(InfluencePool(2400.f, 3200.f, 800.f));
    E.GroundwaterPotential.Init(.32f, N);
    FOasisHabitatData H;
    H.Moisture.Init(.20f, N);
    H.Salinity.Init(.25f, N);
    FOasisInfluenceSettings S;
    TestFalse(TEXT("Influence is opt-in"), S.bEnabled);
    FOasisInfluenceSettings Control = S;
    Control.NearStrength = 0.f;
    TestTrue(TEXT("Disabled settings do not affect generation"), S.MatchesGeneration(Control));
    S.bEnabled = true;
    TestFalse(TEXT("Enabling influence invalidates the cache"), S.MatchesGeneration(Control));
    Control.bEnabled = true;
    TestFalse(TEXT("An enabled strength change invalidates the cache"), S.MatchesGeneration(Control));

    FOasisInfluenceData One, Repeat, Two;
    OasisInfluence::Build(T, E, H, S, One);
    OasisInfluence::Build(T, E, H, S, Repeat);
    const TArray<float>* Maps[] = {&One.OasisInfluence, &One.LocalWaterInfluence, &One.GroundwaterInfluence,
        &One.TerrainInfluence, &One.VegetationPotential, &One.Connectivity, &One.EffectiveWaterDistance};
    const TArray<float>* Repeats[] = {&Repeat.OasisInfluence, &Repeat.LocalWaterInfluence, &Repeat.GroundwaterInfluence,
        &Repeat.TerrainInfluence, &Repeat.VegetationPotential, &Repeat.Connectivity, &Repeat.EffectiveWaterDistance};
    for (int32 Field = 0; Field < ARRAY_COUNT(Maps); ++Field)
    {
        const TArray<float>& Map = *Maps[Field];
        TestEqual(TEXT("One value per grid cell"), Map.Num(), N);
        if (Map.Num() != N) return false;
        TestTrue(TEXT("Rebuild is exactly deterministic"), Map == *Repeats[Field]);
        const bool bDistance = Maps[Field] == &One.EffectiveWaterDistance;
        TestEqual(TEXT("Invalid cells have the documented sentinel"), Map[Invalid], bDistance ? -1.f : 0.f);
        for (float V : Map)
            if (!FMath::IsFinite(V) || (bDistance ? (V != -1.f && V < 0.f) : (V < 0.f || V > 1.f)))
            {
                AddError(TEXT("Non-finite or out-of-range field value"));
                return false;
            }
    }
    TestEqual(TEXT("Permanent water has zero effective distance"), One.EffectiveWaterDistance[Cell(6)], 0.f);
    TestEqual(TEXT("Permanent water has zero land vegetation potential"), One.VegetationPotential[Cell(6)], 0.f);
    TestEqual(TEXT("Flat cardinal route is measured in cm from shore"), One.EffectiveWaterDistance[Cell(10)], 800.f);
    TestTrue(TEXT("Near band follows the shore"), One.LocalWaterInfluence[Cell(10)] > .5f);
    TestTrue(TEXT("Groundwater extends beyond the near shore band"), One.LocalWaterInfluence[Cell(24)] == 0.f
        && One.GroundwaterInfluence[Cell(24)] > 0.f);
    TestTrue(TEXT("Regional influence extends beyond groundwater"), One.GroundwaterInfluence[Cell(48)] == 0.f
        && One.OasisInfluence[Cell(48)] > 0.f);
    TestTrue(TEXT("Far edge remains routable but beyond influence range"), One.OasisInfluence.Last() == 0.f
        && One.EffectiveWaterDistance.Last() > S.RegionalRange);

    E.WaterShapes.Add(InfluencePool(16800.f, 3200.f, 800.f));
    OasisInfluence::Build(T, E, H, S, Two);
    TestTrue(TEXT("Second source supplies its own local band"), Two.LocalWaterInfluence[Cell(40)] > One.LocalWaterInfluence[Cell(40)]);
    TestTrue(TEXT("Two sources add influence on a shared corridor without changing nearest cost"),
        Two.EffectiveWaterDistance[Cell(24)] == One.EffectiveWaterDistance[Cell(24)]
        && Two.GroundwaterInfluence[Cell(24)] > One.GroundwaterInfluence[Cell(24)]
        && Two.Connectivity[Cell(24)] > One.Connectivity[Cell(24)]);
    Swap(E.WaterShapes[0], E.WaterShapes[1]);
    OasisInfluence::Build(T, E, H, S, Repeat);
    TestTrue(TEXT("Swapping sources preserves the combined field"), Repeat.OasisInfluence == Two.OasisInfluence
        && Repeat.EffectiveWaterDistance == Two.EffectiveWaterDistance);

    Control = S;
    Control.NearStrength = 0.f;
    Control.RegionalStrength = 0.f;
    OasisInfluence::Build(T, E, H, Control, Repeat);
    TestTrue(TEXT("Band strengths are independent"), Repeat.LocalWaterInfluence[Cell(10)] == 0.f
        && Repeat.Connectivity[Cell(24)] == 0.f && Repeat.GroundwaterInfluence == Two.GroundwaterInfluence);
    Control = S;
    Control.GroundwaterBlend = 1.f;
    OasisInfluence::Build(T, E, H, Control, Repeat);
    TestTrue(TEXT("Groundwater blend changes recharge without changing near-water scores"),
        Repeat.GroundwaterInfluence[Cell(10)] < Two.GroundwaterInfluence[Cell(10)] && Repeat.LocalWaterInfluence == Two.LocalWaterInfluence);
    H.Salinity[Cell(10)] = 1.f;
    OasisInfluence::Build(T, E, H, S, Repeat);
    TestTrue(TEXT("Salinity suppresses vegetation but leaves the water field unchanged"),
        Repeat.VegetationPotential[Cell(10)] < Two.VegetationPotential[Cell(10)] && Repeat.OasisInfluence == Two.OasisInfluence);

    FOasisTerrainData Small = InfluenceGrid(20, 7, 400.f);
    const auto Row = [&](int32 X) { return 3 * Small.Width + X; };
    FOasisEnvironmentField Thin;
    FOasisWaterShape Channel;
    Channel.Points = {FVector(800.f, 200.f, 0.f), FVector(3600.f, 200.f, 0.f)};
    Channel.Radius = 3.f;
    Thin.WaterShapes.Add(Channel);
    OasisInfluence::Build(Small, Thin, {}, S, Repeat);
    TestEqual(TEXT("A sub-grid canal seeds fractional distance without flooding adjacent land"), Repeat.EffectiveWaterDistance[5], 197.f);
    TestTrue(TEXT("The sub-grid canal supplies vegetation potential"), Repeat.VegetationPotential[5] > 0.f);

    Thin.WaterShapes.Reset();
    Thin.WaterShapes.Add(InfluencePool(0.f, 1200.f, 50.f));
    Small.FlowDirection.Init(INDEX_NONE, Small.ValidMask.Num());
    Small.FlowAccumulationMap.Init(400.f, Small.ValidMask.Num());
    for (int32 X = 0; X < Small.Width - 1; ++X) Small.FlowDirection[Row(X)] = Row(X + 1);
    Control = S;
    Control.FlowDiscount = 0.f;
    OasisInfluence::Build(Small, Thin, {}, Control, One);
    OasisInfluence::Build(Small, Thin, {}, S, Two);
    TestTrue(TEXT("Aligned D8 flow extends the same source farther"), Two.EffectiveWaterDistance[Row(12)] < One.EffectiveWaterDistance[Row(12)]
        && Two.Connectivity[Row(12)] > One.Connectivity[Row(12)]);
    Control = S;
    Control.TerrainStrength = 0.f;
    OasisInfluence::Build(Small, Thin, {}, Control, Repeat);
    TestTrue(TEXT("Terrain strength changes terrain score independently of route cost"), Two.TerrainInfluence[Row(12)] > 0.f
        && Repeat.TerrainInfluence[Row(12)] == 0.f && Repeat.EffectiveWaterDistance == Two.EffectiveWaterDistance);
    Small.SlopeMap.Init(0.f, Small.ValidMask.Num());
    for (int32 I = 0; I < Small.ValidMask.Num(); ++I)
        if (I % Small.Width >= 9)
        {
            Small.HeightMap[I] = 400.f;
            Small.SlopeMap[I] = 35.f;
        }
    OasisInfluence::Build(Small, Thin, {}, S, Repeat);
    TestTrue(TEXT("A steep uphill barrier increases terrain-weighted cost"), Repeat.EffectiveWaterDistance[Row(12)] > Two.EffectiveWaterDistance[Row(12)]);
    for (int32 Y = 0; Y < Small.Height; ++Y) Small.ValidMask[Y * Small.Width + 8] = 0;
    OasisInfluence::Build(Small, Thin, {}, S, Repeat);
    TestEqual(TEXT("A gap in terrain blocks routing"), Repeat.EffectiveWaterDistance[Row(12)], -1.f);
    TestEqual(TEXT("An unreachable cell has no connectivity"), Repeat.Connectivity[Row(12)], 0.f);

    OasisInfluence::Build(Small, {}, {}, S, Repeat);
    TestEqual(TEXT("Absent source has unknown effective distance"), Repeat.EffectiveWaterDistance[Row(0)], -1.f);
    TestEqual(TEXT("Absent source has no oasis influence even with terrain flow"), Repeat.OasisInfluence[Row(0)], 0.f);
    FOasisEnvironmentField Raster;
    Raster.WaterDistance.Init(-1.f, Small.ValidMask.Num());
    Raster.WaterDistance[Row(2)] = 100.f;
    OasisInfluence::Build(Small, Raster, {}, S, Repeat);
    TestEqual(TEXT("Legacy near-shore raster is a fallback source without geometry"), Repeat.EffectiveWaterDistance[Row(2)], 100.f);

    FOasisTerrainData Corner = InfluenceGrid(2, 2, 400.f);
    Corner.ValidMask[1] = Corner.ValidMask[2] = 0;
    FOasisEnvironmentField Seasonal;
    Seasonal.WaterShapes.Add(InfluencePool(0.f, 0.f, 50.f));
    Seasonal.WaterShapes[0].bSeasonal = true;
    OasisInfluence::Build(Corner, Seasonal, {}, S, Repeat);
    TestEqual(TEXT("D8 cannot cut between two invalid cells"), Repeat.EffectiveWaterDistance[3], -1.f);
    TestTrue(TEXT("Seasonal water contributes influence without a permanent-water vegetation mask"),
        Repeat.EffectiveWaterDistance[0] == 0.f && Repeat.VegetationPotential[0] > 0.f);

    S.bEnabled = false;
    OasisInfluence::Build(Small, Thin, {}, S, Repeat);
    TestTrue(TEXT("Disabling clears previously built data"), Repeat.OasisInfluence.Num() == 0 && Repeat.EffectiveWaterDistance.Num() == 0);
    S.bEnabled = true;
    Small.ValidMask.Reset();
    OasisInfluence::Build(Small, Thin, {}, S, Repeat);
    TestEqual(TEXT("Malformed terrain grid has no output"), Repeat.OasisInfluence.Num(), 0);
    return true;
}
#endif
