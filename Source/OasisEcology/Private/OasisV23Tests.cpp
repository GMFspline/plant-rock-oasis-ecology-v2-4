#include "OasisV23.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "OasisCoverageClassification.h"
#include "OasisDeformationKernel.h"
#include "OasisEcologyCache.h"
#include "OasisFractalDistribution.h"
#include "OasisVegetationCoverage.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

namespace OasisV23Tests
{
    constexpr uint32 Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter;

    struct FFixture
    {
        FOasisEcologyCache Cache;
        TArray<FOasisSpeciesProfile> Profiles;
        FOasisV23Settings Settings;

        FFixture(int32 Width = 13, int32 Height = 9, int32 Species = 1)
        {
            FOasisTerrainData& T = Cache.Terrain;
            T.Width = Width;
            T.Height = Height;
            T.CellSize = 100.f;
            const int32 N = Width * Height;
            T.ValidMask.Init(1, N);
            T.WaterMask.Init(0, N);
            T.HeightMap.Init(0.f, N);
            T.NormalMap.Init(FVector::UpVector, N);
            T.SlopeMap.Init(0.f, N);
            T.FlowAccumulationMap.Init(1.f, N);
            Cache.Environment.Moisture.Init(.5f, N);
            Cache.Environment.Salinity.Init(.5f, N);
            Cache.Environment.GroundwaterPotential.Init(.5f, N);
            Cache.Environment.Flooding.Init(0.f, N);
            Cache.Environment.WaterDistance.Init(500.f, N);
            Cache.Habitat.Moisture = Cache.Environment.Moisture;
            Cache.Habitat.Salinity = Cache.Environment.Salinity;
            Cache.Habitat.Groundwater = Cache.Environment.GroundwaterPotential;
            Cache.Habitat.Cells.SetNum(N);
            for (FOasisHabitatCell& Cell : Cache.Habitat.Cells)
            {
                Cell.Primary = EOasisHabitat::OasisCore;
                Cell.Weights[int32(Cell.Primary)] = 1.f;
            }
            Cache.Influence.OasisInfluence.Init(1.f, N);
            Cache.Influence.EffectiveWaterDistance = Cache.Environment.WaterDistance;
            Cache.bHabitatCached = Cache.bHasSuitability = true;
            Profiles.SetNum(Species);
            Cache.Species.SetNum(Species);
            Cache.V23.Species.SetNum(Species);
            Cache.Points.SetNum(Species);
            Settings.bEnabled = true;
            Settings.bEnableCoverageRefill = false;
            Settings.bNormalizeKernel = false;
            for (int32 S = 0; S < Species; ++S)
            {
                Profiles[S].SpeciesName = FName(*FString::Printf(TEXT("TestSpecies%d"), S));
                Profiles[S].V23.ProjectionRadius = 110.f;
                Profiles[S].SpacingRange = FVector2D(80.f, 80.f);
                Cache.Species[S].Suitability.Init(1.f, N);
                FOasisV23SpeciesField& Field = Cache.V23.Species[S];
                Field.Coverage.Init(.5f, N);
                Field.KernelCoverage = Field.Coverage;
                Field.Eligible.Init(1.f, N);
                Field.Fractal.Init(.5f, N);
            }
        }

        int32 Index(int32 X, int32 Y) const { return Y * Cache.Terrain.Width + X; }

        FOasisSamplePoint Point(int32 X, int32 Y) const
        {
            FOasisSamplePoint P;
            P.Position = Cache.Terrain.Position(Index(X, Y));
            return P;
        }

        void AddWaterShape(const FVector2D& Center, float Radius)
        {
            FOasisWaterShape Shape;
            Shape.Points.Add(FVector(Center, 0.f));
            Shape.Bounds = FBox(FVector(Center.X - Radius, Center.Y - Radius, -1.f), FVector(Center.X + Radius, Center.Y + Radius, 1.f));
            Shape.Radius = Radius;
            Cache.Environment.WaterShapes.Add(Shape);
        }

        void AddKernel(int32 Target, int32 Source, EOasisV23KernelKind Kind)
        {
            FOasisV23Kernel Kernel;
            Kernel.SourceSpecies = Profiles[Source].SpeciesName;
            Kernel.Kind = Kind;
            Kernel.Radius = 400.f;
            Kernel.Promotion = .8f;
            Kernel.Inhibition = .7f;
            Profiles[Target].V23.Kernels.Add(Kernel);
        }

        TArray<FOasisSamplePoint> Row(int32 Species, const TArray<float>& Fractal, float Coverage)
        {
            FOasisV23SpeciesField& F = Cache.V23.Species[Species];
            F.Coverage.Init(Coverage, F.Coverage.Num());
            F.KernelCoverage = F.Coverage;
            TArray<FOasisSamplePoint> Candidates;
            for (int32 I = 0; I < Fractal.Num(); ++I)
            {
                F.Fractal[Index(I + 2, 3)] = Fractal[I];
                Candidates.Add(Point(I + 2, 3));
            }
            return Candidates;
        }

        void Classify(const TArray<int32>& Targets, const TArray<FOasisSamplePoint>& Candidates, TArray<uint8>& Assigned)
        {
            OasisV23::Classify(Cache, Profiles, Targets, Candidates, Settings, Cache.V23, Cache.Points, Assigned);
        }

        bool Apply(const TArray<int32>& Sources, const TArray<int32>& Targets, FAutomationTestBase& Test)
        {
            OasisV23::ApplyKernel(Cache.Terrain, Profiles, Cache.Points, Sources, Targets, Settings, Cache.V23);
            const int32 Count = Cache.Terrain.ValidMask.Num();
            bool bSized = true;
            for (int32 Target : Targets)
            {
                const FOasisV23SpeciesField& F = Cache.V23.Species[Target];
                bSized &= F.KernelInfluence.Num() == Count && F.KernelCoverage.Num() == Count;
            }
            Test.TestTrue(TEXT("Kernel coverage and influence match the terrain size"), bSized);
            return bSized;
        }

