#include "OasisDistribution.h"
#include "OasisEnvironmentField.h"
#include "OasisHabitat.h"
#include "OasisSpeciesProfile.h"
#include "OasisTerrainData.h"
#include "Math/RandomStream.h"

namespace OasisDistribution
{
namespace Private
{
    float Bound(float Value, float Min, float Max, float Fallback)
    {
        return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Fallback;
    }

    int32 CellCount(const FOasisTerrainData& T)
    {
        const int64 Count = int64(T.Width) * T.Height;
        return T.Width >= 2 && T.Height >= 2 && Count <= 4000000 && Count == T.ValidMask.Num()
            && FMath::IsFinite(T.CellSize) && T.CellSize > 0.f
            && FMath::IsFinite(T.WorldOrigin.X) && FMath::IsFinite(T.WorldOrigin.Y)
            && FMath::IsFinite(T.WorldOrigin.X + T.Width * T.CellSize)
            && FMath::IsFinite(T.WorldOrigin.Y + T.Height * T.CellSize) ? int32(Count) : 0;
    }

    uint32 Mix(uint32 Value)
    {
        Value ^= Value >> 16;
        Value *= 0x7feb352du;
        Value ^= Value >> 15;
        Value *= 0x846ca68bu;
        return Value ^ (Value >> 16);
    }

    uint32 SpeciesSeed(int32 Seed, FName Name, uint32 Stage)
    {
        uint32 Hash = uint32(Seed) ^ Stage;
        // Do not use FName's process-local indices for deterministic generation.
        for (TCHAR C : Name.ToString().ToLower()) Hash = (Hash ^ uint32(C)) * 16777619u;
        return Mix(Hash);
    }

    FVector2D SlopeRange(const FOasisSpeciesProfile& P)
    {
        const float Min = Bound(P.MinSlopeDegrees, 0.f, 90.f, 0.f);
        const float Max = Bound(P.MaxSlopeDegrees, 0.f, 90.f, 28.f);
        return FVector2D(FMath::Min(Min, Max), FMath::Max(Min, Max));
    }

    float ClusterAspect(const FOasisSpeciesProfile& P) { return Bound(P.ClusterAspect, .1f, 1.f, .65f); }
    float FloodLimit(const FOasisSpeciesProfile& P) { return Bound(P.FloodTolerance, 0.f, 1.f, .55f); }
    float SuitabilityLimit(const FOasisSpeciesProfile& P) { return Bound(P.MinSuitability, 0.f, 1.f, .1f); }

    FClusterKernel::FClusterKernel(const FOasisClusterCenter& InCenter, float Aspect)
        : Center(InCenter), MinorRadius(InCenter.Radius * Aspect)
    {
        FMath::SinCos(&Sin, &Cos, Center.Rotation);
        InvMajor = 1.f / Center.Radius;
        InvMinor = 1.f / MinorRadius;
    }

    float FClusterKernel::Influence(const FVector2D& Position) const
    {
        const FVector2D Delta = Position - Center.Position;
        const float U = (Delta.X * Cos + Delta.Y * Sin) * InvMajor;
        const float V = (Delta.Y * Cos - Delta.X * Sin) * InvMinor;
        const float R2 = U * U + V * V;
        constexpr float Edge = .10539922f; // exp(-2.25)
        return R2 < 1.f ? Center.Strength * (FMath::Exp(-2.25f * R2) - Edge) / (1.f - Edge) : 0.f;
    }
}
}

namespace
{
    using namespace OasisDistribution::Private;

    FVector2D Range(const FVector2D& Value, float Min, float Max, const FVector2D& Fallback)
    {
        const float A = Bound(Value.X, Min, Max, Fallback.X);
        const float B = Bound(Value.Y, Min, Max, Fallback.Y);
        return FVector2D(FMath::Min(A, B), FMath::Max(A, B));
    }

    float ValueAt(const TArray<float>& Map, int32 Index, float Fallback)
    {
        return Map.IsValidIndex(Index) && FMath::IsFinite(Map[Index]) ? Map[Index] : Fallback;
    }

    float Gaussian(float X, float Optimum, float Tolerance)
    {
        return FMath::Exp(-.5f * FMath::Square((X - Optimum) / Tolerance));
    }

    float DistanceToRange(float X, const FVector2D& R)
    {
        return FMath::Max(0.f, FMath::Max(R.X - X, X - R.Y));
    }

    float LatticeValue(int32 X, int32 Y, uint32 Seed)
    {
        return float(Mix(Seed ^ (uint32(X) * 0x8da6b343u) ^ (uint32(Y) * 0xd8163841u)) >> 8) / 16777215.f;
    }

