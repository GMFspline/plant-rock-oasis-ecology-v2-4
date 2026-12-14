#include "OasisInfluence.h"
#include "OasisEnvironmentField.h"
#include "OasisHabitat.h"
#include "OasisTerrainData.h"

bool FOasisInfluenceSettings::MatchesGeneration(const FOasisInfluenceSettings& Other) const
{
    if (bEnabled != Other.bEnabled) return false;
    if (!bEnabled) return true;
    const auto Same = [](float A, float B) { return A == B || (FMath::IsNaN(A) && FMath::IsNaN(B)); };
    return Same(NearRange, Other.NearRange) && Same(GroundwaterRange, Other.GroundwaterRange)
        && Same(RegionalRange, Other.RegionalRange) && Same(NearStrength, Other.NearStrength)
        && Same(GroundwaterStrength, Other.GroundwaterStrength) && Same(RegionalStrength, Other.RegionalStrength)
        && Same(TerrainStrength, Other.TerrainStrength) && Same(GroundwaterBlend, Other.GroundwaterBlend)
        && Same(SlopeCost, Other.SlopeCost) && Same(UphillCost, Other.UphillCost)
        && Same(FlowDiscount, Other.FlowDiscount) && Same(SalinityPenalty, Other.SalinityPenalty);
}

namespace OasisInfluence
{
namespace
{
    constexpr float Diagonal = 1.41421356f;

    float At(const TArray<float>& Map, int32 I, float Fallback = 0.f)
    {
        return Map.IsValidIndex(I) && FMath::IsFinite(Map[I]) ? Map[I] : Fallback;
    }

    float Unit(float V) { return FMath::Clamp(V, 0.f, 1.f); }

    float Bound(float V, float Min, float Max, float Fallback)
    {
        return FMath::IsFinite(V) ? FMath::Clamp(V, Min, Max) : Fallback;
    }

    bool Marked(const TArray<uint8>& Mask, int32 I) { return Mask.IsValidIndex(I) && Mask[I] != 0; }

    int32 CellCount(const FOasisTerrainData& T)
    {
        const int64 N = int64(T.Width) * T.Height;
        return T.Width > 0 && T.Height > 0 && N <= 4000000 && N == T.ValidMask.Num()
            && T.CellSize > 0.f && FMath::IsFinite(T.CellSize)
            && FMath::IsFinite(T.WorldOrigin.X) && FMath::IsFinite(T.WorldOrigin.Y)
            && FMath::IsFinite(T.WorldOrigin.X + T.Width * T.CellSize)
            && FMath::IsFinite(T.WorldOrigin.Y + T.Height * T.CellSize) ? int32(N) : 0;
    }

    struct FWaterRoute
    {
        int32 Source = INDEX_NONE;
        float Cost = MAX_flt;

        bool operator<(const FWaterRoute& Other) const
        {
            return Cost != Other.Cost ? Cost < Other.Cost : Source < Other.Source;
        }
    };

    struct FCellRoutes
    {
        FWaterRoute First, Second;

        bool Record(int32 Source, float Cost)
        {
            FWaterRoute& Slot = First.Source == Source ? First : Second;
            if (Cost > Slot.Cost || (Cost == Slot.Cost && Source >= Slot.Source)) return false;
            Slot.Source = Source;
            Slot.Cost = Cost;
            if (Second < First) Swap(First, Second);
            return true;
        }

        bool Contains(int32 Source, float Cost) const
        {
            return (First.Source == Source && First.Cost == Cost) || (Second.Source == Source && Second.Cost == Cost);
        }
    };

    struct FQueuedRoute
    {
        int32 Cell, Source;
        float Cost;

        bool operator<(const FQueuedRoute& Other) const
        {
            if (Cost != Other.Cost) return Cost < Other.Cost;
            if (Cell != Other.Cell) return Cell < Other.Cell;
            return Source < Other.Source;
        }
    };

    struct FRouteTerrain { float Slope, Flow; };

