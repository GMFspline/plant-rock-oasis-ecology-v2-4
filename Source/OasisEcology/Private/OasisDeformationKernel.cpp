#include "OasisDeformationKernel.h"
#include "OasisDistribution.h"
#include "OasisSpeciesProfile.h"
#include "OasisTerrainData.h"
#include "OasisV23.h"
#include "HAL/PlatformTime.h"

namespace OasisV23
{
namespace
{
    using namespace OasisDistribution::Private;

    constexpr float MinMultiplier = .125f;
    constexpr float MaxMultiplier = 3.f;

    struct FCompactKernel
    {
        explicit FCompactKernel(const FOasisV23Kernel& K)
            : Kind(K.Kind), Radius(Bound(K.Radius, 0.f, 10000.f, 0.f)), Falloff(Bound(K.Falloff, .25f, 8.f, 1.5f)),
              Promotion(Bound(K.Promotion, 0.f, 2.f, 0.f)), Inhibition(Bound(K.Inhibition, 0.f, 1.f, 0.f)) {}

        bool IsActive() const
        {
            return Radius > 0.f && ((Kind == EOasisV23KernelKind::Promotion && Promotion > 0.f)
                || (Kind == EOasisV23KernelKind::Inhibition && Inhibition > 0.f)
                || (Kind == EOasisV23KernelKind::InhibitPromote && (Promotion > 0.f || Inhibition > 0.f)));
        }

        float Evaluate(float T) const
        {
            switch (Kind)
            {
            case EOasisV23KernelKind::Promotion:
                return 1.f + Promotion * FMath::Pow(1.f - T, Falloff);
            case EOasisV23KernelKind::Inhibition:
                return FMath::Max(MinMultiplier, 1.f - Inhibition * FMath::Pow(1.f - T, Falloff));
            case EOasisV23KernelKind::InhibitPromote:
                if (T < .5f) return FMath::Max(MinMultiplier, 1.f - Inhibition * FMath::Pow(1.f - 2.f * T, Falloff));
                return 1.f + Promotion * (1.f - FMath::Pow(FMath::Abs(4.f * T - 3.f), Falloff));
            default:
                return 1.f;
            }
        }

        EOasisV23KernelKind Kind;
        float Radius, Falloff, Promotion, Inhibition;
    };