    float ValueNoise(const FVector2D& P, uint32 Seed)
    {
        const int32 IX = FMath::FloorToInt(P.X), IY = FMath::FloorToInt(P.Y);
        const float X = P.X - IX, Y = P.Y - IY;
        // Cubic fade is continuous, including its first derivative, across lattice cells.
        return FMath::BiLerp(LatticeValue(IX, IY, Seed), LatticeValue(IX + 1, IY, Seed),
            LatticeValue(IX, IY + 1, Seed), LatticeValue(IX + 1, IY + 1, Seed),
            X * X * (3.f - 2.f * X), Y * Y * (3.f - 2.f * Y));
    }

    // Cumulative tree permits exact weighted draws without replacement, without a full sort
    // or rebuilding a grid-sized distribution after every center.
    struct FCenterWeights
    {
        TArray<float> Weights;
        TArray<double> Tree;
        double Total = 0.0;

        FCenterWeights(const TArray<float>& Suitability, float Minimum, float Gamma)
        {
            const int32 Size = Suitability.Num();
            Weights.SetNumUninitialized(Size);
            Tree.Init(0.0, Size + 1);
            for (int32 I = 1; I <= Size; ++I)
            {
                const float S = Suitability[I - 1];
                const float W = S > 0.f && S >= Minimum ? FMath::Pow(S, Gamma) : 0.f;
                Weights[I - 1] = W;
                Total += W;
                Tree[I] += W;
                const int32 Parent = I + (I & -I);
                if (Parent <= Size) Tree[Parent] += Tree[I];
            }
        }

        int32 Draw(float Fraction) const
        {
            if (Total <= 0.0) return INDEX_NONE;
            double Target = Fraction * Total;
            int32 Index = 0;
            int32 Step = 1;
            while (Step <= Weights.Num() / 2) Step *= 2;
            for (; Step; Step /= 2)
            {
                const int32 Next = Index + Step;
                if (Next < Tree.Num() && Tree[Next] <= Target)
                {
                    Index = Next;
                    Target -= Tree[Next];
                }
            }
            return Weights.IsValidIndex(Index) && Weights[Index] > 0.f ? Index : INDEX_NONE;
        }

        void Remove(int32 Index)
        {
            const float W = Weights[Index];
            if (W <= 0.f) return;
            Weights[Index] = 0.f;
            Total -= W;
            for (int32 I = Index + 1; I < Tree.Num(); I += I & -I) Tree[I] -= W;
        }
    };

    void BuildCenters(const FOasisTerrainData& T, const FOasisEnvironmentField& E, const FOasisSpeciesProfile& P,
        uint32 Seed, FOasisSpeciesField& F)
    {
        const int32 Count = FMath::Clamp(P.ClusterCount, 0, 128);
        if (Count == 0) return;
        const float Gamma = Bound(P.CenterGamma, .1f, 8.f, 2.f);
        const float ShoreAlign = Bound(P.ShoreAlignment, 0.f, 1.f, 0.f);
        const float Separation = Bound(P.MinClusterSeparation, 0.f, 200000.f, 600.f) / T.CellSize;
        const FVector2D Radius = Range(P.ClusterRadiusRange, 10.f, 200000.f, FVector2D(650.f, 1500.f));
        FRandomStream Random(static_cast<int32>(Seed));
        FCenterWeights Weights(F.Suitability, SuitabilityLimit(P), Gamma);
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 Index = Weights.Draw(Random.FRand());
            if (Index == INDEX_NONE) break;
            FOasisClusterCenter C;
            C.Position = T.Position(Index);
            C.Radius = Random.FRandRange(Radius.X, Radius.Y);
            C.Strength = Random.FRandRange(.72f, 1.f);
            C.Rotation = Random.FRandRange(-PI, PI);
            if (ShoreAlign > 0.f && E.ShoreTangent.IsValidIndex(Index) && ValueAt(E.WaterDistance, Index, -1.f) >= 0.f)
            {
                const FVector2D Tangent = E.ShoreTangent[Index];
                if (Tangent.SizeSquared() > SMALL_NUMBER)
                {
                    float Turn = FMath::UnwindRadians(FMath::Atan2(Tangent.Y, Tangent.X) - C.Rotation);
                    // Ellipses have an axis, not a directed heading; use the shorter turn.
                    if (Turn > PI * .5f) Turn -= PI;
                    if (Turn < -PI * .5f) Turn += PI;
                    C.Rotation += Turn * ShoreAlign;
                }
            }
            F.Centers.Add(C);
            Weights.Remove(Index);
            if (Separation <= 0.f) continue;

            const int32 CX = Index % T.Width, CY = Index / T.Width;
            const int32 Cells = FMath::CeilToInt(FMath::Min(Separation, float(FMath::Max(T.Width, T.Height))));
            const float R2 = FMath::Square(Separation);
            for (int32 Y = FMath::Max(0, CY - Cells); Y <= FMath::Min(T.Height - 1, CY + Cells); ++Y)
                for (int32 X = FMath::Max(0, CX - Cells); X <= FMath::Min(T.Width - 1, CX + Cells); ++X)
                    if (FMath::Square(float(X - CX)) + FMath::Square(float(Y - CY)) < R2) Weights.Remove(Y * T.Width + X);
        }
    }
}

