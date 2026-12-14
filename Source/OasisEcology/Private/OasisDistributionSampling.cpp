#include "OasisDistribution.h"
#include "OasisClusters.h"
#include "OasisPipeline.h"
#include "OasisSpeciesProfile.h"
#include "Math/RandomStream.h"

namespace
{
    using namespace OasisDistribution::Private;

    // Walk a seeded permutation of the grid in constant space. This also lets a capped
    // walk cover the full extent rather than favoring the first corner of the landscape.
    struct FOasisGridWalk
    {
        FOasisGridWalk(int64 InCount, FRandomStream& Random) : Count(InCount)
        {
            if (Count <= 1) return;
            const auto RandomIndex = [&]() -> int64
            {
                const uint64 High = Random.GetUnsignedInt(), Low = Random.GetUnsignedInt();
                return int64(((High << 32) | Low) % uint64(Count));
            };
            Index = RandomIndex();
            Step = FMath::Max<int64>(1, RandomIndex());
            for (int32 Attempt = 0; Attempt < 32; ++Attempt)
            {
                int64 A = Count, B = Step;
                while (B != 0)
                {
                    const int64 Remainder = A % B;
                    A = B;
                    B = Remainder;
                }
                if (A == 1) return;
                Step = Step + 1 < Count ? Step + 1 : 1;
            }
            Step = 1;
        }

        int64 Next()
        {
            const int64 Result = Index;
            Index += Step;
            if (Index >= Count) Index -= Count;
            return Result;
        }

        int64 Count, Index = 0, Step = 1;
    };

    struct FOasisRadiusTier
    {
        TMap<FIntPoint, int32> Heads;
        float MinRadius, MaxRadius;
    };

    struct FOasisRadiusEntry
    {
        float Radius;
        int32 Next;
    };

    // Each radius tier has its own hash resolution. A candidate checks all necessary
    // neighbors using the actual pair radius, rather than clamping to one fixed radius.
    class FOasisRadiusHash
    {
    public:
        FOasisRadiusHash(const FVector2D& InOrigin, const FVector2D& Range) : Origin(InOrigin)
        {
            for (float MinRadius = Range.X;; MinRadius *= 2.f)
            {
                FOasisRadiusTier& Tier = Tiers[Tiers.AddDefaulted()];
                Tier.MinRadius = MinRadius;
                Tier.MaxRadius = FMath::Min(Range.Y, MinRadius * 2.f);
                if (Tier.MaxRadius >= Range.Y) break;
            }
        }

        bool CanAdd(const FVector2D& Position, float R, const TArray<FOasisSamplePoint>& Points) const
        {
            const FVector2D Local = Position - Origin;
            for (int32 I = Tiers.Num() - 1; I >= 0; --I)
            {
                const FOasisRadiusTier& Tier = Tiers[I];
                if (Tier.Heads.Num() == 0) continue;
                const float Reach = .5f * (R + Tier.MaxRadius);
                const FIntPoint Min = Key(Local - FVector2D(Reach, Reach), Tier);
                const FIntPoint Max = Key(Local + FVector2D(Reach, Reach), Tier);
                for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
                    for (int32 X = Min.X; X <= Max.X; ++X)
                        if (const int32* Head = Tier.Heads.Find(FIntPoint(X, Y)))
                            for (int32 J = *Head; J != INDEX_NONE; J = Entries[J].Next)
                                if (FVector2D::DistSquared(Position, Points[J].Position) < FMath::Square(.5f * (R + Entries[J].Radius)))
                                    return false;
            }
            return true;
        }

        float Radius(int32 Index) const { return Entries[Index].Radius; }

        void Add(const FVector2D& Position, float R)
        {
            int32 I = Tiers.Num() - 1;
            while (I > 0 && R < Tiers[I].MinRadius) --I;
            FOasisRadiusTier& Tier = Tiers[I];
            const FIntPoint Cell = Key(Position - Origin, Tier);
            const int32* Head = Tier.Heads.Find(Cell);
            const FOasisRadiusEntry Entry{R, Head ? *Head : INDEX_NONE};
            Tier.Heads.Add(Cell, Entries.Add(Entry));
        }

    private:
        static FIntPoint Key(const FVector2D& Local, const FOasisRadiusTier& Tier)
        {
            return FIntPoint(FMath::FloorToInt(Local.X / Tier.MaxRadius), FMath::FloorToInt(Local.Y / Tier.MaxRadius));
        }

