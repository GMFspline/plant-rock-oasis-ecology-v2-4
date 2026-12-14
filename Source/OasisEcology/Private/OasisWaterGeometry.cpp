#include "OasisPipeline.h"

FOasisShoreSample FOasisWaterShape::Query(const FVector2D& P) const
{
    FOasisShoreSample Best;
    float BestSquared = MAX_flt;
    bool bInside = false;
    const int32 Count = Points.Num();
    if (Count == 1)
    {
        const FVector2D Delta = P - FVector2D(Points[0]);
        const float D = Delta.Size();
        Best.Distance = FMath::Abs(D - Radius);
        Best.Elevation = Points[0].Z;
        Best.Tangent = D > SMALL_NUMBER ? FVector2D(-Delta.Y, Delta.X) / D : Best.Tangent;
        Best.bInside = D <= Radius;
        return Best;
    }
    for (int32 I = 0; I < (bClosed ? Count : Count - 1); ++I)
    {
        const FVector& A = Points[I];
        const FVector& B = Points[(I + 1) % Count];
        const FVector2D D(B.X - A.X, B.Y - A.Y), FromA(P.X - A.X, P.Y - A.Y);
        const float Len2 = D.SizeSquared();
        if (Len2 < SMALL_NUMBER) continue;
        const float T = FMath::Clamp(FVector2D::DotProduct(FromA, D) / Len2, 0.f, 1.f);
        const FVector2D Offset = FromA - D * T;
        const float Squared = Offset.SizeSquared();
        if (Squared < BestSquared)
        {
            BestSquared = Squared;
            Best.Elevation = FMath::Lerp(A.Z, B.Z, T);
            Best.Tangent = D / FMath::Sqrt(Len2);
            if (!bClosed && Squared > SMALL_NUMBER && (T <= 0.f || T >= 1.f))
                Best.Tangent = FVector2D(-Offset.Y, Offset.X).GetSafeNormal();
        }
        if (bClosed && ((A.Y > P.Y) != (B.Y > P.Y)) && P.X < A.X + (P.Y - A.Y) * D.X / D.Y) bInside = !bInside;
    }
    const float Dist = FMath::Sqrt(BestSquared);
    Best.Distance = bClosed ? Dist : FMath::Abs(Dist - Radius);
    Best.bInside = bClosed ? bInside || Dist < KINDA_SMALL_NUMBER : Dist <= Radius;
    return Best;
}

bool OasisPipeline::InPermanentWater(const FOasisEnvironmentField& Field, const FVector2D& P)
{
    for (const FOasisWaterShape& Shape : Field.WaterShapes)
        if (!Shape.bSeasonal && P.X >= Shape.Bounds.Min.X && P.X <= Shape.Bounds.Max.X && P.Y >= Shape.Bounds.Min.Y && P.Y <= Shape.Bounds.Max.Y
            && Shape.Query(P).bInside) return true;
    return false;
}