        void Project(const TArray<FOasisInstanceData>& Instances, OasisVegetationCoverage::FGrid& Grid, FAutomationTestBase& Test) const
        {
            Test.TestTrue(TEXT("Projection builds a valid grid"),
                OasisVegetationCoverage::Build(Cache.Terrain, Cache.Environment, Profiles, Settings, Instances, Grid));
        }
    };

    FOasisInstanceData Instance(int32 Species, float X, float Y, float Scale = 1.f)
    {
        FOasisInstanceData I;
        I.SpeciesId = Species;
        I.Location = FVector(X, Y, 0.f);
        I.Scale = FVector(Scale);
        return I;
    }

    int32 MaskCount(const TArray<uint8>& Mask)
    {
        int32 Count = 0;
        for (uint8 Value : Mask) Count += Value != 0;
        return Count;
    }

    bool SamePositions(const TArray<FOasisSamplePoint>& A, const TArray<FOasisSamplePoint>& B)
    {
        if (A.Num() != B.Num()) return false;
        for (int32 I = 0; I < A.Num(); ++I) if (A[I].Position != B[I].Position) return false;
        return true;
    }

    bool Spaced(const TArray<FOasisSamplePoint>& Points, float Minimum)
    {
        for (int32 I = 0; I < Points.Num(); ++I)
            for (int32 J = 0; J < I; ++J)
                if (FVector2D::Distance(Points[I].Position, Points[J].Position) + .01f < Minimum) return false;
        return true;
    }
}

using namespace OasisV23Tests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23FractalSeedRepeatabilityTest, "OasisEcology.V23.Fractal.SeedRepeatability", OasisV23Tests::Flags)
bool FOasisV23FractalSeedRepeatabilityTest::RunTest(const FString& Parameters)
{
    FFixture F;
    FOasisV23Result First, Second, Different;
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 913, First);
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 913, Second);
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 914, Different);
    if (First.Species.Num() != 1 || Second.Species.Num() != 1 || Different.Species.Num() != 1)
    {
        AddError(TEXT("Expected one fractal grid per run"));
        return false;
    }
    const TArray<float>& A = First.Species[0].Fractal;
    TestEqual(TEXT("Grid size"), A.Num(), F.Cache.Terrain.ValidMask.Num());
    TestTrue(TEXT("Rebuilding with the same seed repeats the full grid"), A == Second.Species[0].Fractal);
    TestTrue(TEXT("Changing the seed changes the field"), A != Different.Species[0].Fractal);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23FractalFrequencyScaleTest, "OasisEcology.V23.Fractal.FrequencyScale", OasisV23Tests::Flags)
bool FOasisV23FractalFrequencyScaleTest::RunTest(const FString& Parameters)
{
    FOasisV23Settings S;
    S.FractalOctaves = 1;
    S.PatchScales = {144.f};
    FOasisV23Settings High = S;
    High.FractalBaseFrequency = 2.f * S.FractalBaseFrequency;
    bool bRescales = true, bChanges = false;
    for (int32 I = 1; I <= 16; ++I)
    {
        const FVector2D P(91.f * I, 47.f * I + 123.f);
        const float A = OasisV23::FractalFBM(P, 144.f, .5f, High, 915);
        const float B = OasisV23::FractalFBM(P * 2.f, 144.f, .5f, S, 915);
        bRescales &= FMath::IsNearlyEqual(A, B, .0001f);
        bChanges |= !FMath::IsNearlyEqual(A, OasisV23::FractalFBM(P, 144.f, .5f, S, 915), .001f);
    }
    TestTrue(TEXT("Doubling frequency doubles traversal in world space"), bRescales);
    TestTrue(TEXT("Frequency is not ignored"), bChanges);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23FractalRoughnessResponseTest, "OasisEcology.V23.Fractal.RoughnessResponse", OasisV23Tests::Flags)