        FVector2D Origin;
        TArray<FOasisRadiusTier, TInlineAllocator<8>> Tiers;
        TArray<FOasisRadiusEntry> Entries;
    };

    // Separate from the same-species radius tiers: the canopy may overlap, but trunk bases may not.
    class FOasisStemHash
    {
    public:
        void Build(const TArray<FVector2D>* Points, const FVector2D& InOrigin, float Clearance)
        {
            if (!Points || !(Clearance > 0.f) || !FMath::IsFinite(Clearance)) return;
            Origin = InOrigin;
            Step = Clearance;
            RadiusSquared = FMath::Square(Clearance);
            for (const FVector2D& P : *Points)
            {
                FIntPoint Cell;
                if (Key(P, Cell)) Bins.FindOrAdd(Cell).Add(P);
            }
        }

        bool Blocks(const FVector2D& P) const
        {
            FIntPoint K;
            if (!Bins.Num() || !Key(P, K)) return false;
            for (int32 Y = K.Y - 1; Y <= K.Y + 1; ++Y)
                for (int32 X = K.X - 1; X <= K.X + 1; ++X)
                    if (const auto* Nearby = Bins.Find(FIntPoint(X, Y)))
                        for (const FVector2D& Other : *Nearby)
                            if (FVector2D::DistSquared(P, Other) < RadiusSquared) return true;
            return false;
        }

    private:
        bool Key(const FVector2D& P, FIntPoint& Out) const
        {
            const FVector2D Local = (P - Origin) / Step;
            if (!FMath::IsFinite(Local.X) || !FMath::IsFinite(Local.Y) || FMath::Abs(Local.X) > 1.e9f || FMath::Abs(Local.Y) > 1.e9f) return false;
            Out = FIntPoint(FMath::FloorToInt(Local.X), FMath::FloorToInt(Local.Y));
            return true;
        }

        TMap<FIntPoint, TArray<FVector2D, TInlineAllocator<2>>> Bins;
        FVector2D Origin = FVector2D::ZeroVector;
        float Step = 1.f, RadiusSquared = 0.f;
    };

    class FOasisPointSampler
    {
    public:
        FOasisPointSampler(const FOasisTerrainData& InTerrain, const FOasisEnvironmentField& InEnvironment,
            const FOasisSpeciesProfile& InProfile, const FOasisSpeciesField& InField, int32 Seed,
            TArray<FOasisSamplePoint>& InOut, const TArray<FVector2D>* BlockingStems,
            const TArray<FOasisSamplePoint>* InReusable = nullptr, const TArray<FVector2D>* InOccupied = nullptr)
            : T(InTerrain), E(InEnvironment), P(InProfile), F(InField), Out(InOut),
            Origin(T.WorldOrigin.X, T.WorldOrigin.Y), Extent((T.Width - 1) * T.CellSize, (T.Height - 1) * T.CellSize),
            Spacing(P.GetValidatedSpacingRange()), Slopes(SlopeRange(P)), Minimum(SuitabilityLimit(P)), FloodMax(FloodLimit(P)),
            Limit(FMath::Clamp(P.MaxInstances, 0, 50000)), Random(static_cast<int32>(SpeciesSeed(
                F.bUseClusters ? static_cast<int32>(uint32(Seed) + uint32(F.CommunitySeedOffset)) : Seed, P.SpeciesName, 0x29c71355u))),
            Hash(Origin, Spacing), Reusable(InReusable)
        {
            if (Reusable) Stems.Build(InOccupied, Origin, Spacing.X);
            else if (F.bUseClusters) Stems.Build(BlockingStems, Origin, OasisClusters::StemClearance(T, P));
        }

        void Run()
        {
            // Keep both hash and scatter grid indices representable after float rounding.
            if (Limit == 0 || FMath::Max(Extent.X, Extent.Y) / Spacing.X > 500000000.f) return;
            Out.Reserve(FMath::Min(Limit, 2048));
            if (P.SamplingMethod == EOasisSamplingMethod::JitteredScatter) Scatter();
            else Bridson();

            if (Reusable || F.bUseClusters) return; // ClusterOwner is assigned by the raster, not a per-point center scan.
            TArray<FClusterKernel> Kernels;
            Kernels.Reserve(F.Centers.Num());
            for (const FOasisClusterCenter& Center : F.Centers) Kernels.Emplace(Center, ClusterAspect(P));
            for (FOasisSamplePoint& Point : Out)
            {
                float Best = 0.f;
                for (int32 I = 0; I < Kernels.Num(); ++I)
                {
                    const float S = Kernels[I].Influence(Point.Position);
                    if (S > Best)
                    {
                        Point.ClusterId = I;
                        Best = S;
                    }
                }
            }
        }