    bool FlowTo(const FOasisTerrainData& T, int32 I, int32 J)
    {
        return T.FlowDirection.IsValidIndex(I) && T.FlowDirection[I] == J;
    }

    bool SeedShape(const FOasisTerrainData& T, const FOasisWaterShape& Shape, int32 Source,
        TArray<FCellRoutes>& Routes, TArray<uint8>& PermanentWater)
    {
        if (!Shape.Points.Num() || (Shape.bClosed && Shape.Points.Num() < 3)
            || !FMath::IsFinite(Shape.Radius) || Shape.Radius < 0.f) return false;
        FBox Bounds(ForceInit);
        for (const FVector& P : Shape.Points)
        {
            if (!FMath::IsFinite(P.X) || !FMath::IsFinite(P.Y) || !FMath::IsFinite(P.Z)) return false;
            Bounds += P;
        }
        if (!Shape.bClosed) Bounds = Bounds.ExpandBy(Shape.Radius);

        // Any geometry crossing a sample's cell is at most a half diagonal from its center.
        // Retain that fractional offset rather than promoting nearby land to zero-cost water.
        const float SeedReach = .5f * Diagonal * T.CellSize;
        const auto ToGrid = [&](double World, double Origin) { return (World - Origin) / T.CellSize; };
        const double MinX = ToGrid(double(Bounds.Min.X) - SeedReach, T.WorldOrigin.X);
        const double MinY = ToGrid(double(Bounds.Min.Y) - SeedReach, T.WorldOrigin.Y);
        const double MaxX = ToGrid(double(Bounds.Max.X) + SeedReach, T.WorldOrigin.X);
        const double MaxY = ToGrid(double(Bounds.Max.Y) + SeedReach, T.WorldOrigin.Y);
        if (MinX > T.Width - 1 || MinY > T.Height - 1 || MaxX < 0. || MaxY < 0.) return false;
        const int32 X0 = FMath::CeilToInt(float(FMath::Max(0., MinX)));
        const int32 Y0 = FMath::CeilToInt(float(FMath::Max(0., MinY)));
        const int32 X1 = FMath::FloorToInt(float(FMath::Min(double(T.Width - 1), MaxX)));
        const int32 Y1 = FMath::FloorToInt(float(FMath::Min(double(T.Height - 1), MaxY)));
        bool bHasSeed = false;
        for (int32 Y = Y0; Y <= Y1; ++Y)
            for (int32 X = X0; X <= X1; ++X)
            {
                const int32 I = Y * T.Width + X;
                if (!T.ValidMask[I]) continue;
                const FOasisShoreSample Shore = Shape.Query(T.Position(I));
                if (Shore.bInside && !Shape.bSeasonal) PermanentWater[I] = 1;
                const float Distance = Shore.bInside ? 0.f : Shore.Distance;
                if (FMath::IsFinite(Distance) && Distance >= 0.f && Distance <= SeedReach)
                    bHasSeed |= Routes[I].Record(Source, Distance);
            }
        return bHasSeed;
    }