bool FOasisV23FractalRoughnessResponseTest::RunTest(const FString& Parameters)
{
    FOasisV23Settings Smooth;
    Smooth.FractalOctaves = 1;
    Smooth.PatchScales = {144.f};
    FOasisV23Settings Detailed = Smooth;
    Detailed.FractalOctaves = 5;
    float SmoothDetail = 0.f, RoughDetail = 0.f;
    for (int32 I = 1; I <= 32; ++I)
    {
        const FVector2D P(109.f * I, 79.f * I + 195.f);
        SmoothDetail += FMath::Abs(OasisV23::FractalFBM(P, 144.f, .1f, Detailed, 551) - OasisV23::FractalFBM(P, 144.f, .1f, Smooth, 551));
        RoughDetail += FMath::Abs(OasisV23::FractalFBM(P, 144.f, .9f, Detailed, 551) - OasisV23::FractalFBM(P, 144.f, .9f, Smooth, 551));
    }
    TestTrue(TEXT("Rough patches retain more higher-octave detail"), RoughDetail > SmoothDetail + .01f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23PatchAreaResponseTest, "OasisEcology.V23.Fractal.PatchAreaResponse", OasisV23Tests::Flags)
bool FOasisV23PatchAreaResponseTest::RunTest(const FString& Parameters)
{
    FFixture F;
    FOasisV23SpeciesSettings& S = F.Profiles[0].V23;
    S.PatchAreaMin = 36.f;
    S.PatchAreaMax = 576.f;
    S.PatchMoistureResponse.GetRichCurve()->AddKey(0.f, 0.f);
    S.PatchMoistureResponse.GetRichCurve()->AddKey(1.f, 1.f);
    const int32 Dry = F.Index(2, 2), Wet = F.Index(10, 6);
    F.Cache.Habitat.Moisture[Dry] = F.Cache.Environment.Moisture[Dry] = .1f;
    F.Cache.Habitat.Moisture[Wet] = F.Cache.Environment.Moisture[Wet] = .9f;
    FOasisV23Result R;
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 312, R);
    if (R.Species.Num() != 1 || !R.Species[0].PatchArea.IsValidIndex(Wet))
    {
        AddError(TEXT("Expected a full patch-area grid"));
        return false;
    }
    const TArray<float>& Area = R.Species[0].PatchArea;
    TestTrue(TEXT("Positive moisture response increases statistical patch area within configured bounds"),
        Area[Dry] >= S.PatchAreaMin && Area[Wet] > Area[Dry] && Area[Wet] <= S.PatchAreaMax);
    S.PatchAreaMax = S.PatchAreaMin;
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 312, R);
    if (R.Species.Num() != 1 || !R.Species[0].PatchArea.IsValidIndex(Wet)) return false;
    TestTrue(TEXT("Equal area limits make the empirical patch response constant"),
        FMath::IsNearlyEqual(R.Species[0].PatchArea[Dry], S.PatchAreaMin, .001f) && FMath::IsNearlyEqual(R.Species[0].PatchArea[Wet], S.PatchAreaMin, .001f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23WeightedCombinationTest, "OasisEcology.V23.Fractal.MultiFrequencyWeightedCombination", OasisV23Tests::Flags)
bool FOasisV23WeightedCombinationTest::RunTest(const FString& Parameters)
{
    FOasisV23Settings Narrow;
    Narrow.PatchScales = {36.f, 576.f};
    Narrow.ScaleBlendSigma = .1f;
    FOasisV23Settings Broad = Narrow;
    Broad.ScaleBlendSigma = 4.f;
    bool bBounded = true, bBothContribute = false, bNearFavorsFine = true, bMiddleIsEqual = true;
    for (int32 I = 1; I <= 24; ++I)
    {
        const FVector2D P(113.f * I, 79.f * I + 311.f);
        // Narrow weights isolate each anchor while preserving the same ordered scale plan and seed.
        const float Fine = OasisV23::FractalFBM(P, 36.f, .5f, Narrow, 316);
        const float Coarse = OasisV23::FractalFBM(P, 576.f, .5f, Narrow, 316);
        const float NearFine = OasisV23::FractalFBM(P, 36.f, .5f, Broad, 316);
        const float Mid = OasisV23::FractalFBM(P, 144.f, .5f, Broad, 316);
        bBounded &= NearFine >= FMath::Min(Fine, Coarse) - .0001f && NearFine <= FMath::Max(Fine, Coarse) + .0001f;
        bBothContribute |= FMath::Abs(NearFine - Fine) > .001f && FMath::Abs(NearFine - Coarse) > .001f;
        bNearFavorsFine &= FMath::Abs(NearFine - Fine) <= FMath::Abs(NearFine - Coarse) + .0001f;
        bMiddleIsEqual &= FMath::IsNearlyEqual(Mid, .5f * (Fine + Coarse), .0001f);
    }
    TestTrue(TEXT("Broad weights blend both scales and favor the nearest anchor"), bBounded && bBothContribute && bNearFavorsFine);
    TestTrue(TEXT("At the logarithmic midpoint the two anchor fields have equal weight"), bMiddleIsEqual);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23SpeciesIndependentFractalTest, "OasisEcology.V23.Fractal.IndependentSpecies", OasisV23Tests::Flags)
bool FOasisV23SpeciesIndependentFractalTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    FOasisV23Result R;
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 821, R);
    if (R.Species.Num() != 2 || R.Species[0].Fractal.Num() != F.Cache.Terrain.ValidMask.Num() || R.Species[1].Fractal.Num() != F.Cache.Terrain.ValidMask.Num())
    {
        AddError(TEXT("Expected a full field for each species"));
        return false;
    }
    TestTrue(TEXT("Equal parameters do not synchronize differently named species"), R.Species[0].Fractal != R.Species[1].Fractal);
    const TArray<float> Before = R.Species[1].Fractal;
    F.Profiles[0].V23.SeedOffset += 17;
    FOasisV23Result Changed;
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 821, Changed);
    if (Changed.Species.Num() != 2) return false;
    TestTrue(TEXT("Changing one species offset changes its own field"), Changed.Species[0].Fractal != R.Species[0].Fractal);
    TestTrue(TEXT("Changing one species offset leaves its neighbor's field untouched"), Changed.Species[1].Fractal == Before);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CoveragePercentileTest, "OasisEcology.V23.Classification.CoveragePercentile", OasisV23Tests::Flags)
