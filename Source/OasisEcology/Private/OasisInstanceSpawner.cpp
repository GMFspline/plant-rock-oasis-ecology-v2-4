#include "OasisEcologyActor.h"
#include "OasisEcologyCache.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Math/RandomStream.h"

void AOasisEcologyActor::ClearSpecies(int32 SpeciesIndex)
{
    for (int32 I = GeneratedComponents.Num() - 1; I >= 0; --I)
    {
        if (SpeciesIndex != INDEX_NONE && ComponentSpecies[I] != SpeciesIndex) continue;
        UHierarchicalInstancedStaticMeshComponent* Component = GeneratedComponents[I];
        if (IsValid(Component) && Component->GetOwner() == this)
        {
            Component->Modify();
            RemoveInstanceComponent(Component);
            Component->DestroyComponent();
        }
        GeneratedComponents.RemoveAt(I);
        ComponentSpecies.RemoveAt(I);
    }
    Instances.RemoveAll([SpeciesIndex](const FOasisInstanceData& Instance) { return SpeciesIndex == INDEX_NONE || Instance.SpeciesId == SpeciesIndex; });
}

void AOasisEcologyActor::SpawnSpecies(int32 I)
{
    const FOasisSpeciesProfile& P = SpeciesProfiles[I];
    TArray<FOasisSamplePoint>& Points = Cache->Points[I];
    const double SamplingStart = FPlatformTime::Seconds();
    const bool bV24 = V24Settings.Mode != EOasisV24Mode::Disabled;
    if (!V23Settings.bEnabled && !bV24)
    {
        TArray<FVector2D> BlockingStems;
        if (ClusterSettings.bEnabled && (P.ClusterProfile.Layer == EOasisClusterLayer::Canopy || P.ClusterProfile.Layer == EOasisClusterLayer::Shrub))
            for (const FOasisInstanceData& Instance : Instances)
            {
                if (Instance.SpeciesId == I || !SpeciesProfiles.IsValidIndex(Instance.SpeciesId)) continue;
                const EOasisClusterLayer Layer = SpeciesProfiles[Instance.SpeciesId].ClusterProfile.Layer;
                if (Layer == EOasisClusterLayer::Canopy || Layer == EOasisClusterLayer::Shrub)
                    BlockingStems.Add(FVector2D(Instance.Location.X, Instance.Location.Y));
            }
        OasisDistribution::Sample(Cache->Terrain, Cache->Environment, P, Cache->Species[I], Seed, Points,
            BlockingStems.Num() ? &BlockingStems : nullptr);
    }
    Cache->SamplingSeconds += FPlatformTime::Seconds() - SamplingStart;
    TArray<UStaticMesh*> Meshes;
    for (UStaticMesh* Mesh : P.MeshVariants) if (IsValid(Mesh)) Meshes.AddUnique(Mesh);
    if (!Meshes.Num())
    {
        UE_LOG(LogTemp, Display, TEXT("Oasis Ecology: %s has %d points and no assigned meshes."), *P.SpeciesName.ToString(), Points.Num());
        return;
    }
    const double FilterStart = FPlatformTime::Seconds();
    struct FSurfacePlacement { FVector Position; FVector Normal; int32 PointIndex; };
    TArray<FSurfacePlacement> SurfacePlacements;
    SurfacePlacements.Reserve(Points.Num());
    for (int32 J = 0; J < Points.Num(); ++J)
    {
        const FOasisSamplePoint& Point = Points[J];
        float Z;
        FVector Normal;
        if (Cache->Terrain.Surface(Point.Position, Z, Normal))
            SurfacePlacements.Add(FSurfacePlacement{ FVector(Point.Position, Z), Normal, J });
    }
    Cache->FilterSeconds += FPlatformTime::Seconds() - FilterStart;
    const double HISMStart = FPlatformTime::Seconds();
    TArray<UHierarchicalInstancedStaticMeshComponent*> Groups;
    Groups.Init(nullptr, Meshes.Num());
    const FString Name = P.SpeciesName.ToString();
    uint32 SpeciesSeed = uint32(Seed) ^ 0x877c6981u;
    for (TCHAR C : Name) SpeciesSeed = (SpeciesSeed ^ uint32(C)) * 16777619u;
    FRandomStream Random(static_cast<int32>(SpeciesSeed));
    const FVector2D ScaleRange = P.GetValidatedScaleRange();
    int32 Count = 0;
    for (const FSurfacePlacement& Placement : SurfacePlacements)
    {
        const FOasisSamplePoint& Point = Points[Placement.PointIndex];
        const int32 Variant = Random.RandRange(0, Meshes.Num() - 1);
        const float Yaw = bV24 ? Point.V24Yaw : Random.FRandRange(0.f, 2.f * PI);
        const FVector Scale = bV24 ? Point.V24Scale : FVector(Random.FRandRange(ScaleRange.X, ScaleRange.Y));
        const FVector Up = P.bAlignToNormal ? Placement.Normal : FVector::UpVector;
        const FQuat Tilt = FQuat::FindBetweenNormals(FVector::UpVector, Up);
        const FQuat Rotation = Tilt * FQuat(FVector::UpVector, Yaw);
        FVector Location = Placement.Position;
        const FBoxSphereBounds Bounds = Meshes[Variant]->GetBounds();
        const float MeshBase = P.bPlaceMeshBaseOnGround ? (Bounds.Origin.Z - Bounds.BoxExtent.Z) * Scale.Z : 0.f;
        const float Offset = P.PlacementOffset - MeshBase;
        Location += Up * Offset;
        if ((bV24 || V23Settings.bEnabled) && Up != FVector::UpVector)
        {
            // Keep the accepted XY responsible for spacing and permanent-water exclusion.
            Location = Placement.Position + FVector(0.f, 0.f, Up.Z * Offset);
        }
        UHierarchicalInstancedStaticMeshComponent*& Group = Groups[Variant];
        if (!Group)
        {
            const FName Base(*FString::Printf(TEXT("%s_HISM_%d"), *Name, Variant));
            Group = NewObject<UHierarchicalInstancedStaticMeshComponent>(this,
                MakeUniqueObjectName(this, UHierarchicalInstancedStaticMeshComponent::StaticClass(), Base), RF_Transactional);
            Group->SetupAttachment(GetRootComponent());
            Group->SetMobility(EComponentMobility::Static);
            Group->SetStaticMesh(Meshes[Variant]);
            Group->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Group->SetCanEverAffectNavigation(false);
            Group->bAutoRebuildTreeOnInstanceChanges = false;
            AddInstanceComponent(Group);
            GeneratedComponents.Add(Group);
            ComponentSpecies.Add(I);
        }
        const FTransform World(Rotation, Location, Scale);
        Group->AddInstance(World.GetRelativeTransform(GetRootComponent()->GetComponentTransform()));
        FOasisInstanceData Instance;
        Instance.Location = Location;
        Instance.Rotation = Rotation.Rotator();
        Instance.Scale = Scale;
        Instance.SpeciesId = I;
        Instance.ClusterId = Point.ClusterId;
        Instance.Suitability = Point.Suitability;
        Instance.Density = Point.Density;
        Instances.Add(Instance);
        ++Count;
    }
    for (UHierarchicalInstancedStaticMeshComponent* Group : Groups)
        if (Group)
        {
            Group->RegisterComponent();
            Group->bAutoRebuildTreeOnInstanceChanges = true;
            Group->BuildTreeIfOutdated(false, true);
        }
    Cache->HISMSeconds += FPlatformTime::Seconds() - HISMStart;
    UE_LOG(LogTemp, Display, TEXT("Oasis Ecology: %s | accepted %d | rendered %d"), *Name, Points.Num(), Count);
}
