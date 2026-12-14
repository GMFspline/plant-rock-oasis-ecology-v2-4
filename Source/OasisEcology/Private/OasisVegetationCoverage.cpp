#include "OasisVegetationCoverage.h"
#include "OasisEcologyTypes.h"
#include "OasisPipeline.h"
#include "OasisSpeciesProfile.h"
#include "OasisV23.h"

namespace OasisVegetationCoverage
{
    namespace
    {
        constexpr int32 MaxAxis = 1024;
        constexpr int32 MaxPixels = MaxAxis * MaxAxis;
        constexpr int32 BudgetBytes = 32 * 1024 * 1024;
    }

    float FGrid::CellWidth(int32 X) const
    {
        return FMath::Min(CellSize, Extent.X - X * CellSize);
    }

    float FGrid::CellHeight(int32 Y) const
    {
        return FMath::Min(CellSize, Extent.Y - Y * CellSize);
    }

    FVector2D FGrid::Position(int32 Index) const
    {
        const int32 X = Index % Width, Y = Index / Width;
        return Min + FVector2D(X * CellSize + .5f * CellWidth(X), Y * CellSize + .5f * CellHeight(Y));
    }

    double FGrid::AreaCm2(int32 Index) const
    {
        return double(CellWidth(Index % Width)) * CellHeight(Index / Width);
    }

    int32 FGrid::OriginIndex(const FVector2D& WorldXY) const
    {
        if (Width <= 0 || Height <= 0 || !FMath::IsFinite(WorldXY.X) || !FMath::IsFinite(WorldXY.Y)) return INDEX_NONE;
        const FVector2D Offset = WorldXY - Min;
        if (Offset.X < 0.f || Offset.Y < 0.f || Offset.X > Extent.X || Offset.Y > Extent.Y) return INDEX_NONE;
        const int32 Index = FMath::Min(Height - 1, FMath::FloorToInt(Offset.Y / CellSize)) * Width
            + FMath::Min(Width - 1, FMath::FloorToInt(Offset.X / CellSize));
        return Surface[Index] == Land ? Index : INDEX_NONE;
    }

    bool IsLayerEnabled(const FOasisV23Settings& Settings, int32 Layer)
    {
        switch (Layer)
        {
        case 0: return Settings.bEnableCanopyCoverage;
        case 1: return Settings.bEnableShrubCoverage;
        case 2: return Settings.bEnableGroundCoverCoverage;
        default: return false;
        }
    }