bool FOasisV23CoveragePercentileTest::RunTest(const FString& Parameters)
{
    FFixture F;
    const TArray<FOasisSamplePoint> Candidates = F.Row(0, {.15f, .8f, .8f, .5f}, .25f);
    TArray<uint8> Assigned;
    F.Classify({0}, Candidates, Assigned);
    const FOasisV23SpeciesField& Field = F.Cache.V23.Species[0];
    TestEqual(TEXT("One of four candidates is the empirical upper quarter"), Field.TargetCount, 1);
    TestTrue(TEXT("Quantile is computed on empirical fractal values, not on the unit interval"),
        Field.Threshold.IsValidIndex(F.Index(2, 3)) && FMath::IsNearlyEqual(Field.Threshold[F.Index(2, 3)], .8f));
    TestTrue(TEXT("At the cutoff, an equal-valued earlier candidate wins"), Assigned == TArray<uint8>({0, 1, 0, 0}));
    TestTrue(TEXT("The accepted candidate appears in the classification raster"),
        Field.Classification.IsValidIndex(F.Index(3, 3)) && Field.Classification[F.Index(3, 3)] == 1.f);
    F.Row(0, {.1f, .9f, .6f, .4f}, .25f);
    F.Classify({0}, Candidates, Assigned);
    const float Interpolated = OasisV23::CoverageQuantile({.1f, .4f, .6f, .9f}, .25f);
    TestTrue(TEXT("The empirical quantile linearly interpolates the neighboring non-tied values"),
        FMath::IsNearlyEqual(Interpolated, .675f, .0001f));
    TestTrue(TEXT("The classification uses the same interpolated threshold"),
        Field.Threshold.IsValidIndex(F.Index(2, 3)) && FMath::IsNearlyEqual(Field.Threshold[F.Index(2, 3)], Interpolated, .0001f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CoverageConflictTest, "OasisEcology.V23.Classification.ConflictResolution", OasisV23Tests::Flags)
bool FOasisV23CoverageConflictTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    const TArray<FOasisSamplePoint> Candidates = F.Row(0, {.99f, .51f, .25f, .1f}, .5f);
    F.Row(1, {.80f, .20f, .95f, .1f}, .5f);
    TArray<uint8> Assigned;
    F.Classify({1, 0}, Candidates, Assigned);
    TestTrue(TEXT("The contender with higher fractal wins the shared candidate, regardless of profile iteration order"),
        F.Cache.Points[0].Num() == 2 && F.Cache.Points[0][0].Position == Candidates[0].Position);
    TestTrue(TEXT("The loser still keeps its own unchallenged candidate"),
        F.Cache.Points[1].Num() == 1 && F.Cache.Points[1][0].Position == Candidates[2].Position);
    TestTrue(TEXT("Each candidate was consumed at most once, without refill"), Assigned == TArray<uint8>({1, 1, 1, 0}));
    TestTrue(TEXT("One claimant remains short because competition cannot duplicate a candidate"),
        F.Cache.V23.Species[0].FinalCount == 2 && F.Cache.V23.Species[1].FinalCount == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CoverageRefillTest, "OasisEcology.V23.Classification.Refill", OasisV23Tests::Flags)
bool FOasisV23CoverageRefillTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    F.Settings.bEnableCoverageRefill = true;
    F.Settings.RefillIterations = 2;
    F.Settings.CoverageTolerance = 0.f;
    TArray<FOasisSamplePoint> Candidates = F.Row(0, {.99f, .51f, .25f, .1f}, .5f);
    F.Row(1, {.80f, .20f, .95f, .1f}, .5f);
    Candidates.Add(F.Point(8, 3));
    for (FOasisV23SpeciesField& Species : F.Cache.V23.Species) Species.Eligible[F.Index(8, 3)] = 0.f;
    F.Cache.V23.Species[1].Fractal[F.Index(8, 3)] = 1.f;
    TArray<uint8> Assigned;
    F.Classify({0, 1}, Candidates, Assigned);
    const FOasisV23SpeciesField& R = F.Cache.V23.Species[1];
    TestTrue(TEXT("A lost offer is refilled to the original target"), R.InitialCount == 1 && R.FinalCount == 2 && R.TargetCount == 2);
    TestTrue(TEXT("Refill consumes only a free, valid candidate below the initial percentile"), Assigned == TArray<uint8>({1, 1, 1, 1, 0})
        && F.Cache.Points[1].Num() == 2 && F.Cache.Points[1][1].Position == Candidates[3].Position);
    F.Settings.CoverageTolerance = .25f;
    F.Classify({0, 1}, Candidates, Assigned);
    TestTrue(TEXT("A deficit within tolerance does not trigger refill"), R.InitialCount == 1 && R.FinalCount == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CoverageBoundaryTest, "OasisEcology.V23.Classification.CoverageBoundary", OasisV23Tests::Flags)
bool FOasisV23CoverageBoundaryTest::RunTest(const FString& Parameters)
{
    FFixture F;
    F.Settings.bEnableCoverageRefill = true;
    const TArray<FOasisSamplePoint> Candidates = F.Row(0, {1.f, 0.f, .5f}, 0.f);
    TArray<uint8> Assigned;
    F.Classify({0}, Candidates, Assigned);
    TestTrue(TEXT("Zero coverage places no points even if the fractal attains one"),
        F.Cache.Points[0].Num() == 0 && Assigned == TArray<uint8>({0, 0, 0}));
    F.Row(0, {1.f, 0.f, .5f}, 1.f);
    F.Classify({0}, Candidates, Assigned);
    TestTrue(TEXT("Full coverage includes the zero-fractal endpoint"),
        F.Cache.Points[0].Num() == 3 && Assigned == TArray<uint8>({1, 1, 1}));
    const TArray<float> Distribution = {.2f, .4f, .7f};
    TestTrue(TEXT("Quantile endpoints use this sample's observed extremes"),
        OasisV23::CoverageQuantile(Distribution, 0.f) == .7f && OasisV23::CoverageQuantile(Distribution, 1.f) == .2f);
    F.Profiles[0].MaxInstances = 1;
    F.Classify({0}, Candidates, Assigned);
    TestTrue(TEXT("Full coverage still respects the instance cap"),
        F.Cache.Points[0].Num() == 1 && F.Cache.V23.Species[0].FinalCount == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23InvalidCellExclusionTest, "OasisEcology.V23.Classification.InvalidCellExclusion", OasisV23Tests::Flags)
bool FOasisV23InvalidCellExclusionTest::RunTest(const FString& Parameters)
{
    FFixture F;
    const int32 Invalid = F.Index(3, 3), Valid = F.Index(7, 3);
    F.Cache.Terrain.ValidMask[Invalid] = 0;
    FOasisV23Result Fields;
    OasisV23::BuildFields(F.Cache, F.Profiles, F.Settings, 101, Fields);
    if (Fields.Species.Num() != 1 || !Fields.Species[0].Coverage.IsValidIndex(Valid) || !Fields.Species[0].Eligible.IsValidIndex(Valid)) return false;
    TestTrue(TEXT("Invalid terrain emits neither coverage nor eligibility while a valid cell remains eligible"),
        Fields.Species[0].Coverage[Invalid] == 0.f && Fields.Species[0].Eligible[Invalid] == 0.f && Fields.Species[0].Eligible[Valid] > 0.f);
    TArray<uint8> Assigned;
    F.Settings.bEnableCoverageClassification = false;
    F.Classify({0}, {F.Point(3, 3), F.Point(7, 3)}, Assigned);
    TestTrue(TEXT("Invalid candidate is rejected even when its input field is positive"), Assigned.Num() == 2 && !Assigned[0] && Assigned[1]);
    TArray<FOasisSamplePoint> Points;
    OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, 100.f, 35, 16, 101,
        {F.Point(3, 3), F.Point(7, 3)}, {}, Points);
    TestTrue(TEXT("Bridson rejects invalid reused points before accepting the valid one"), Points.Num() > 0 && Points[0].Position == F.Point(7, 3).Position);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23LargeToSmallTest, "OasisEcology.V23.Levels.LargeToSmallGeneration", OasisV23Tests::Flags)
bool FOasisV23LargeToSmallTest::RunTest(const FString& Parameters)
{
    FFixture F(23, 19, 3);
    UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage());
    // Intentionally insert ground before canopy, to distinguish level order from profile order.
    F.Profiles[0].V23.PlantLayer = EOasisV23Layer::Ground;
    F.Profiles[1].V23.PlantLayer = EOasisV23Layer::Shrub;
    F.Profiles[2].V23.PlantLayer = EOasisV23Layer::Canopy;
    for (FOasisSpeciesProfile& Profile : F.Profiles) Profile.MeshVariants.Add(Mesh);
    F.AddKernel(0, 2, EOasisV23KernelKind::Promotion);
    OasisV23::GenerateLevels(F.Cache, F.Profiles, F.Settings, 127);
    TestTrue(TEXT("Every level generated actual placement points"), F.Cache.V23.bPointsReady
        && F.Cache.Points[0].Num() > 0 && F.Cache.Points[1].Num() > 0 && F.Cache.Points[2].Num() > 0);
    TestTrue(TEXT("Lower level observed the already-generated canopy sources"), F.Cache.V23.Species[0].PromotedCells > 0);
    const TArray<FOasisSamplePoint> Canopy = F.Cache.Points[2];
    F.Profiles[0].MeshVariants.Reset();
    F.Profiles[1].MeshVariants.Reset();
    for (auto& Points : F.Cache.Points) Points.Reset();
    OasisV23::GenerateLevels(F.Cache, F.Profiles, F.Settings, 127);
    TestTrue(TEXT("Canopy is generated before the other profiles and is unchanged when they are removed"), Canopy.Num() > 0 && SamePositions(Canopy, F.Cache.Points[2]));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23LevelSpacingTest, "OasisEcology.V23.Levels.Spacing", OasisV23Tests::Flags)
bool FOasisV23LevelSpacingTest::RunTest(const FString& Parameters)
{
    FFixture F(23, 19);
    const float Gaps[] = {F.Settings.CanopySpacing, F.Settings.ShrubSpacing, F.Settings.GroundCoverSpacing};
    for (float Gap : Gaps)
    {
        TArray<FOasisSamplePoint> A, B;
        OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, Gap, 256, 16, 412, {}, {}, A);
        OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, Gap, 256, 16, 412, {}, {}, B);
        TestTrue(TEXT("All pairs in a nonempty result respect this level's spacing"), A.Num() > 4 && Spaced(A, Gap));
        TestTrue(TEXT("Layer Bridson is repeatable for identical inputs"), SamePositions(A, B));
    }
    const FOasisSamplePoint First = F.Point(3, 3), Second = F.Point(6, 3);
    TArray<FOasisSamplePoint> Canopy, Shrub;
    OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, Gaps[0], 2, 16, 412, {First, Second}, {}, Canopy);
    OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, Gaps[1], 2, 16, 412, {First, Second}, {}, Shrub);
    TestTrue(TEXT("A 300 cm pair is too close for the canopy but is reused by the shrub level"),
        Canopy.Num() == 2 && Shrub.Num() == 2 && Canopy[1].Position != Second.Position && Shrub[1].Position == Second.Position);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CandidateReuseTest, "OasisEcology.V23.Levels.CandidateReuse", OasisV23Tests::Flags)
