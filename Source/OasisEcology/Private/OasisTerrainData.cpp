#include "OasisTerrainData.h"
#include "LandscapeDataAccess.h"

FVector2D FOasisTerrainData::Position(int32 Index) const
{
    return FVector2D(WorldOrigin.X + (Index % Width) * CellSize, WorldOrigin.Y + (Index / Width) * CellSize);
}

int32 FOasisTerrainData::NearestIndex(const FVector2D& P) const
{
    if (CellSize <= 0.f) return INDEX_NONE;
    const float X = (P.X - WorldOrigin.X) / CellSize;
    const float Y = (P.Y - WorldOrigin.Y) / CellSize;
    if (X < 0.f || Y < 0.f || X > Width - 1 || Y > Height - 1) return INDEX_NONE;
    const int32 Index = FMath::RoundToInt(Y) * Width + FMath::RoundToInt(X);
    return ValidMask[Index] ? Index : INDEX_NONE;
}

float FOasisTerrainData::Sample(const TArray<float>& Map, const FVector2D& P) const
{
    const int32 Nearest = NearestIndex(P);
    if (Nearest == INDEX_NONE || Map.Num() != ValidMask.Num()) return 0.f;
    const float GX = (P.X - WorldOrigin.X) / CellSize, GY = (P.Y - WorldOrigin.Y) / CellSize;
    const int32 X = FMath::FloorToInt(GX), Y = FMath::FloorToInt(GY);
    const int32 X1 = FMath::Min(X + 1, Width - 1), Y1 = FMath::Min(Y + 1, Height - 1);
    const int32 I[] = {Y * Width + X, Y * Width + X1, Y1 * Width + X, Y1 * Width + X1};
    const auto Value = [&](int32 K) { return ValidMask[I[K]] ? Map[I[K]] : Map[Nearest]; };
    return FMath::Lerp(FMath::Lerp(Value(0), Value(1), GX - X), FMath::Lerp(Value(2), Value(3), GX - X), GY - Y);
}

bool FOasisTerrainData::Surface(const FVector2D& P, float& Z, FVector& Normal) const
{
    if (NativeHeight.Num())
    {
        const FVector Local = NativeToWorld.InverseTransformPosition(FVector(P, WorldOrigin.Z));
        const float X = Local.X - NativeMin.X, Y = Local.Y - NativeMin.Y;
        if (X < 0.f || Y < 0.f || X > NativeSize.X - 1 || Y > NativeSize.Y - 1) return false;
        const int32 IX = FMath::Min(FMath::FloorToInt(X), NativeSize.X - 2);
        const int32 IY = FMath::Min(FMath::FloorToInt(Y), NativeSize.Y - 2);
        const int32 I = IY * NativeSize.X + IX;
        if (!NativeQuads[I]) return false;
        const FVector S = NativeToWorld.GetScale3D();
        const float H00 = LandscapeDataAccess::GetLocalHeight(NativeHeight[I]);
        const float H10 = LandscapeDataAccess::GetLocalHeight(NativeHeight[I + 1]);
        const float H01 = LandscapeDataAccess::GetLocalHeight(NativeHeight[I + NativeSize.X]);
        const float H11 = LandscapeDataAccess::GetLocalHeight(NativeHeight[I + NativeSize.X + 1]);
        const float U = X - IX, V = Y - IY;
        const float DX = U >= V ? H10 - H00 : H11 - H01;
        const float DY = U >= V ? H11 - H10 : H01 - H00;
        Z = NativeToWorld.GetTranslation().Z + S.Z * (H00 + U * DX + V * DY);
        Normal = NativeToWorld.TransformVectorNoScale(FVector(-DX * S.Z / S.X, -DY * S.Z / S.Y, 1.f)).GetSafeNormal();
        return true;
    }
    const int32 Index = NearestIndex(P);
    if (Index == INDEX_NONE) return false;
    const float GX = (P.X - WorldOrigin.X) / CellSize, GY = (P.Y - WorldOrigin.Y) / CellSize;
    const int32 X = FMath::FloorToInt(GX), Y = FMath::FloorToInt(GY);
    const int32 X1 = FMath::Min(X + 1, Width - 1), Y1 = FMath::Min(Y + 1, Height - 1);
    if (!ValidMask[Y * Width + X] || !ValidMask[Y1 * Width + X] || !ValidMask[Y * Width + X1] || !ValidMask[Y1 * Width + X1]) return false;
    Z = Sample(HeightMap, P);
    const FVector A = FMath::Lerp(NormalMap[Y * Width + X], NormalMap[Y * Width + X1], GX - X);
    const FVector B = FMath::Lerp(NormalMap[Y1 * Width + X], NormalMap[Y1 * Width + X1], GX - X);
    Normal = FMath::Lerp(A, B, GY - Y).GetSafeNormal();
    return true;
}
