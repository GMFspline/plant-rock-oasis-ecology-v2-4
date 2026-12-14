#include "OasisPipeline.h"
#include "EngineUtils.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "LandscapeProxy.h"
#if WITH_EDITOR
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"
#endif

namespace
{
    bool BuildGrid(const FBox& Bounds, float Spacing, int32 Limit, FOasisTerrainData& T)
    {
        Spacing = FMath::Max(25.f, Spacing);
        const FVector Size = Bounds.GetSize();
        const double W = static_cast<double>(Size.X) / Spacing + 1.0;
        const double H = static_cast<double>(Size.Y) / Spacing + 1.0;
        if (!Bounds.IsValid || !FMath::IsFinite(Spacing) || W < 2.0 || H < 2.0 || W * H > Limit) return false;
        T.Width = static_cast<int32>(W);
        T.Height = static_cast<int32>(H);
        T.CellSize = Spacing;
        T.WorldOrigin = FVector(Bounds.GetCenter().X - (T.Width - 1) * Spacing * .5f,
            Bounds.GetCenter().Y - (T.Height - 1) * Spacing * .5f, Bounds.GetCenter().Z);
        const int32 Count = T.Width * T.Height;
        T.HeightMap.Init(0.f, Count);
        T.NormalMap.Init(FVector::UpVector, Count);
        T.ValidMask.Init(0, Count);
        return true;
    }

#if WITH_EDITOR
    bool CacheNative(ALandscapeProxy* Landscape, FOasisTerrainData& Out)
    {
        ULandscapeInfo* Info = Landscape->GetLandscapeInfo();
        int32 X0, Y0, X1, Y1;
        if (!Info || !Info->GetLandscapeExtent(X0, Y0, X1, Y1)) return false;
        ALandscapeProxy* Root = Landscape->GetLandscapeActor();
        const FTransform TM = (Root ? Root : Landscape)->LandscapeActorToWorld();
        const FVector Scale = TM.GetScale3D();
        if (Scale.GetMin() <= SMALL_NUMBER || !TM.GetRotation().RotateVector(FVector::UpVector).Equals(FVector::UpVector, KINDA_SMALL_NUMBER)) return false;
        const int32 W = X1 - X0 + 1, H = Y1 - Y0 + 1;
        if (W < 2 || H < 2 || int64(W) * H > 20000000) return false;
        for (const auto& Pair : Info->XYtoComponentMap)
        {
            const ULandscapeComponent* Component = Pair.Value;
            if (!Component) continue;
            if (Component->XYOffsetmapTexture) return false;
            for (const FWeightmapLayerAllocationInfo& Layer : Component->WeightmapLayerAllocations)
                if (Layer.LayerInfo == ALandscapeProxy::VisibilityLayer) return false;
        }
        Out.NativeToWorld = TM;
        Out.NativeSize = FIntPoint(W, H);
        Out.NativeMin = FIntPoint(X0, Y0);
        Out.NativeHeight.Init(32768, W * H);
        Out.NativeQuads.Init(0, W * H);
        FLandscapeEditDataInterface Data(Info);
        Data.GetHeightDataFast(X0, Y0, X1, Y1, Out.NativeHeight.GetData(), W);
        for (const auto& Pair : Info->XYtoComponentMap)
        {
            if (!Pair.Value) continue;
            const FIntPoint Base = Pair.Value->GetSectionBase();
            const int32 Q = Pair.Value->ComponentSizeQuads;
            for (int32 Y = FMath::Max(Base.Y, Y0); Y < FMath::Min(Base.Y + Q, Y1); ++Y)
                for (int32 X = FMath::Max(Base.X, X0); X < FMath::Min(Base.X + Q, X1); ++X)
                    Out.NativeQuads[(Y - Y0) * W + X - X0] = 1;
        }
        return true;
    }
#endif
}

bool OasisPipeline::SampleTerrain(ALandscapeProxy* Landscape, float Spacing, int32 CellLimit, FOasisTerrainData& Out, FString& Error)
{
    Out = FOasisTerrainData();
    if (!IsValid(Landscape) || !Landscape->GetWorld()) { Error = TEXT("Assign a Landscape first."); return false; }
    TArray<ULandscapeHeightfieldCollisionComponent*> Collision;
    FBox Bounds(ForceInit);
    for (TActorIterator<ALandscapeProxy> It(Landscape->GetWorld()); It; ++It)
    {
        if (It->GetLandscapeGuid() != Landscape->GetLandscapeGuid()) continue;
        for (const ULandscapeComponent* Component : It->LandscapeComponents)
            if (IsValid(Component) && Component->IsRegistered()) Bounds += Component->Bounds.GetBox();
        for (ULandscapeHeightfieldCollisionComponent* Component : It->CollisionComponents)
            if (IsValid(Component) && Component->IsRegistered()) Collision.Add(Component);
    }
    if (!BuildGrid(Bounds, Spacing, FMath::Clamp(CellLimit, 4, 4000000), Out))
    {
        Error = TEXT("Landscape has no usable bounds or sampling exceeds the cell limit. Adjust Sample Spacing.");
        return false;
    }
#if WITH_EDITOR
    if (CacheNative(Landscape, Out))
    {
        for (int32 I = 0; I < Out.HeightMap.Num(); ++I)
            Out.ValidMask[I] = Out.Surface(Out.Position(I), Out.HeightMap[I], Out.NormalMap[I]);
    }
    else
#endif
    {
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(OasisTerrain), true);
        for (ULandscapeHeightfieldCollisionComponent* Component : Collision)
        {
            const FBox B = Component->Bounds.GetBox();
            const int32 X0 = FMath::Max(0, FMath::FloorToInt((B.Min.X - Out.WorldOrigin.X) / Out.CellSize));
            const int32 X1 = FMath::Min(Out.Width - 1, FMath::CeilToInt((B.Max.X - Out.WorldOrigin.X) / Out.CellSize));
            const int32 Y0 = FMath::Max(0, FMath::FloorToInt((B.Min.Y - Out.WorldOrigin.Y) / Out.CellSize));
            const int32 Y1 = FMath::Min(Out.Height - 1, FMath::CeilToInt((B.Max.Y - Out.WorldOrigin.Y) / Out.CellSize));
            for (int32 Y = Y0; Y <= Y1; ++Y)
                for (int32 X = X0; X <= X1; ++X)
                {
                    const int32 I = Y * Out.Width + X;
                    const FVector2D P = Out.Position(I);
                    FHitResult Hit;
                    if (Component->LineTraceComponent(Hit, FVector(P, Bounds.Max.Z + 100.f), FVector(P, Bounds.Min.Z - 100.f), Params)
                        && (!Out.ValidMask[I] || Hit.ImpactPoint.Z > Out.HeightMap[I]))
                    {
                        Out.ValidMask[I] = 1;
                        Out.HeightMap[I] = Hit.ImpactPoint.Z;
                        Out.NormalMap[I] = Hit.ImpactNormal;
                    }
                }
        }
    }
    if (!Out.ValidMask.Contains(1)) { Error = TEXT("No valid Landscape samples. Check loaded components and collision."); return false; }
    return true;
}