bool FOasisV23CandidateReuseTest::RunTest(const FString& Parameters)
{
    FFixture F;
    const FOasisSamplePoint Blocked = F.Point(3, 3), Free = F.Point(7, 5);
    TArray<FOasisSamplePoint> Points;
    OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, 130.f, 1, 16, 198,
        {Blocked, Free}, {Blocked.Position}, Points);
    TestTrue(TEXT("A free earlier-level candidate is reused as the first seed, without reusing an occupied stem"),
        Points.Num() == 1 && Points[0].Position == Free.Position);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CrossLevelCoexistenceTest, "OasisEcology.V23.Levels.CrossLevelCoexistence", OasisV23Tests::Flags)
bool FOasisV23CrossLevelCoexistenceTest::RunTest(const FString& Parameters)
{
    FFixture F(9, 9, 2);
    F.Profiles[0].V23.PlantLayer = EOasisV23Layer::Canopy;
    F.Profiles[1].V23.PlantLayer = EOasisV23Layer::Ground;
    F.Profiles[0].V23.ProjectionRadius = 250.f;
    const FOasisSamplePoint Canopy = F.Point(3, 3), Ground = F.Point(4, 4);
    TArray<FOasisSamplePoint> Points;
    OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[1].Eligible, 100.f, 1, 16, 919,
        {Canopy, Ground}, {Canopy.Position}, Points);
    F.Cache.Points[0].Add(Canopy);
    FOasisV23SpeciesField& GroundField = F.Cache.V23.Species[1];
    GroundField.Coverage.Init(1.f, GroundField.Coverage.Num());
    GroundField.KernelCoverage = GroundField.Coverage;
    TArray<uint8> Assigned;
    F.Classify({1}, Points, Assigned);
    const TArray<FOasisSamplePoint>& AcceptedGround = F.Cache.Points[1];
    const bool bPlacedSeparately = AcceptedGround.Num() == 1 && AcceptedGround[0].Position == Ground.Position;
    TestTrue(TEXT("Ground cover uses a separate stem underneath the canopy"), bPlacedSeparately);
    if (!bPlacedSeparately) return false;
    OasisVegetationCoverage::FGrid G;
    const FVector2D& GroundPosition = AcceptedGround[0].Position;
    F.Project({Instance(0, Canopy.Position.X, Canopy.Position.Y), Instance(1, GroundPosition.X, GroundPosition.Y)}, G, *this);
    const int32 Shared = G.OriginIndex(GroundPosition);
    TestTrue(TEXT("Distinct stems can share vertical ground/canopy projection"), G.Layers.IsValidIndex(Shared) && G.Layers[Shared] == 5 && G.Total[Shared] == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23NeutralKernelTest, "OasisEcology.V23.Kernel.Neutral", OasisV23Tests::Flags)