    // Restore the coverage sum while keeping every cell in [0,1]. A simple ratio cannot
    // preserve mass if scaling saturates some cells; the capped sum is monotone in scale.
    double NormalizationScale(const TArray<float>& Raw, double Desired, double Total, float MaxRaw)
    {
        if (Desired <= 0. || Total <= 0.) return 1.;
        double Low = Desired / Total;
        if (MaxRaw * Low <= 1.) return Low;
        double High = 1. / MinMultiplier;
        for (int32 Iteration = 0; Iteration < 24; ++Iteration)
        {
            const double Scale = .5 * (Low + High);
            double Mass = 0.;
            for (float V : Raw) Mass += FMath::Min(1., V * Scale);
            if (Mass < Desired) Low = Scale;
            else High = Scale;
        }
        return .5 * (Low + High);
    }
}

float KernelMultiplier(const FOasisV23Kernel& Kernel, float Distance)
{
    const FCompactKernel K(Kernel);
    if (!K.IsActive() || !FMath::IsFinite(Distance) || Distance < 0.f || Distance >= K.Radius) return 1.f;
    return K.Evaluate(Distance / K.Radius);
}

void ApplyKernel(const FOasisTerrainData& T, const TArray<FOasisSpeciesProfile>& Profiles,
    const TArray<TArray<FOasisSamplePoint>>& Points, const TArray<int32>& Sources, const TArray<int32>& Targets,
    const FOasisV23Settings& Settings, FOasisV23Result& Result)
{
    const double Start = FPlatformTime::Seconds();
    const int32 Count = CellCount(T);
    const float LogMin = FMath::Loge(MinMultiplier), LogMax = FMath::Loge(MaxMultiplier);
    TArray<int32> ActiveSources;
    if (Settings.bEnableDeformationKernel)
    {
        for (int32 Source : Sources)
            if (Profiles.IsValidIndex(Source) && Points.IsValidIndex(Source) && Points[Source].Num()) ActiveSources.AddUnique(Source);
    }
    for (int32 Target : Targets)
    {
        if (!Profiles.IsValidIndex(Target) || !Result.Species.IsValidIndex(Target)) continue;
        auto& F = Result.Species[Target];
        F.KernelCoverage.Reset();
        F.KernelInfluence.Reset();
        F.PromotedCells = F.InhibitedCells = 0;
        F.KernelMassBefore = F.KernelMassRaw = F.KernelMassAfter = 0.;
        if (!Count || F.Coverage.Num() != Count) continue;
        F.KernelCoverage.SetNumUninitialized(Count);
        // Use the output as temporary log-multiplier storage, so overlapping opposite
        // interactions cancel before the final bound instead of depending on clamp order.
        F.KernelInfluence.Init(0.f, Count);
        const bool bHasEligibility = F.Eligible.Num() == Count;
        const auto IsEligible = [&](int32 Cell)
        {
            return T.ValidMask[Cell] && !(T.WaterMask.IsValidIndex(Cell) && T.WaterMask[Cell])
                && (!bHasEligibility || F.Eligible[Cell] > 0.f);
        };
        const auto& Kernels = Profiles[Target].V23.Kernels;
        for (int32 Source : ActiveSources)
        {
            if (Source == Target) continue;
            const FName Name = Profiles[Source].SpeciesName;
            for (const auto& Description : Kernels)
            {
                if (Description.SourceSpecies != Name) continue;
                const FCompactKernel K(Description);
                if (!K.IsActive()) continue;
                const double Reach = double(K.Radius) / T.CellSize, ReachSquared = Reach * Reach;
                for (const FOasisSamplePoint& Point : Points[Source])
                {
                    if (!FMath::IsFinite(Point.Position.X) || !FMath::IsFinite(Point.Position.Y)) continue;
                    const double GX = (double(Point.Position.X) - T.WorldOrigin.X) / T.CellSize;
                    const double GY = (double(Point.Position.Y) - T.WorldOrigin.Y) / T.CellSize;
                    if (GX + Reach < 0. || GY + Reach < 0. || GX - Reach > T.Width - 1 || GY - Reach > T.Height - 1) continue;
                    const int32 X0 = FMath::CeilToInt(float(FMath::Max(0., GX - Reach)));
                    const int32 X1 = FMath::FloorToInt(float(FMath::Min(double(T.Width - 1), GX + Reach)));
                    const int32 Y0 = FMath::CeilToInt(float(FMath::Max(0., GY - Reach)));
                    const int32 Y1 = FMath::FloorToInt(float(FMath::Min(double(T.Height - 1), GY + Reach)));
                    for (int32 Y = Y0; Y <= Y1; ++Y)
                    {
                        const double DY2 = FMath::Square(Y - GY);
                        for (int32 X = X0; X <= X1; ++X)
                        {
                            const int32 Cell = Y * T.Width + X;
                            const double D2 = FMath::Square(X - GX) + DY2;
                            if (D2 >= ReachSquared || !(F.Coverage[Cell] > 0.f) || !IsEligible(Cell)) continue;
                            const float D = FMath::Min(1.f, FMath::Sqrt(float(D2 / ReachSquared)));
                            F.KernelInfluence[Cell] += FMath::Loge(K.Evaluate(D));
                        }
                    }
                }
            }
        }

        double UncappedMass = 0.;
        float MaxRaw = 0.f;
        for (int32 Cell = 0; Cell < Count; ++Cell)
        {
            const float Base = IsEligible(Cell) ? Bound(F.Coverage[Cell], 0.f, 1.f, 0.f) : 0.f;
            const float Multiplier = FMath::Exp(FMath::Clamp(F.KernelInfluence[Cell], LogMin, LogMax));
            const float Raw = Base * Multiplier;
            const float Capped = FMath::Min(1.f, Raw);
            F.KernelInfluence[Cell] = Multiplier - 1.f;
            F.KernelCoverage[Cell] = Raw;
            F.KernelMassBefore += Base;
            F.KernelMassRaw += Capped;
            UncappedMass += Raw;
            MaxRaw = FMath::Max(MaxRaw, Raw);
            if (Capped > Base + SMALL_NUMBER) ++F.PromotedCells;
            if (Capped < Base - SMALL_NUMBER) ++F.InhibitedCells;
        }
        const double Scale = Settings.bNormalizeKernel && (F.PromotedCells || F.InhibitedCells)
            ? NormalizationScale(F.KernelCoverage, F.KernelMassBefore, UncappedMass, MaxRaw) : 1.;
        for (float& Value : F.KernelCoverage)
        {
            Value = float(FMath::Min(1., Value * Scale));
            F.KernelMassAfter += Value;
        }
    }
    Result.KernelSeconds += FPlatformTime::Seconds() - Start;
}
}