    bool Build(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV23Settings& Settings,
        const TArray<FOasisInstanceData>& Instances, FGrid& Out)
    {
        Out = FGrid();
        if (Terrain.Width < 2 || Terrain.Height < 2 || !FMath::IsFinite(Terrain.CellSize) || Terrain.CellSize <= 0.f
            || int64(Terrain.Width) * Terrain.Height != Terrain.ValidMask.Num() || Terrain.WaterMask.Num() != Terrain.ValidMask.Num())
            return false;
        Out.Min = FVector2D(Terrain.WorldOrigin);
        Out.Extent = FVector2D((Terrain.Width - 1) * Terrain.CellSize, (Terrain.Height - 1) * Terrain.CellSize);
        if (!FMath::IsFinite(Out.Min.X) || !FMath::IsFinite(Out.Min.Y)
            || !FMath::IsFinite(Out.Extent.X) || !FMath::IsFinite(Out.Extent.Y)) return false;
        const float Requested = FMath::IsFinite(Settings.CoverageGridResolution)
            ? FMath::Clamp(Settings.CoverageGridResolution, 10.f, 10000.f) : 100.f;
        // Cap resolution, total pixel count, and mask storage even with many species.
        const int32 PixelLimit = FMath::Max(1, FMath::Min(MaxPixels, int32(BudgetBytes / (int64(Profiles.Num()) + 7))));
        Out.CellSize = FMath::Max(Requested, FMath::Max(Out.Extent.X, Out.Extent.Y) / MaxAxis);
        do
        {
            Out.Width = FMath::Clamp(FMath::CeilToInt(Out.Extent.X / Out.CellSize), 1, MaxAxis);
            Out.Height = FMath::Clamp(FMath::CeilToInt(Out.Extent.Y / Out.CellSize), 1, MaxAxis);
            if (Out.Width * Out.Height <= PixelLimit) break;
            // After rounding up (or for a very thin grid), the area-only estimate may be insufficient.
            Out.CellSize *= FMath::Max(1.01f, FMath::Sqrt(float(Out.Width * Out.Height) / PixelLimit));
        } while (true);
        const int32 Pixels = Out.Width * Out.Height;
        Out.Surface.Init(Invalid, Pixels);
        Out.TerrainCells.Init(INDEX_NONE, Pixels);
        Out.Total.Init(0, Pixels);
        Out.Layers.Init(0, Pixels);
        Out.Species.SetNum(Profiles.Num());
        for (TArray<uint8>& Mask : Out.Species) Mask.Init(0, Pixels);
        for (int32 I = 0; I < Pixels; ++I)
        {
            const FVector2D P = Out.Position(I);
            const int32 TerrainCell = Terrain.NearestIndex(P);
            if (TerrainCell == INDEX_NONE) continue;
            if (Terrain.NativeHeight.Num())
            {
                float Z;
                FVector Normal;
                if (!Terrain.Surface(P, Z, Normal)) continue;
            }
            Out.TerrainCells[I] = TerrainCell;
            Out.Surface[I] = Terrain.WaterMask[TerrainCell] || OasisPipeline::InPermanentWater(Environment, P) ? Water : Land;
        }
        for (const FOasisInstanceData& Instance : Instances)
        {
            const int32 S = Instance.SpeciesId;
            if (!Profiles.IsValidIndex(S)) continue;
            const int32 Layer = OasisV23::Layer(Profiles[S]);
            if (!IsLayerEnabled(Settings, Layer)) continue;
            // The spawner uses uniform scale; max XY also gives a conservative circle for a nonuniform record.
            const double Radius = double(Profiles[S].V23.ProjectionRadius)
                * FMath::Max(FMath::Abs(Instance.Scale.X), FMath::Abs(Instance.Scale.Y));
            const FVector2D Center(Instance.Location);
            if (!FMath::IsFinite(Radius) || Radius <= 0.0 || !FMath::IsFinite(Center.X) || !FMath::IsFinite(Center.Y)) continue;
            const double X = double(Center.X) - Out.Min.X, Y = double(Center.Y) - Out.Min.Y;
            if (X + Radius < 0.0 || Y + Radius < 0.0 || X - Radius > Out.Extent.X || Y - Radius > Out.Extent.Y) continue;
            const auto RasterCoord = [&](double Offset, int32 Size)
            {
                return FMath::FloorToInt(FMath::Clamp(Offset / Out.CellSize, 0.0, double(Size - 1)));
            };
            const int32 X0 = RasterCoord(X - Radius, Out.Width), X1 = RasterCoord(X + Radius, Out.Width);
            const int32 Y0 = RasterCoord(Y - Radius, Out.Height), Y1 = RasterCoord(Y + Radius, Out.Height);
            TArray<uint8>& Mask = Out.Species[S];
            for (int32 Row = Y0; Row <= Y1; ++Row)
            {
                const double DY = double(Row) * Out.CellSize + .5 * Out.CellHeight(Row) - Y;
                const double RadiusX2 = Radius * Radius - DY * DY;
                if (RadiusX2 < 0.0) continue;
                for (int32 Col = X0; Col <= X1; ++Col)
                {
                    const int32 I = Row * Out.Width + Col;
                    if (Out.Surface[I] != Land || Mask[I]) continue;
                    const double DX = double(Col) * Out.CellSize + .5 * Out.CellWidth(Col) - X;
                    if (DX * DX <= RadiusX2)
                    {
                        Mask[I] = Out.Total[I] = 1;
                        Out.Layers[I] |= uint8(1 << Layer);
                    }
                }
            }
        }
        return true;
    }
}