bool FOasisV23NeutralKernelTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    F.Cache.Points[0].Add(F.Point(5, 4));
    F.AddKernel(1, 0, EOasisV23KernelKind::Neutral);
    if (!F.Apply({0}, {1}, *this)) return false;
    const FOasisV23SpeciesField& R = F.Cache.V23.Species[1];
    TestTrue(TEXT("Neutral matrix entry leaves the entire coverage grid unchanged"), R.KernelCoverage == R.Coverage);
    TestTrue(TEXT("Neutral entry has no multiplier or coverage effect"), R.KernelInfluence[F.Index(5, 4)] == 0.f
        && R.PromotedCells == 0 && R.InhibitedCells == 0 && R.KernelMassAfter == R.KernelMassBefore);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23PromotionalKernelTest, "OasisEcology.V23.Kernel.Promotion", OasisV23Tests::Flags)
bool FOasisV23PromotionalKernelTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    F.Cache.Points[0].Add(F.Point(5, 4));
    F.AddKernel(1, 0, EOasisV23KernelKind::Promotion);
    if (!F.Apply({0}, {1}, *this)) return false;
    const FOasisV23SpeciesField& R = F.Cache.V23.Species[1];
    const int32 Center = F.Index(5, 4), Near = F.Index(6, 4), Edge = F.Index(9, 4);
    TestTrue(TEXT("Promotion is strongest at the source and falls off before compact support ends"),
        R.KernelCoverage[Center] > R.KernelCoverage[Near] && R.KernelCoverage[Near] > R.Coverage[Near]
        && R.KernelCoverage[Edge] == R.Coverage[Edge]);
    TestTrue(TEXT("Without normalization promotion only adds coverage"),
        R.PromotedCells > 0 && R.InhibitedCells == 0 && R.KernelMassAfter > R.KernelMassBefore);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23InhibitoryKernelTest, "OasisEcology.V23.Kernel.Inhibition", OasisV23Tests::Flags)
bool FOasisV23InhibitoryKernelTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    F.Cache.Points[0].Add(F.Point(5, 4));
    F.AddKernel(1, 0, EOasisV23KernelKind::Inhibition);
    if (!F.Apply({0}, {1}, *this)) return false;
    const FOasisV23SpeciesField& R = F.Cache.V23.Species[1];
    const int32 Center = F.Index(5, 4), Near = F.Index(6, 4), Edge = F.Index(9, 4);
    TestTrue(TEXT("Inhibition is strongest at the source and weakens with distance"),
        R.KernelCoverage[Center] < R.KernelCoverage[Near] && R.KernelCoverage[Near] < R.Coverage[Near]
        && R.KernelCoverage[Edge] == R.Coverage[Edge]);
    TestTrue(TEXT("Without normalization inhibition only removes coverage"),
        R.InhibitedCells > 0 && R.PromotedCells == 0 && R.KernelMassAfter < R.KernelMassBefore);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23InhibitPromoteKernelTest, "OasisEcology.V23.Kernel.ShortInhibitionLongPromotion", OasisV23Tests::Flags)
bool FOasisV23InhibitPromoteKernelTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    F.Cache.Points[0].Add(F.Point(5, 4));
    F.AddKernel(1, 0, EOasisV23KernelKind::InhibitPromote);
    if (!F.Apply({0}, {1}, *this)) return false;
    const FOasisV23SpeciesField& R = F.Cache.V23.Species[1];
    TestTrue(TEXT("Short-range samples are inhibited and the outer ring is promoted"),
        R.KernelInfluence[F.Index(6, 4)] < 0.f && R.KernelInfluence[F.Index(8, 4)] > 0.f);
    TestTrue(TEXT("The sign transition and the compact boundary are neutral"),
        FMath::IsNearlyZero(R.KernelInfluence[F.Index(7, 4)]) && FMath::IsNearlyZero(R.KernelInfluence[F.Index(9, 4)]));
    TestTrue(TEXT("Both ring types modify coverage"), R.InhibitedCells > 0 && R.PromotedCells > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23KernelMatrixTest, "OasisEcology.V23.Kernel.DirectedSpeciesMatrix", OasisV23Tests::Flags)