    private:
        bool Try(const FVector2D& Position, bool bSeed, bool bScatter = false)
        {
            if (Out.Num() >= Limit || !FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y)) return false;
            const int32 Index = T.NearestIndex(Position);
            if (Index == INDEX_NONE) return false;
            if (Reusable)
            {
                if (F.Density[Index] <= 0.f || T.WaterMask[Index] || Stems.Blocks(Position)
                    || !Hash.CanAdd(Position, Spacing.X, Out) || OasisPipeline::InPermanentWater(E, Position)) return false;
                FOasisSamplePoint Sample;
                Sample.Position = Position;
                Hash.Add(Position, Spacing.X);
                Out.Add(Sample);
                return true;
            }
            const bool bExcludeWater = F.bUseExtendedSuitability || F.bUseClusters || !P.bAllowPermanentWater;
            if (bExcludeWater && T.WaterMask.IsValidIndex(Index) && T.WaterMask[Index]) return false;
            if (F.Density[Index] <= 0.f || F.Suitability[Index] < Minimum) return false;
            const float Density = Bound(T.Sample(F.Density, Position), 0.f, 1.f, 0.f);
            const float Suitability = T.Sample(F.Suitability, Position);
            if (!(Density > 0.f) || !(Suitability >= Minimum)) return false;
            if (!bSeed && Random.FRand() >= (bScatter ? Density : FMath::Sqrt(Density))) return false;
            if (bExcludeWater && OasisPipeline::InPermanentWater(E, Position)) return false;
            if (F.bUseExtendedSuitability && P.ClusterProfile.Layer == EOasisClusterLayer::Wetland)
            {
                const float MaxDistance = Bound(P.ClusterProfile.MaxWaterDistance, 0.f, 1000000.f, 0.f);
                if (MaxDistance > 0.f && T.Sample(E.WaterDistance, Position) > MaxDistance) return false;
            }
            if (T.Sample(E.Flooding, Position) > FloodMax) return false;
            const float Slope = T.Sample(T.SlopeMap, Position);
            if (Slope < Slopes.X || Slope > Slopes.Y) return false;
            if (F.bUseClusters && Stems.Blocks(Position)) return false;
            const float R = FMath::Lerp(Spacing.Y, Spacing.X, Density);
            if (!Hash.CanAdd(Position, R, Out)) return false;
            FOasisSamplePoint Sample;
            Sample.Position = Position;
            Sample.Suitability = Suitability;
            Sample.Density = Density;
            if (F.bUseClusters && F.ClusterOwner.IsValidIndex(Index)) Sample.ClusterId = F.ClusterOwner[Index];
            Hash.Add(Position, R);
            Out.Add(Sample);
            return true;
        }

        void Scatter()
        {
            const float Step = Spacing.X;
            const int32 XCount = FMath::Max(1, FMath::CeilToInt(Extent.X / Step));
            const int32 YCount = FMath::Max(1, FMath::CeilToInt(Extent.Y / Step));
            FOasisGridWalk Walk(int64(XCount) * YCount, Random);
            const int64 Budget = FMath::Min<int64>(Walk.Count, 1000000);
            for (int64 I = 0; I < Budget && Out.Num() < Limit; ++I)
            {
                const int64 Cell = Walk.Next();
                const float X = float(Cell % XCount) * Step, Y = float(Cell / XCount) * Step;
                const float JX = Random.FRand() * FMath::Min(Step, Extent.X - X);
                const float JY = Random.FRand() * FMath::Min(Step, Extent.Y - Y);
                Try(Origin + FVector2D(X + JX, Y + JY), false, true);
            }
        }