    void RouteWater(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
        float SlopeCost, float UphillCost, float FlowDiscount, const TArray<FRouteTerrain>& Drivers,
        TArray<FCellRoutes>& Routes, TArray<uint8>& PermanentWater)
    {
        bool bHasGeometrySeeds = false;
        for (int32 Source = 0; Source < E.WaterShapes.Num(); ++Source)
            bHasGeometrySeeds |= SeedShape(T, E.WaterShapes[Source], Source, Routes, PermanentWater);

        TArray<FQueuedRoute> Queue;
        const int32 FallbackSource = E.WaterShapes.Num();
        const float SeedReach = .5f * Diagonal * T.CellSize;
        for (int32 I = 0; I < Routes.Num(); ++I)
        {
            if (!T.ValidMask[I]) continue;
            if (Marked(T.WaterMask, I))
            {
                PermanentWater[I] = 1;
                if (Routes[I].First.Cost != 0.f) Routes[I].Record(FallbackSource, 0.f);
            }
            else if (!bHasGeometrySeeds)
            {
                const float Distance = At(E.WaterDistance, I, -1.f);
                if (Distance >= 0.f && Distance <= SeedReach) Routes[I].Record(FallbackSource, Distance);
            }
            for (const FWaterRoute& R : {Routes[I].First, Routes[I].Second})
                if (R.Source != INDEX_NONE) Queue.Add(FQueuedRoute{I, R.Source, R.Cost});
        }
        Queue.Heapify();

        // Two nearest distinct sources allow bounded overlap on shared corridors. Positive,
        // source-independent edge costs make it safe to discard further labels at each cell.
        while (Queue.Num())
        {
            FQueuedRoute Current;
            Queue.HeapPop(Current, false);
            const int32 I = Current.Cell;
            if (!Routes[I].Contains(Current.Source, Current.Cost)) continue;
            const int32 X = I % T.Width, Y = I / T.Width;
            const float Height = At(T.HeightMap, I);
            for (int32 DY = -1; DY <= 1; ++DY)
                for (int32 DX = -1; DX <= 1; ++DX)
                {
                    if ((!DX && !DY) || X + DX < 0 || X + DX >= T.Width || Y + DY < 0 || Y + DY >= T.Height) continue;
                    const int32 J = I + DY * T.Width + DX;
                    if (!T.ValidMask[J] || (DX && DY && (!T.ValidMask[I + DX] || !T.ValidMask[I + DY * T.Width]))) continue;
                    const float Length = T.CellSize * (DX && DY ? Diagonal : 1.f);
                    const float Rise = FMath::Clamp((At(T.HeightMap, J) - Height) / Length, 0.f, 2.f);
                    const float Steep = .5f * (Drivers[I].Slope + Drivers[J].Slope);
                    const float Alignment = FlowTo(T, I, J) ? 1.f : (FlowTo(T, J, I) ? .60f : 0.f);
                    const float Channel = Alignment * (.35f + .65f * FMath::Max(Drivers[I].Flow, Drivers[J].Flow));
                    const float Next = Current.Cost + Length * (1.f + SlopeCost * Steep + UphillCost * Rise - FlowDiscount * Channel);
                    if (FMath::IsFinite(Next) && Routes[J].Record(Current.Source, Next))
                        Queue.HeapPush(FQueuedRoute{J, Current.Source, Next});
                }
        }
    }

    float Falloff(float Distance, float Range)
    {
        const float X = Unit(1.f - Distance / Range);
        return X * X * (3.f - 2.f * X);
    }

