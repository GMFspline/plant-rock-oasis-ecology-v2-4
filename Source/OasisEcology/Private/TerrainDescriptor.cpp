#include "OasisPipeline.h"

void OasisPipeline::DescribeTerrain(FOasisTerrainData& T)
{
    const int32 N = T.Width * T.Height;
    T.SlopeMap.Init(0.f, N);
    T.AspectMap.Init(0.f, N);
    T.CurvatureMap.Init(0.f, N);
    T.FlowDirection.Init(INDEX_NONE, N);
    T.FlowAccumulationMap.Init(0.f, N);
    T.TWIMap.Init(0.f, N);
    T.ClosedSinkMask.Init(0, N);
    TArray<int32> Ordered;
    Ordered.Reserve(N);
    const auto Neighbor = [&](int32 X, int32 Y) -> int32
    {
        if (X < 0 || X >= T.Width || Y < 0 || Y >= T.Height) return INDEX_NONE;
        const int32 I = Y * T.Width + X;
        return T.ValidMask[I] ? I : INDEX_NONE;
    };
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        Ordered.Add(I);
        T.FlowAccumulationMap[I] = 1.f;
        const int32 X = I % T.Width, Y = I / T.Width;
        const int32 L = Neighbor(X - 1, Y), R = Neighbor(X + 1, Y);
        const int32 B = Neighbor(X, Y - 1), U = Neighbor(X, Y + 1);
        const float H = T.HeightMap[I];
        const float HL = L == INDEX_NONE ? H : T.HeightMap[L], HR = R == INDEX_NONE ? H : T.HeightMap[R];
        const float HB = B == INDEX_NONE ? H : T.HeightMap[B], HU = U == INDEX_NONE ? H : T.HeightMap[U];
        const float GX = (HR - HL) / (T.CellSize * (L != INDEX_NONE && R != INDEX_NONE ? 2.f : 1.f));
        const float GY = (HU - HB) / (T.CellSize * (B != INDEX_NONE && U != INDEX_NONE ? 2.f : 1.f));
        T.NormalMap[I] = FVector(-GX, -GY, 1.f).GetSafeNormal();
        T.SlopeMap[I] = FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(GX * GX + GY * GY)));
        T.AspectMap[I] = FMath::Fmod(FMath::RadiansToDegrees(FMath::Atan2(-GY, -GX)) + 360.f, 360.f);
        const float Laplacian = ((L != INDEX_NONE && R != INDEX_NONE ? (HL - H) + (HR - H) : 0.f)
            + (B != INDEX_NONE && U != INDEX_NONE ? (HB - H) + (HU - H) : 0.f)) / FMath::Square(T.CellSize);
        T.CurvatureMap[I] = FMath::Clamp(Laplacian * 1000.f, -1.f, 1.f);
        float Best = 0.f;
        bool bInterior = true, bHigher = false;
        for (int32 DY = -1; DY <= 1; ++DY)
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                if (!DX && !DY) continue;
                const int32 J = Neighbor(X + DX, Y + DY);
                if (J == INDEX_NONE) { bInterior = false; continue; }
                bHigher |= T.HeightMap[J] > H + KINDA_SMALL_NUMBER;
                const float Drop = (H - T.HeightMap[J]) / (DX && DY ? 1.41421356f : 1.f);
                if (Drop > Best) { Best = Drop; T.FlowDirection[I] = J; }
            }
        T.ClosedSinkMask[I] = bInterior && bHigher && T.FlowDirection[I] == INDEX_NONE;
    }
    Ordered.Sort([&](int32 A, int32 B) { return T.HeightMap[A] == T.HeightMap[B] ? A < B : T.HeightMap[A] > T.HeightMap[B]; });
    for (int32 I : Ordered)
        if (T.FlowDirection[I] != INDEX_NONE) T.FlowAccumulationMap[T.FlowDirection[I]] += T.FlowAccumulationMap[I];
    for (int32 I : Ordered)
    {
        const float AreaPerWidthMeters = T.FlowAccumulationMap[I] * T.CellSize / 100.f;
        const float TanSlope = FMath::Max(.01f, FMath::Tan(FMath::DegreesToRadians(T.SlopeMap[I])));
        T.TWIMap[I] = FMath::Clamp((FMath::Loge(AreaPerWidthMeters / TanSlope) - 1.f) / 14.f, 0.f, 1.f);
    }
}