bool FOasisV23KernelMatrixTest::RunTest(const FString& Parameters)
{
    FFixture F(15, 9, 4);
    const int32 West = F.Index(3, 4), East = F.Index(11, 4);
    F.Cache.Points[0].Add(F.Point(3, 4));
    F.Cache.Points[1].Add(F.Point(11, 4));
    F.AddKernel(2, 0, EOasisV23KernelKind::Promotion);
    F.AddKernel(2, 1, EOasisV23KernelKind::Inhibition);
    F.AddKernel(3, 1, EOasisV23KernelKind::Promotion);
    if (!F.Apply({0, 1}, {0, 2, 3}, *this)) return false;
    const auto& R = F.Cache.V23.Species;
    TestTrue(TEXT("Two source columns can produce opposite effects on the same target row"),
        R[2].KernelInfluence[West] > 0.f && R[2].KernelInfluence[East] < 0.f);
    TestTrue(TEXT("An unconfigured column has no effect and another row can invert the same source"),
        R[3].KernelInfluence[West] == 0.f && R[3].KernelInfluence[East] > 0.f);
    TestTrue(TEXT("Interactions are directed, not implicit or symmetric"), R[0].KernelCoverage == R[0].Coverage);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23KernelNormalizationTest, "OasisEcology.V23.Kernel.Normalization", OasisV23Tests::Flags)
bool FOasisV23KernelNormalizationTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 2);
    F.Cache.Points[0].Add(F.Point(5, 4));
    F.AddKernel(1, 0, EOasisV23KernelKind::Inhibition);
    FOasisV23SpeciesField& R = F.Cache.V23.Species[1];
    R.Coverage.Init(.96f, F.Cache.Terrain.ValidMask.Num());
    const int32 Invalid = F.Index(2, 2), Water = F.Index(3, 3), Ineligible = F.Index(7, 4), Center = F.Index(5, 4);
    F.Cache.Terrain.ValidMask[Invalid] = 0;
    F.Cache.Terrain.WaterMask[Water] = 1;
    R.Eligible[Ineligible] = 0.f;
    if (!F.Apply({0}, {1}, *this)) return false;
    const double Raw = R.KernelMassAfter;
    F.Settings.bNormalizeKernel = true;
    if (!F.Apply({0}, {1}, *this)) return false;
    bool bBounded = true, bSaturated = false;
    double RasterMass = 0.;
    for (float C : R.KernelCoverage)
    {
        bBounded &= FMath::IsFinite(C) && C >= 0.f && C <= 1.f;
        bSaturated |= C == 1.f;
        RasterMass += C;
    }
    TestTrue(TEXT("Normalization restores the measured grid mass even with saturated cells"),
        Raw < R.KernelMassBefore && FMath::Abs(RasterMass - R.KernelMassBefore) < .001 && bBounded && bSaturated);
    TestTrue(TEXT("Mass conservation cannot introduce coverage on invalid, water, or ineligible cells"),
        R.KernelCoverage[Invalid] == 0.f && R.KernelCoverage[Water] == 0.f && R.KernelCoverage[Ineligible] == 0.f
        && R.KernelCoverage[Center] < R.Coverage[Center]);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23DeterministicKernelTest, "OasisEcology.V23.Kernel.DeterministicUpdate", OasisV23Tests::Flags)
bool FOasisV23DeterministicKernelTest::RunTest(const FString& Parameters)
{
    FFixture F(13, 9, 3);
    F.Settings.bNormalizeKernel = true;
    F.Cache.Points[0] = {F.Point(4, 4), F.Point(6, 4)};
    F.Cache.Points[1] = {F.Point(5, 4), F.Point(7, 4)};
    F.AddKernel(2, 0, EOasisV23KernelKind::Promotion);
    F.AddKernel(2, 1, EOasisV23KernelKind::Inhibition);
    if (!F.Apply({0, 1}, {2}, *this)) return false;
    const FOasisV23SpeciesField First = F.Cache.V23.Species[2];
    if (!F.Apply({0, 1}, {2}, *this)) return false;
    const FOasisV23SpeciesField& Again = F.Cache.V23.Species[2];
    TestTrue(TEXT("Updating a second time neither accumulates effects nor changes any cell"),
        First.KernelCoverage == Again.KernelCoverage && First.KernelInfluence == Again.KernelInfluence
        && First.KernelMassAfter == Again.KernelMassAfter && First.PromotedCells + First.InhibitedCells > 0);
    F.Settings.bEnableDeformationKernel = false;
    if (!F.Apply({0, 1}, {2}, *this)) return false;
    TestTrue(TEXT("Turning the kernel off restores the undeformed grid"), Again.KernelCoverage == Again.Coverage);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23CanopyProjectionTest, "OasisEcology.V23.Projection.Canopy", OasisV23Tests::Flags)
