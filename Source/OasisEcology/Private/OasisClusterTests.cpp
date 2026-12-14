#include "OasisClusters.h"
#include "OasisDistribution.h"
#include "OasisHabitat.h"
#include "OasisInfluence.h"
#include "OasisPipeline.h"
#include "OasisSpeciesProfile.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
    struct FOasisClusterFixture
    {
        FOasisTerrainData T;
        FOasisEnvironmentField E;
        FOasisHabitatData H;
        FOasisInfluenceData A;
        FOasisSpeciesProfile P;
        FOasisClusterSettings S;

        FOasisClusterFixture()
        {
            T.Width = 61;
            T.Height = 45;
            T.CellSize = 170.f;
            T.WorldOrigin = FVector(1500.f, -1200.f, 0.f);
            const int32 Count = T.Width * T.Height;
            T.ValidMask.Init(1, Count);
            T.WaterMask.Init(0, Count);
            T.SlopeMap.Init(1.f, Count);
            E.Moisture.Init(.47f, Count);
            E.Salinity.Init(.25f, Count);
            E.GroundwaterPotential.Init(.5f, Count);
            E.WaterDistance.Init(1200.f, Count);
            E.Flooding.Init(.05f, Count);
            E.ShoreTangent.Init(FVector2D(1.f, 0.f), Count);
            E.SolarExposure.Init(.8f, Count);
            P.SpeciesName = TEXT("ClusterFixture");
            P.MaxInstances = 230;
            P.ClusterCount = 28;
            P.ClusterRadiusRange = FVector2D(980.f, 1470.f);
            P.MinClusterSeparation = 720.f;
            P.SpacingRange = FVector2D(130.f, 420.f);
            S.bEnabled = true;
            S.WetlandDensityMultiplier = S.MoistDensityMultiplier = S.CoreDensityMultiplier = 1.f;
            S.SalineDensityMultiplier = S.AridDensityMultiplier = 1.f;
        }

        void Build(FOasisSpeciesField& Out, int32 Seed = 5279, const TArray<const FOasisSpeciesField*>& Guides = {}) const
        {
            OasisClusters::Build(T, E, H, nullptr, P, S, Seed, Guides, Out);
        }

        void Sample(const FOasisSpeciesField& Field, TArray<FOasisSamplePoint>& Out, int32 Seed = 5279,
            const TArray<FVector2D>* Stems = nullptr) const
        {
            OasisDistribution::Sample(T, E, P, Field, Seed, Out, Stems);
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterCenterTest, "OasisEcology.Communities.NonuniformPoissonCenters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterCenterTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    X.P.MinSuitability = .03f;
    X.P.MoistureTolerance = .19f;
    for (int32 I = 0; I < X.T.ValidMask.Num(); ++I)
        if (I % X.T.Width < X.T.Width / 2) X.E.Moisture[I] = .13f;
    FOasisSpeciesField F;
    X.Build(F);
    TestTrue(TEXT("Favorable region produces community centers"), F.Centers.Num() > 10);
    int32 Favored = 0;
    bool bInside = true, bSpaced = true;
    for (int32 I = 0; I < F.Centers.Num(); ++I)
    {
        const FVector2D P = F.Centers[I].Position;
        const int32 Cell = X.T.NearestIndex(P);
        bInside &= Cell != INDEX_NONE;
        if (Cell != INDEX_NONE && Cell % X.T.Width >= X.T.Width / 2) ++Favored;
        for (int32 J = 0; J < I; ++J)
            bSpaced &= FVector2D::Distance(P, F.Centers[J].Position) + .1f >= X.P.MinClusterSeparation;
    }
    TestTrue(TEXT("All centers lie on valid terrain"), bInside);
    TestTrue(TEXT("Hard-core spacing survives intensity thinning"), bSpaced);
    TestTrue(TEXT("Strong suitability gradient biases cluster intensity"), Favored > F.Centers.Num() * .8f);
    X.S.ClusterCountMultiplier = 0.f;
    X.Build(F);
    TestEqual(TEXT("Zero cluster multiplier suppresses centers"), F.Centers.Num(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterBoundaryTest, "OasisEcology.Communities.DirectionDependentBoundary", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterBoundaryTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    X.P.ClusterAspect = 1.f;
    FOasisSpeciesField A, B;
    X.Build(A);
    X.S.BoundaryIrregularity = 0.f;
    X.Build(B);
    const bool bSameCenter = A.Centers.Num() && A.Centers.Num() == B.Centers.Num() && A.Centers[0].Position == B.Centers[0].Position;
    TestTrue(TEXT("Center placement independent of boundary roughness"), bSameCenter);
    if (!bSameCenter) return false;
    const FOasisClusterCenter& C = A.Centers[0];
    float Minimum = MAX_flt, Maximum = 0.f;
    bool bCircular = true;
    for (int32 I = 0; I < 32; ++I)
    {
        const float Angle = I * (2.f * PI / 32.f);
        const float Radius = FVector2D::Distance(OasisClusters::BoundaryPoint(A, 0, Angle), C.Position);
        Minimum = FMath::Min(Minimum, Radius);
        Maximum = FMath::Max(Maximum, Radius);
        bCircular &= FMath::IsNearlyEqual(FVector2D::Distance(OasisClusters::BoundaryPoint(B, 0, Angle), C.Position), C.Radius, .02f);
    }
    TestTrue(TEXT("Seeded directional roughness breaks radial symmetry"), Maximum - Minimum > .08f * C.Radius);
    TestTrue(TEXT("Zero roughness restores circle when aspect is unity"), bCircular);
    TestTrue(TEXT("Boundary closes across zero radians"), OasisClusters::BoundaryPoint(A, 0, 0.f).Equals(OasisClusters::BoundaryPoint(A, 0, 2.f * PI), .01f));
    TestTrue(TEXT("Directional boundary affects raster mask"), A.ClusterMask != B.ClusterMask);
    bool bOwnersValid = true;
    for (int32 I = 0; I < A.ClusterOwner.Num(); ++I)
        bOwnersValid &= A.ClusterMask[I] > 0.f ? A.Centers.IsValidIndex(A.ClusterOwner[I]) : A.ClusterOwner[I] == INDEX_NONE;
    TestTrue(TEXT("Only cells inside eligible clusters have an owner"), bOwnersValid);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterSpacingTest, "OasisEcology.Communities.VariableSpacingAndStems", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterSpacingTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    X.P.ClusterProfile.Layer = EOasisClusterLayer::Shrub;
    FOasisSpeciesField F;
    X.Build(F);
    TArray<FVector2D> Stems;
    for (const FOasisClusterCenter& C : F.Centers) Stems.Add(C.Position);
    TestTrue(TEXT("Test uses nonempty stem exclusions"), Stems.Num() > 0);
    const float Clearance = OasisClusters::StemClearance(X.T, X.P);
    const FVector2D Spacing = X.P.GetValidatedSpacingRange();
    TestTrue(TEXT("Stem clearance uses actual grid scale and leaves canopy overlap possible"), Clearance > 0.f && Clearance < Spacing.X);
    for (EOasisSamplingMethod Method : {EOasisSamplingMethod::VariablePoisson, EOasisSamplingMethod::JitteredScatter})
    {
        X.P.SamplingMethod = Method;
        TArray<FOasisSamplePoint> Points;
        X.Sample(F, Points, 5279, &Stems);
        TestTrue(TEXT("Both samplers still cover land"), Points.Num() > 25);
        bool bSpaced = true, bStemsClear = true, bOwners = true;
        for (int32 I = 0; I < Points.Num(); ++I)
        {
            const FOasisSamplePoint& P = Points[I];
            const int32 Cell = X.T.NearestIndex(P.Position);
            bOwners &= F.ClusterOwner.IsValidIndex(Cell) && P.ClusterId == F.ClusterOwner[Cell];
            const float R = FMath::Lerp(Spacing.Y, Spacing.X, P.Density);
            for (int32 J = 0; J < I; ++J)
            {
                const float OtherR = FMath::Lerp(Spacing.Y, Spacing.X, Points[J].Density);
                bSpaced &= FVector2D::Distance(P.Position, Points[J].Position) + .02f >= .5f * (R + OtherR);
            }
            for (const FVector2D& Stem : Stems)
                bStemsClear &= FVector2D::Distance(P.Position, Stem) + .02f >= Clearance;
        }
        TestTrue(TEXT("Same-species pair clearance is the mean of the two radii"), bSpaced);
        TestTrue(TEXT("Cross-species trunk exclusion independent of sample method"), bStemsClear);
        TestTrue(TEXT("Sampling reuses rasterized ownership"), bOwners);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterRepeatabilityTest, "OasisEcology.Communities.RepeatabilityAndLegacyToggle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterRepeatabilityTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    FOasisSpeciesField A, B, Legacy;
    X.Build(A);
    X.Build(B);
    TestTrue(TEXT("Equal seeds reproduce all raster fields"), A.Suitability == B.Suitability && A.ClusterMask == B.ClusterMask
        && A.Dispersal == B.Dispersal && A.Coverage == B.Coverage && A.Density == B.Density && A.ClusterOwner == B.ClusterOwner);
    TArray<FOasisSamplePoint> First, Second;
    X.Sample(A, First);
    X.Sample(B, Second);
    const auto SamplesMatch = [](const TArray<FOasisSamplePoint>& L, const TArray<FOasisSamplePoint>& R)
    {
        if (L.Num() != R.Num()) return false;
        for (int32 I = 0; I < L.Num(); ++I)
            if (L[I].Position != R[I].Position || L[I].ClusterId != R[I].ClusterId || L[I].Density != R[I].Density) return false;
        return true;
    };
    TestTrue(TEXT("Samples are identical and ordered"), First.Num() > 25 && SamplesMatch(First, Second));
    X.S.SeedOffset = 2;
    X.Build(B);
    X.Sample(B, Second);
    TestTrue(TEXT("Community seed offset changes centers and sampling"), A.ClusterMask != B.ClusterMask && !SamplesMatch(First, Second));
    X.S.bEnabled = false;
    X.Build(B);
    OasisDistribution::BuildSuitability(X.T, X.E, X.P, Legacy);
    OasisDistribution::BuildDensity(X.T, X.E, X.P, 5279, Legacy);
    X.Sample(B, First);
    X.Sample(Legacy, Second);
    TestTrue(TEXT("Disabled V2.2 reproduces legacy fields and samples"), B.Density == Legacy.Density && SamplesMatch(First, Second));
    TestTrue(TEXT("Disabled V2.2 leaves no community buffers"), !B.bUseClusters && !B.ClusterOwner.Num() && !B.ClusterMask.Num()
        && !B.Dispersal.Num() && !B.Coverage.Num() && !B.ClusterBoundaries.Num());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterWaterTest, "OasisEcology.Communities.PermanentWaterExclusion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterWaterTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    X.P.bAllowPermanentWater = true; // legacy option cannot bypass the extended route
    FOasisWaterShape Lake;
    const FVector2D Middle = X.T.Position(22 * X.T.Width + 30);
    Lake.Radius = 1900.f;
    Lake.Points.Add(FVector(Middle, 0.f));
    Lake.Bounds = FBox(FVector(Middle.X - 1900.f, Middle.Y - 1900.f, -10.f), FVector(Middle.X + 1900.f, Middle.Y + 1900.f, 10.f));
    X.E.WaterShapes.Add(Lake);
    for (int32 I = 0; I < X.T.ValidMask.Num(); ++I)
        X.T.WaterMask[I] = OasisPipeline::InPermanentWater(X.E, X.T.Position(I));
    FOasisSpeciesField F;
    X.Build(F);
    bool bWaterFieldsZero = true, bCentersOnLand = true;
    for (int32 I = 0; I < X.T.WaterMask.Num(); ++I)
        if (X.T.WaterMask[I]) bWaterFieldsZero &= F.Suitability[I] == 0.f && F.Density[I] == 0.f && F.ClusterMask[I] == 0.f
            && F.Coverage[I] == 0.f && F.Dispersal[I] == 0.f && F.ClusterOwner[I] == INDEX_NONE;
    for (const FOasisClusterCenter& C : F.Centers) bCentersOnLand &= !OasisPipeline::InPermanentWater(X.E, C.Position);
    TestTrue(TEXT("No positive fields or owner on permanent water"), bWaterFieldsZero);
    TestTrue(TEXT("Cluster centers cannot land in water"), F.Centers.Num() > 0 && bCentersOnLand);
    TArray<FOasisSamplePoint> Points;
    X.Sample(F, Points);
    bool bSamplesOnLand = true;
    for (const FOasisSamplePoint& Point : Points) bSamplesOnLand &= !OasisPipeline::InPermanentWater(X.E, Point.Position);
    TestTrue(TEXT("Continuous lake shape also excludes sub-cell samples"), Points.Num() > 0 && bSamplesOnLand);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterDensityTest, "OasisEcology.Communities.DensityAndComposition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterDensityTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    X.P.ClusterProfile.Layer = EOasisClusterLayer::GroundCover;
    X.P.ClusterProfile.BackgroundCoverage = .55f;
    X.P.NoiseWeight = 0.f;
    const int32 N = X.T.ValidMask.Num();
    X.H.Cells.SetNum(N);
    FOasisSpeciesField Wetland, A, B, C;
    Wetland.bUseClusters = true;
    Wetland.ClusterLayer = EOasisClusterLayer::Wetland;
    Wetland.ClusterMask.Init(0.f, N);
    for (int32 I = 0; I < N; ++I)
    {
        const bool bWet = I % X.T.Width < X.T.Width / 2;
        X.H.Cells[I].Weights[bWet ? 0 : 2] = 1.f;
        Wetland.ClusterMask[I] = bWet ? .8f : 0.f;
    }
    X.S.ClusterCountMultiplier = 0.f;
    X.Build(A);
    X.Build(B, 5279, {&Wetland});
    const int32 Dry = X.T.Width - 1;
    TestTrue(TEXT("Ground cover dispersal yields to dense reeds but can coexist"), B.Dispersal[0] > 0.f && B.Dispersal[0] < A.Dispersal[0]);
    TestEqual(TEXT("Composition leaves unguided sites unchanged"), B.Coverage[Dry], A.Coverage[Dry]);
    X.S.WetlandDensityMultiplier = .5f;
    X.S.GrassDensityMultiplier = .5f;
    X.Build(C);
    TestTrue(TEXT("Grass multiplier affects density but not underlying dry coverage"), C.Coverage[Dry] == A.Coverage[Dry]
        && FMath::IsNearlyEqual(C.Density[Dry], .5f * A.Density[Dry], .00001f));
    TestTrue(TEXT("Weighted wetland multiplier affects local coverage and density"), C.Coverage[0] < A.Coverage[0]
        && C.Density[0] < .5f * A.Density[0]);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisClusterProfileTest, "OasisEcology.Communities.DefaultSpeciesNiches", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FOasisClusterProfileTest::RunTest(const FString& Parameters)
{
    FOasisClusterFixture X;
    TArray<FOasisSpeciesProfile> P;
    MakeDefaultOasisSpecies(P);
    TestEqual(TEXT("Default species count"), P.Num(), 5);
    if (P.Num() != 5) return false;
    TestFalse(TEXT("Community switch is opt-in"), FOasisClusterSettings().bEnabled);
    const EOasisClusterLayer Expected[] = {EOasisClusterLayer::Canopy, EOasisClusterLayer::Shrub,
        EOasisClusterLayer::Wetland, EOasisClusterLayer::Halophyte, EOasisClusterLayer::GroundCover};
    for (int32 I = 0; I < P.Num(); ++I)
        TestTrue(TEXT("Default profiles have distinct editable layers"), P[I].ClusterProfile.Layer == Expected[I]);
    X.E.WaterDistance[0] = 2200.f;
    X.E.WaterDistance[1] = 9500.f;
    X.E.WaterDistance[2] = 350.f;
    X.E.WaterDistance[3] = 1100.f;
    X.E.Moisture[2] = X.E.Moisture[3] = .73f;
    X.E.GroundwaterPotential[2] = X.E.GroundwaterPotential[3] = .83f;
    X.E.Flooding[2] = X.E.Flooding[3] = .27f;
    X.E.Salinity[4] = .28f;
    X.E.Salinity[5] = .63f;
    FOasisSpeciesField Palm, Shrub, Reed, Salt, Cover;
    OasisClusters::BuildSuitability(X.T, X.E, nullptr, nullptr, P[0], Palm);
    OasisClusters::BuildSuitability(X.T, X.E, nullptr, nullptr, P[1], Shrub);
    OasisClusters::BuildSuitability(X.T, X.E, nullptr, nullptr, P[2], Reed);
    OasisClusters::BuildSuitability(X.T, X.E, nullptr, nullptr, P[3], Salt);
    OasisClusters::BuildSuitability(X.T, X.E, nullptr, nullptr, P[4], Cover);
    TestTrue(TEXT("Date palm favors the core while shrub tolerates much longer distances"), Palm.Suitability[0] > .2f
        && Palm.Suitability[1] < .1f && Shrub.Suitability[1] > P[1].MinSuitability);
    TestTrue(TEXT("Reeds are limited to the immediate shoreline"), Reed.Suitability[2] > .2f && Reed.Suitability[3] == 0.f);
    TestTrue(TEXT("Halophytes require a saline substrate"), Salt.Suitability[4] == 0.f && Salt.Suitability[5] > P[3].MinSuitability);
    TestTrue(TEXT("Ground cover can colonize the fringe and has the strongest background coverage"), Cover.Suitability[1] > P[4].MinSuitability
        && P[4].ClusterProfile.BackgroundCoverage > P[1].ClusterProfile.BackgroundCoverage);
    X.A.EffectiveWaterDistance = X.E.WaterDistance;
    X.A.EffectiveWaterDistance[0] = -1.f;
    OasisClusters::BuildSuitability(X.T, X.E, nullptr, &X.A, P[0], Palm);
    TestTrue(TEXT("Influence-only mode uses terrain reachability without allocating cluster buffers"), Palm.Suitability[0] == 0.f
        && Palm.bUseExtendedSuitability && !Palm.bUseClusters && !Palm.ClusterMask.Num());
    return true;
}
#endif
