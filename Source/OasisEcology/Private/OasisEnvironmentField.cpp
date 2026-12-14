#include "OasisEnvironmentField.h"
#include "OasisPipeline.h"
#include "OasisWaterSource.h"
#include "Components/SplineComponent.h"

namespace
{
    float Unit(float X) { return FMath::Clamp(X, 0.f, 1.f); }

    void CaptureWater(const TArray<AOasisWaterSourceActor*>& Sources, float CellSize, TArray<FOasisWaterShape>& Out)
    {
        for (const AOasisWaterSourceActor* Source : Sources)
        {
            if (!IsValid(Source) || !IsValid(Source->Spline) || !Source->Spline->GetNumberOfSplinePoints()) continue;
            const USplineComponent& Spline = *Source->Spline;
            const float Length = Spline.GetSplineLength();
            FOasisWaterShape Shape;
            Shape.bClosed = Spline.IsClosedLoop() && Spline.GetNumberOfSplinePoints() >= 3 && Length > KINDA_SMALL_NUMBER;
            Shape.Radius = Shape.bClosed ? 0.f : FMath::Max(.5f, Source->WaterWidth * .5f);
            Shape.Type = static_cast<uint8>(Source->WaterType);
            Shape.bSeasonal = Source->bSeasonal;
            const float Step = FMath::Clamp(FMath::Min(CellSize * .33f, Shape.bClosed ? 160.f : Shape.Radius * .5f), 20.f, 160.f);
            const int32 Segments = Length > KINDA_SMALL_NUMBER ? FMath::Clamp(FMath::CeilToInt(Length / Step), Shape.bClosed ? 3 : 1, 8192) : 0;
            bool bLinear = true;
            for (int32 I = 0; I < Spline.GetNumberOfSplinePoints(); ++I)
                bLinear &= Spline.GetSplinePointType(I) == ESplinePointType::Linear;
            if (!Segments) Shape.Points.Add(Spline.GetLocationAtSplinePoint(0, ESplineCoordinateSpace::World));
            else if (bLinear)
            {
                for (int32 I = 0; I < Spline.GetNumberOfSplinePoints(); ++I)
                    Shape.Points.Add(Spline.GetLocationAtSplinePoint(I, ESplineCoordinateSpace::World));
            }
            else
            {
                // Preserve each explicit spline vertex, even when it lies between uniform samples.
                TArray<float> Distances;
                for (int32 I = 0; I < Segments + (Shape.bClosed ? 0 : 1); ++I) Distances.Add(Length * I / Segments);
                for (int32 I = 0; I < Spline.GetNumberOfSplinePoints(); ++I) Distances.Add(Spline.GetDistanceAlongSplineAtSplinePoint(I));
                Distances.Sort();
                float Last = -1.f;
                for (float D : Distances)
                    if (D - Last > KINDA_SMALL_NUMBER)
                    {
                        Shape.Points.Add(Spline.GetLocationAtDistanceAlongSpline(D, ESplineCoordinateSpace::World));
                        Last = D;
                    }
            }
            for (const FVector& Point : Shape.Points) Shape.Bounds += Point;
            Shape.Bounds = Shape.Bounds.ExpandBy(Shape.Radius);
            Out.Add(MoveTemp(Shape));
        }
    }

    float Moisture(float Direct, float Groundwater, float TerrainWetness, const FOasisEnvironmentSettings& S)
    {
        const float A = FMath::Max(0.f, S.WaterWeight), B = FMath::Max(0.f, S.GroundwaterWeight), C = FMath::Max(0.f, S.TerrainWeight);
        return Unit((A * Direct + B * Groundwater + C * TerrainWetness) / FMath::Max(SMALL_NUMBER, A + B + C));
    }

    float Salinity(float Solar, float Groundwater, float Drainage, float Leaching, const FOasisEnvironmentSettings& S)
    {
        return S.BaseSalinity + S.SalinityBias + FMath::Max(0.f, S.SaltAccumulation) * Solar * Groundwater * Drainage
            - FMath::Max(0.f, S.SaltLeaching) * Leaching;
    }

    float Flooding(bool bWater, float Distance, float AboveWater, float Wetness, float Drainage, bool bSink, const FOasisEnvironmentSettings& S)
    {
        if (bWater) return 1.f;
        const float Shore = Distance < 0.f ? 0.f : FMath::Exp(-Distance / FMath::Max(1.f, S.SeasonalFloodDistance))
            * (1.f - Unit(AboveWater / FMath::Max(1.f, S.SeasonalFloodRise)));
        const float Sink = bSink ? S.ClosedSinkFlooding * (.35f + .65f * Wetness) : 0.f;
        return FMath::Clamp(FMath::Max(Sink, Shore * (.45f + .45f * Drainage)), 0.f, .98f);
    }
}