bool FOasisV23CanopyProjectionTest::RunTest(const FString& Parameters)
{
    FFixture F(9, 9);
    F.Profiles[0].V23.PlantLayer = EOasisV23Layer::Canopy;
    F.Profiles[0].V23.ProjectionRadius = 55.f;
    OasisVegetationCoverage::FGrid Small, Scaled;
    F.Project({Instance(0, 350.f, 350.f)}, Small, *this);
    F.Project({Instance(0, 350.f, 350.f, 2.f)}, Scaled, *this);
    TestEqual(TEXT("Unscaled canopy covers one pixel"), MaskCount(Small.Total), 1);
    TestEqual(TEXT("Scaled canopy covers the center and the four axial neighbors"), MaskCount(Scaled.Total), 5);
    const int32 I = Scaled.OriginIndex(FVector2D(350.f, 350.f));
    TestTrue(TEXT("Canopy uses only the canopy bit"), Scaled.Layers.IsValidIndex(I) && Scaled.Layers[I] == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23ShrubProjectionTest, "OasisEcology.V23.Projection.Shrub", OasisV23Tests::Flags)
bool FOasisV23ShrubProjectionTest::RunTest(const FString& Parameters)
{
    FFixture F(9, 9);
    F.Profiles[0].V23.PlantLayer = EOasisV23Layer::Shrub;
    OasisVegetationCoverage::FGrid On, Off;
    const TArray<FOasisInstanceData> Plants = {Instance(0, 350.f, 350.f)};
    F.Project(Plants, On, *this);
    F.Settings.bEnableShrubCoverage = false;
    F.Project(Plants, Off, *this);
    const int32 I = On.OriginIndex(FVector2D(350.f, 350.f));
    TestTrue(TEXT("Shrub has an independent layer and species mask"), On.Layers.IsValidIndex(I) && On.Layers[I] == 2
        && On.Species.Num() == 1 && MaskCount(On.Species[0]) == 5);
    TestEqual(TEXT("Disabling shrubs removes their coverage"), MaskCount(Off.Total), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23GroundCoverProjectionTest, "OasisEcology.V23.Projection.GroundCover", OasisV23Tests::Flags)
bool FOasisV23GroundCoverProjectionTest::RunTest(const FString& Parameters)
{
    FFixture F(9, 9);
    F.Profiles[0].V23.PlantLayer = EOasisV23Layer::Ground;
    F.Profiles[0].V23.ProjectionRadius = 45.f;
    OasisVegetationCoverage::FGrid Edge, G;
    F.Project({Instance(0, 0.f, 350.f)}, Edge, *this);
    F.Project({Instance(0, 0.f, 350.f), Instance(0, 50.f, 350.f)}, G, *this);
    TestEqual(TEXT("A footprint clipped before reaching the first pixel center contributes nothing"), MaskCount(Edge.Total), 0);
    TestEqual(TEXT("The footprint reaching the center contributes one pixel"), MaskCount(G.Total), 1);
    const int32 I = G.OriginIndex(FVector2D(50.f, 350.f));
    TestTrue(TEXT("Ground cover uses its own bit"), G.Layers.IsValidIndex(I) && G.Layers[I] == 4);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23UnionCoverageTest, "OasisEcology.V23.Projection.UnionCoverage", OasisV23Tests::Flags)
bool FOasisV23UnionCoverageTest::RunTest(const FString& Parameters)
{
    FFixture F(9, 9, 3);
    F.Profiles[0].V23.PlantLayer = EOasisV23Layer::Canopy;
    F.Profiles[1].V23.PlantLayer = EOasisV23Layer::Shrub;
    F.Profiles[2].V23.PlantLayer = EOasisV23Layer::Ground;
    OasisVegetationCoverage::FGrid G;
    F.Project({Instance(0, 350.f, 350.f), Instance(0, 350.f, 350.f), Instance(1, 450.f, 350.f), Instance(2, 350.f, 350.f)}, G, *this);
    if (G.Species.Num() != 3) return false;
    for (const auto& Species : G.Species) TestEqual(TEXT("Repeat and overlapping crowns do not inflate each species mask"), MaskCount(Species), 5);
    TestEqual(TEXT("Union is the eight distinct ground pixels, not the sum of the three layers"), MaskCount(G.Total), 8);
    const int32 I = G.OriginIndex(FVector2D(350.f, 350.f));
    TestTrue(TEXT("Intersection retains all three layer bits and one union hit"), G.Layers.IsValidIndex(I) && G.Layers[I] == 7 && G.Total[I] == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOasisV23PermanentWaterExclusionTest, "OasisEcology.V23.Projection.PermanentWaterExclusion", OasisV23Tests::Flags)
bool FOasisV23PermanentWaterExclusionTest::RunTest(const FString& Parameters)
{
    FFixture F(11, 11);
    F.Settings.CoverageGridResolution = 50.f;
    F.Profiles[0].V23.ProjectionRadius = 650.f;
    F.Cache.Terrain.WaterMask[F.Index(7, 7)] = 1;
    F.Cache.Terrain.ValidMask[F.Index(3, 3)] = 0;
    F.AddWaterShape(FVector2D(425.f, 425.f), 54.f);
    OasisVegetationCoverage::FGrid G;
    F.Project({Instance(0, 475.f, 575.f)}, G, *this);
    int32 RasterWater = 0, VectorWater = 0, Invalid = 0;
    bool bNonLandUncovered = true;
    for (int32 I = 0; I < G.Surface.Num(); ++I)
    {
        if (G.Surface[I] != OasisVegetationCoverage::Land) bNonLandUncovered &= G.Total[I] == 0 && G.Layers[I] == 0;
        if (G.Surface[I] == OasisVegetationCoverage::Water)
        {
            if (G.TerrainCells[I] == F.Index(7, 7)) ++RasterWater;
            else ++VectorWater;
        }
        Invalid += G.Surface[I] == OasisVegetationCoverage::Invalid;
    }
    TestTrue(TEXT("Both water representations and terrain holes clip a nonempty projection"),
        RasterWater > 0 && VectorWater > 0 && Invalid > 0 && MaskCount(G.Total) > 0 && bNonLandUncovered);
    TArray<FOasisSamplePoint> Sampled;
    FOasisSamplePoint Water = F.Point(4, 4);
    Water.Position = FVector2D(425.f, 425.f);
    OasisDistribution::SampleLevel(F.Cache.Terrain, F.Cache.Environment, F.Cache.V23.Species[0].Eligible, 100.f, 1, 16, 712,
        {Water, F.Point(7, 7), F.Point(5, 7)}, {}, Sampled);
    TestTrue(TEXT("Placement rejects vector water and raster water before using the valid seed"), Sampled.Num() == 1 && Sampled[0].Position == F.Point(5, 7).Position);
    return true;
}
#endif