    float Band(const FCellRoutes& R, float Range)
    {
        if (R.First.Source == INDEX_NONE) return 0.f;
        const float A = Falloff(R.First.Cost, Range);
        const float B = R.Second.Source == INDEX_NONE ? 0.f : Falloff(R.Second.Cost, Range);
        return A + .5f * (1.f - A) * B;
    }
}

void Build(const FOasisTerrainData& T, const FOasisEnvironmentField& E,
    const FOasisHabitatData& H, const FOasisInfluenceSettings& S, FOasisInfluenceData& Out)
{
    Out = FOasisInfluenceData();
    if (!S.bEnabled) return;
    const int32 N = CellCount(T);
    if (!N) return;

    const FOasisInfluenceSettings Defaults;
    const float Near = Bound(S.NearRange, 1.f, MAX_flt, Defaults.NearRange);
    const float Mid = Bound(S.GroundwaterRange, Near, MAX_flt, FMath::Max(Near, Defaults.GroundwaterRange));
    const float Far = Bound(S.RegionalRange, Mid, MAX_flt, FMath::Max(Mid, Defaults.RegionalRange));
    const float NearStrength = Bound(S.NearStrength, 0.f, 1.f, Defaults.NearStrength);
    const float GroundwaterStrength = Bound(S.GroundwaterStrength, 0.f, 1.f, Defaults.GroundwaterStrength);
    const float RegionalStrength = Bound(S.RegionalStrength, 0.f, 1.f, Defaults.RegionalStrength);
    const float TerrainStrength = Bound(S.TerrainStrength, 0.f, 1.f, Defaults.TerrainStrength);
    const float GroundwaterBlend = Bound(S.GroundwaterBlend, 0.f, 1.f, Defaults.GroundwaterBlend);
    const float SlopeCost = Bound(S.SlopeCost, 0.f, 8.f, Defaults.SlopeCost);
    const float UphillCost = Bound(S.UphillCost, 0.f, 8.f, Defaults.UphillCost);
    const float FlowDiscount = Bound(S.FlowDiscount, 0.f, .65f, Defaults.FlowDiscount);
    const float SaltPenalty = Bound(S.SalinityPenalty, 0.f, 1.f, Defaults.SalinityPenalty);

    for (TArray<float>* Field : {&Out.OasisInfluence, &Out.LocalWaterInfluence, &Out.GroundwaterInfluence,
        &Out.TerrainInfluence, &Out.VegetationPotential, &Out.Connectivity}) Field->Init(0.f, N);
    Out.EffectiveWaterDistance.Init(-1.f, N);
    TArray<FCellRoutes> Routes;
    Routes.SetNum(N);
    TArray<FRouteTerrain> Drivers;
    Drivers.SetNumUninitialized(N);
    TArray<uint8> PermanentWater;
    PermanentWater.Init(0, N);
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        const float Slope = Unit(At(T.SlopeMap, I) / 45.f);
        const float Flow = Unit(FMath::Loge(FMath::Max(1.f, At(T.FlowAccumulationMap, I))) / 6.f);
        Drivers[I] = {Slope, Flow};
        const float TWI = Unit(At(T.TWIMap, I));
        const float Retention = Unit(At(E.PoorDrainage, I));
        const float Lowland = .65f * Unit(At(T.CurvatureMap, I)) + .35f * float(Marked(T.ClosedSinkMask, I));
        Out.TerrainInfluence[I] = TerrainStrength * Unit((.38f * TWI + .28f * Flow + .18f * Retention + .16f * Lowland) * (1.f - .65f * Slope));
    }
    RouteWater(T, E, SlopeCost, UphillCost, FlowDiscount, Drivers, Routes, PermanentWater);

    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        const FCellRoutes& R = Routes[I];
        const float Terrain = Out.TerrainInfluence[I];
        const float Recharge = Unit(At(H.Groundwater, I, At(E.GroundwaterPotential, I)));
        const float Local = NearStrength * Band(R, Near);
        const float Ground = GroundwaterStrength * Band(R, Mid) * FMath::Lerp(.88f + .12f * Terrain, Recharge, GroundwaterBlend);
        const float Regional = RegionalStrength * Band(R, Far);
        const float Oasis = Unit(.43f * Local + .31f * Ground + .22f * Regional + .04f * Regional * Terrain);
        Out.EffectiveWaterDistance[I] = R.First.Source == INDEX_NONE ? -1.f : R.First.Cost;
        Out.LocalWaterInfluence[I] = Local;
        Out.GroundwaterInfluence[I] = Ground;
        Out.OasisInfluence[I] = Oasis;
        Out.Connectivity[I] = Regional * (.5f + .5f * Terrain);
        if (PermanentWater[I]) continue;
        const float Moisture = Unit(At(H.Moisture, I, At(E.Moisture, I)));
        const float Salt = Unit(At(H.Salinity, I, At(E.Salinity, I)));
        const float Flood = Unit(At(E.Flooding, I));
        Out.VegetationPotential[I] = Unit((.54f * Oasis + .25f * Terrain + .21f * Moisture)
            * (1.f - SaltPenalty * Salt) * (1.f - .32f * Drivers[I].Slope) * (1.f - .44f * Flood));
    }
}
}