        void Bridson()
        {
            TArray<int32> Active;
            Active.Reserve(FMath::Min(Limit, 2048));
            if (Reusable)
                for (const auto& Point : *Reusable)
                    if (Try(Point.Position, true)) Active.Add(Out.Num() - 1);
            for (const FOasisClusterCenter& Center : F.Centers)
                if (Try(Center.Position, true)) Active.Add(Out.Num() - 1);

            FOasisGridWalk Walk(T.ValidMask.Num(), Random);
            const auto SeedFromGrid = [&]()
            {
                const int32 Cell = int32(Walk.Next());
                if (F.Density[Cell] <= 0.f) return false;
                const FVector2D Position = T.Position(Cell);
                const float DX = Random.FRandRange(-.45f, .45f) * T.CellSize;
                const float DY = Random.FRandRange(-.45f, .45f) * T.CellSize;
                const auto ClampToGrid = [&](const FVector2D& P)
                {
                    return FVector2D(FMath::Clamp(P.X, Origin.X, Origin.X + Extent.X),
                        FMath::Clamp(P.Y, Origin.Y, Origin.Y + Extent.Y));
                };
                if (!Try(ClampToGrid(Position + FVector2D(DX, DY)), false) && !Try(Position, false)) return false;
                Active.Add(Out.Num() - 1);
                return true;
            };

            const int64 ScanBudget = FMath::Min<int64>(Walk.Count, 4000000);
            int64 Scanned = 0;
            const int32 InitialSeeds = FMath::Min(16, FMath::Max(1, Limit / 32));
            for (int32 Seeds = 0; Out.Num() < Limit && Seeds < InitialSeeds && Scanned < FMath::Min<int64>(ScanBudget, 4096);)
            {
                ++Scanned;
                if (SeedFromGrid()) ++Seeds;
            }

            const int32 Attempts = FMath::Clamp(P.BridsonAttempts, 4, 32);
            while (Out.Num() < Limit)
            {
                if (Active.Num() == 0)
                {
                    // Restart in disconnected habitat after all current fronts are exhausted.
                    if (Scanned >= ScanBudget) break;
                    ++Scanned;
                    SeedFromGrid();
                    continue;
                }

                const int32 Slot = Random.RandRange(0, Active.Num() - 1);
                const int32 Parent = Active[Slot];
                const FVector2D OriginPoint = Out[Parent].Position;
                const float ParentRadius = Hash.Radius(Parent);
                const float Inner = .5f * (ParentRadius + Spacing.X);
                const float Outer = FMath::Max(Inner * 2.f, .5f * (ParentRadius + Spacing.Y) * 1.15f);
                bool bFound = false;
                for (int32 I = 0; I < Attempts; ++I)
                {
                    const float R = FMath::Sqrt(FMath::Lerp(FMath::Square(Inner), FMath::Square(Outer), Random.FRand()));
                    float Sin, Cos;
                    FMath::SinCos(&Sin, &Cos, Random.FRandRange(-PI, PI));
                    if (Try(OriginPoint + FVector2D(Cos, Sin) * R, false))
                    {
                        Active.Add(Out.Num() - 1);
                        bFound = true;
                        break;
                    }
                }
                if (!bFound) Active.RemoveAtSwap(Slot, 1, false);
            }
        }

        const FOasisTerrainData& T;
        const FOasisEnvironmentField& E;
        const FOasisSpeciesProfile& P;
        const FOasisSpeciesField& F;
        TArray<FOasisSamplePoint>& Out;
        FVector2D Origin, Extent, Spacing, Slopes;
        float Minimum, FloodMax;
        int32 Limit;
        FRandomStream Random;
        FOasisRadiusHash Hash;
        FOasisStemHash Stems;
        const TArray<FOasisSamplePoint>* Reusable;
    };
}

void OasisDistribution::Sample(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisSpeciesProfile& P, const FOasisSpeciesField& F, int32 Seed, TArray<FOasisSamplePoint>& Out,
    const TArray<FVector2D>* BlockingStems)
{
    Out.Reset();
    const int32 Count = CellCount(T);
    if (!Count || F.Suitability.Num() != Count || F.Density.Num() != Count) return;
    FOasisPointSampler(T, E, P, F, Seed, Out, BlockingStems).Run();
}

void OasisDistribution::SampleLevel(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const TArray<float>& Domain, float Spacing, int32 Limit, int32 Attempts, int32 Seed,
    const TArray<FOasisSamplePoint>& Reusable, const TArray<FVector2D>& Occupied, TArray<FOasisSamplePoint>& Out)
{
    Out.Reset();
    const int32 Count = CellCount(T);
    if (!Count || Domain.Num() != Count || T.WaterMask.Num() != Count) return;
    FOasisSpeciesProfile P;
    P.SpeciesName = TEXT("V23Layer");
    const float Gap = Bound(Spacing, 10.f, 100000.f, 100.f);
    P.SpacingRange = FVector2D(Gap, Gap);
    P.MaxInstances = Limit;
    P.BridsonAttempts = Attempts;
    FOasisSpeciesField F;
    F.Density = Domain;
    FOasisPointSampler(T, E, P, F, Seed, Out, nullptr, &Reusable, &Occupied).Run();
}
