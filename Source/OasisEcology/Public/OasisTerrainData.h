#pragma once

#include "CoreMinimal.h"

struct FOasisTerrainData
{
    int32 Width = 0;
    int32 Height = 0;
    float CellSize = 0.f;
    FVector WorldOrigin = FVector::ZeroVector;
    TArray<float> HeightMap, SlopeMap, AspectMap, CurvatureMap, FlowAccumulationMap, TWIMap;
    TArray<FVector> NormalMap;
    TArray<int32> FlowDirection;
    TArray<uint8> ValidMask, WaterMask, ClosedSinkMask;

    // Editor-only native Landscape heights cached in vertex coordinates, for instance placement.
    TArray<uint16> NativeHeight;
    TArray<uint8> NativeQuads;
    FTransform NativeToWorld;
    FIntPoint NativeMin = FIntPoint::ZeroValue;
    FIntPoint NativeSize = FIntPoint::ZeroValue;

    FVector2D Position(int32 Index) const;
    int32 NearestIndex(const FVector2D& P) const;
    float Sample(const TArray<float>& Map, const FVector2D& P) const;
    bool Surface(const FVector2D& P, float& Z, FVector& Normal) const;
};