void OasisDistribution::BuildSuitability(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisSpeciesProfile& P, FOasisSpeciesField& F, const FOasisHabitatData* Habitat)
{
    const int32 Count = CellCount(T);
    const bool bUseHabitat = Habitat && Habitat->Cells.Num() == Count;
    F.Density.Reset();
    F.Centers.Reset();
    F.Suitability.Reset();
    F.Suitability.Init(0.f, Count);
    const FVector2D Slopes = SlopeRange(P);
    const float FloodLimitValue = FloodLimit(P);
    const FVector2D Flood = Range(P.FloodingRange, 0.f, 1.f, FVector2D(0.f, .25f));
    const FVector2D Sun = Range(P.SolarExposureRange, 0.f, 1.f, FVector2D(0.f, 1.f));
    const FVector2D Water = Range(P.WaterDistanceRange, 0.f, 200000.f, FVector2D(0.f, 2500.f));
    const float WaterFalloff = Bound(P.WaterDistanceFalloff, 1.f, 200000.f, 2200.f);
    const float WaterWeight = Bound(P.WaterAffinity, 0.f, 1.f, .45f);
    const float DrainageWeight = Bound(P.PoorDrainageSensitivity, 0.f, 1.f, .2f);
    const float MoistureOpt = Bound(P.MoistureOptimum, 0.f, 1.f, .47f);
    const float MoistureTol = Bound(P.MoistureTolerance, .01f, 1.f, .28f);
    const float SaltOpt = Bound(P.SalinityOptimum, 0.f, 1.f, .25f);
    const float SaltTol = Bound(P.SalinityTolerance, .01f, 1.f, .3f);
    const float GroundOpt = Bound(P.GroundwaterPreference, 0.f, 1.f, .5f);
    const float GroundTol = Bound(P.GroundwaterTolerance, .01f, 1.f, .75f);
    const float FloodOpt = .5f * (Flood.X + Flood.Y);
    const float FloodTol = FMath::Max(.04f, (Flood.Y - Flood.X) * .65f);
    const float SlopeTol = FMath::Max(1.f, (Slopes.Y - Slopes.X) * .65f);

    for (int32 I = 0; I < Count; ++I)
    {
        if (!T.ValidMask[I] || (!P.bAllowPermanentWater && T.WaterMask.IsValidIndex(I) && T.WaterMask[I])) continue;
        const float D = ValueAt(E.WaterDistance, I, -1.f);
        const float Slope = ValueAt(T.SlopeMap, I, 0.f);
        const float Flooding = ValueAt(E.Flooding, I, 0.f);
        if ((D < 0.f && P.bRequireWaterSource) || Flooding > FloodLimitValue || Slope < Slopes.X || Slope > Slopes.Y) continue;
        const float Groundwater = ValueAt(E.GroundwaterPotential, I, 0.f);
        const float Moisture = ValueAt(E.Moisture, I, 0.f);
        const float Salt = ValueAt(E.Salinity, I, 0.f);
        const float Light = ValueAt(E.SolarExposure, I, .5f);
        const float Drainage = Bound(ValueAt(E.PoorDrainage, I, 0.f), 0.f, 1.f, 0.f);
        const float NearWater = D < 0.f ? 0.f : Gaussian(DistanceToRange(D, Water), 0.f, WaterFalloff);
        const float S = Gaussian(Moisture, MoistureOpt, MoistureTol) * Gaussian(Salt, SaltOpt, SaltTol)
            * Gaussian(Groundwater, GroundOpt, GroundTol) * Gaussian(Flooding, FloodOpt, FloodTol)
            * Gaussian(Slope, Slopes.X, SlopeTol);
        F.Suitability[I] = S * FMath::Lerp(1.f, NearWater, WaterWeight)
            * Gaussian(DistanceToRange(Light, Sun), 0.f, .35f) * (1.f - DrainageWeight * Drainage);
        if (bUseHabitat) F.Suitability[I] *= OasisHabitat::Modifier(Habitat->Cells[I], P.HabitatPreferences);
    }
}

