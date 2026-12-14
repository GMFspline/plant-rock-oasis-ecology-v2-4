#pragma once

#include "CoreMinimal.h"

struct FOasisEnvironmentField;
struct FOasisInstanceData;
struct FOasisSpeciesProfile;
struct FOasisTerrainData;
struct FOasisV23Settings;

namespace OasisVegetationCoverage
{
    enum : uint8 { Invalid = 0, Land = 1, Water = 2 };

    // Cell-center sampling in world XY. The last column/row may be smaller to fit the terrain bounds.
    struct FGrid
    {
        FVector2D Min = FVector2D::ZeroVector;
        FVector2D Extent = FVector2D::ZeroVector;
        int32 Width = 0, Height = 0;
        float CellSize = 0.f; // Effective cm; may be coarser than the requested resolution.
        TArray<uint8> Surface;
        TArray<int32> TerrainCells; // Nearest valid terrain sample, or INDEX_NONE.
        TArray<uint8> Layers, Total; // Layer bits: canopy=1, shrub=2, ground=4. Total is the Boolean union.
        TArray<TArray<uint8>> Species; // One Boolean union per species in Profiles order.

        FVector2D Position(int32 Index) const;
        float CellWidth(int32 X) const;
        float CellHeight(int32 Y) const;
        double AreaCm2(int32 Index) const;
        int32 OriginIndex(const FVector2D& WorldXY) const; // Land pixel containing the supplied origin, or INDEX_NONE.
    };

    bool IsLayerEnabled(const FOasisV23Settings& Settings, int32 Layer);
    bool Build(const FOasisTerrainData& Terrain, const FOasisEnvironmentField& Environment,
        const TArray<FOasisSpeciesProfile>& Profiles, const FOasisV23Settings& Settings,
        const TArray<FOasisInstanceData>& Instances, FGrid& Out);
}