void OasisPipeline::BuildEnvironment(FOasisTerrainData& T, const TArray<AOasisWaterSourceActor*>& Sources,
    const FOasisEnvironmentSettings& S, FOasisEnvironmentField& E)
{
    E = FOasisEnvironmentField();
    CaptureWater(Sources, T.CellSize, E.WaterShapes);
    const float Radii[] = {S.LakeRadius, S.RiverRadius, S.CanalRadius, S.SpringRadius};
    const int32 N = T.Width * T.Height;
    T.WaterMask.Init(0, N);
    E.WaterDistance.Init(-1.f, N);
    E.ShoreTangent.Init(FVector2D(1.f, 0.f), N);
    E.FloodClass.Init(0, N);
    for (TArray<float>* Map : {&E.GroundwaterPotential, &E.Moisture, &E.Salinity, &E.Flooding, &E.SolarExposure, &E.PoorDrainage, &E.TerrainWetness})
        Map->Init(0.f, N);
    const FVector Sun = FVector(.36f, -.46f, .81f).GetSafeNormal();
    for (int32 I = 0; I < N; ++I)
    {
        if (!T.ValidMask[I]) continue;
        const FVector2D P = T.Position(I);
        FOasisShoreSample Nearest;
        Nearest.Distance = MAX_flt;
        float Direct = 0.f, Ground = 0.f;
        bool bWater = false, bSeasonalWater = false;
        const float Flow = Unit(FMath::Loge(FMath::Max(1.f, T.FlowAccumulationMap[I])) / 7.f);
        const float Wetness = Unit(.65f * T.TWIMap[I] + .35f * Flow);
        const float Drainage = Unit(.5f * Wetness + .3f * FMath::Max(0.f, T.CurvatureMap[I]) + .45f * T.ClosedSinkMask[I]);
        for (const FOasisWaterShape& Shape : E.WaterShapes)
        {
            const float Radius = FMath::Max(1.f, Radii[FMath::Min<int32>(Shape.Type, 3)]);
            const float GroundRange = Radius * FMath::Max(1.f, S.GroundwaterRangeMultiplier);
            const float DX = FMath::Max(0.f, FMath::Max(Shape.Bounds.Min.X - P.X, P.X - Shape.Bounds.Max.X));
            const float DY = FMath::Max(0.f, FMath::Max(Shape.Bounds.Min.Y - P.Y, P.Y - Shape.Bounds.Max.Y));
            if (DX * DX + DY * DY > FMath::Square(FMath::Max(Nearest.Distance, GroundRange * 16.f))) continue;
            const FOasisShoreSample Shore = Shape.Query(P);
            bWater |= Shore.bInside && !Shape.bSeasonal;
            bSeasonalWater |= Shore.bInside && Shape.bSeasonal;
            if (Shore.Distance < Nearest.Distance) Nearest = Shore;
            const float Distance = Shore.bInside ? 0.f : Shore.Distance;
            const float Lowland = FMath::Exp(-FMath::Max(0.f, T.HeightMap[I] - Shore.Elevation) / FMath::Max(40.f, Radius * .18f));
            Direct = FMath::Max(Direct, FMath::Exp(-Distance / Radius) * (.68f + .32f * Lowland));
            Ground = FMath::Max(Ground, FMath::Exp(-Distance / GroundRange) * (.22f + .56f * Lowland + .22f * Drainage));
        }
        if (Nearest.Distance < MAX_flt)
        {
            E.WaterDistance[I] = Nearest.Distance;
            E.ShoreTangent[I] = Nearest.Tangent;
        }
        T.WaterMask[I] = bWater;
        E.GroundwaterPotential[I] = Unit(Ground);
        E.TerrainWetness[I] = Wetness;
        E.PoorDrainage[I] = Drainage;
        E.SolarExposure[I] = Unit(FVector::DotProduct(T.NormalMap[I], Sun));
        E.Moisture[I] = bWater ? 1.f : Moisture(Direct, Ground, Wetness, S);
        const float Leaching = Unit(Direct * (1.f - Drainage) * .7f + Flow * (1.f - Drainage) * .3f);
        float Bias = 0.f;
        for (const FOasisSalinityPatch& Patch : S.SalinityPatches)
        {
            const float Falloff = Unit(1.f - FVector2D::Distance(P, Patch.WorldCenter) / FMath::Max(1.f, Patch.Radius));
            Bias += Patch.Bias * Falloff * Falloff * (3.f - 2.f * Falloff);
        }
        E.Salinity[I] = Unit(Salinity(E.SolarExposure[I], Ground, Drainage, Leaching, S) + Bias);
        E.Flooding[I] = Flooding(bWater, E.WaterDistance[I], T.HeightMap[I] - Nearest.Elevation, Wetness, Drainage, T.ClosedSinkMask[I] != 0, S);
        if (bSeasonalWater) E.Flooding[I] = FMath::Max(E.Flooding[I], .62f);
        E.FloodClass[I] = bWater ? 3 : (E.Flooding[I] >= .24f ? 2 : (E.Moisture[I] >= .4f ? 1 : 0));
    }
}