void OasisDistribution::BuildDensity(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisSpeciesProfile& P, int32 Seed, FOasisSpeciesField& F)
{
    const int32 Count = CellCount(T);
    F.Density.Reset();
    F.Centers.Reset();
    if (!Count || F.Suitability.Num() != Count) return;
    F.Density.Init(0.f, Count);
    const float Base = Bound(P.BaseDensity, 0.f, 1.f, .8f);
    const float Background = Bound(P.BackgroundDensity, 0.f, 1.f, .25f);
    const float Alpha = Bound(P.DensityAlpha, .1f, 8.f, 1.25f);
    const float Beta = Bound(P.DensityBeta, .1f, 8.f, 1.f);
    const float Minimum = SuitabilityLimit(P);
    const float Aspect = ClusterAspect(P);
    const float NoiseWeight = Bound(P.NoiseWeight, 0.f, 1.f, .6f);
    const float NoiseThreshold = Bound(P.NoiseThreshold, 0.f, .95f, .2f);
    const float MinWavelength = 2.f * T.CellSize;
    const float NoiseScale = FMath::Max(MinWavelength, Bound(P.NoiseScale, 1.f, 200000.f, 2600.f));
    const int32 Octaves = FMath::Clamp(P.NoiseOctaves, 1, 6);
    const uint32 NoiseSeed = SpeciesSeed(Seed, P.SpeciesName, 0xd1ea92cbu);
    BuildCenters(T, E, P, SpeciesSeed(Seed, P.SpeciesName, 0x823b44f1u), F);
    if (Base <= 0.f) return;

    // Use the density storage as scratch for the strongest overlapping cluster response.
    for (const FOasisClusterCenter& C : F.Centers)
    {
        const FClusterKernel Kernel(C, Aspect);
        const float ExtentX = FMath::Sqrt(FMath::Square(C.Radius * Kernel.Cos) + FMath::Square(Kernel.MinorRadius * Kernel.Sin));
        const float ExtentY = FMath::Sqrt(FMath::Square(C.Radius * Kernel.Sin) + FMath::Square(Kernel.MinorRadius * Kernel.Cos));
        const float GX = (C.Position.X - T.WorldOrigin.X) / T.CellSize, GY = (C.Position.Y - T.WorldOrigin.Y) / T.CellSize;
        const float RX = FMath::Min(ExtentX / T.CellSize, float(T.Width));
        const float RY = FMath::Min(ExtentY / T.CellSize, float(T.Height));
        const int32 X0 = FMath::Max(0, FMath::FloorToInt(GX - RX));
        const int32 X1 = FMath::Min(T.Width - 1, FMath::CeilToInt(GX + RX));
        const int32 Y0 = FMath::Max(0, FMath::FloorToInt(GY - RY));
        const int32 Y1 = FMath::Min(T.Height - 1, FMath::CeilToInt(GY + RY));
        for (int32 Y = Y0; Y <= Y1; ++Y)
            for (int32 X = X0; X <= X1; ++X)
            {
                const int32 I = Y * T.Width + X;
                if (F.Suitability[I] > 0.f && F.Suitability[I] >= Minimum)
                    F.Density[I] = FMath::Max(F.Density[I], Kernel.Influence(T.Position(I)));
            }
    }

    for (int32 I = 0; I < Count; ++I)
    {
        const float S = F.Suitability[I];
        if (S <= 0.f || S < Minimum) continue;
        const float C = FMath::Lerp(Background, 1.f, F.Density[I]);
        float N = 1.f;
        if (NoiseWeight > 0.f)
        {
            const FVector2D Local((I % T.Width) * T.CellSize, (I / T.Width) * T.CellSize);
            float Scale = NoiseScale, Weight = 1.f, Sum = 0.f, WeightSum = 0.f;
            for (int32 O = 0; O < Octaves && Scale >= MinWavelength; ++O)
            {
                Sum += Weight * ValueNoise(Local / Scale, Mix(NoiseSeed + uint32(O)));
                WeightSum += Weight;
                Scale *= .5f;
                Weight *= .5f;
            }
            const float Pattern = Bound((Sum / WeightSum - NoiseThreshold) / (1.f - NoiseThreshold), 0.f, 1.f, 0.f);
            N = FMath::Lerp(1.f, Pattern, NoiseWeight);
        }
        F.Density[I] = FMath::Clamp(Base * FMath::Pow(S, Alpha) * FMath::Pow(C, Beta) * N, 0.f, 1.f);
    }
}
