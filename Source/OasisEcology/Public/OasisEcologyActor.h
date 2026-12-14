#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OasisEcologyTypes.h"
#include "OasisEnvironmentField.h"
#include "OasisSpeciesProfile.h"
#include "OasisInfluenceSettings.h"
#include "OasisClusterSettings.h"
#include "OasisV24Settings.h"
#include "OasisEcologyActor.generated.h"

class ALandscapeProxy;
class AOasisWaterSourceActor;
class UHierarchicalInstancedStaticMeshComponent;
struct FOasisEcologyCache;

UCLASS(BlueprintType)
class OASISECOLOGY_API AOasisEcologyActor : public AActor
{
    GENERATED_BODY()
public:
    AOasisEcologyActor();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Terrain") ALandscapeProxy* Landscape = nullptr;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Terrain") TArray<AOasisWaterSourceActor*> WaterSources;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Terrain", meta=(ClampMin="25")) float SampleSpacing = 350.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Terrain", meta=(ClampMin="4", ClampMax="4000000")) int32 MaxTerrainCells = 500000;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Environment") FOasisEnvironmentSettings EnvironmentSettings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Species") TArray<FOasisSpeciesProfile> SpeciesProfiles;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Species") int32 Seed = 8317;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Species", meta=(ClampMin="0")) int32 SelectedSpeciesIndex = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Debug") EOasisDebugField DebugField = EOasisDebugField::None;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Debug", meta=(ClampMin="0")) int32 DebugSpeciesIndex = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Debug", meta=(ClampMin="1")) int32 DebugMaxPoints = 6000;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Debug") float DebugHeight = 85.f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category="Oasis|Debug") FString GenerationStats;
    // Keep the saved records available to Blueprints, but not to the 4.18 Details property tree.
    UPROPERTY(BlueprintReadOnly, Category="Oasis|Instances") TArray<FOasisInstanceData> Instances;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Habitat Classification Settings") FOasisHabitatSettings HabitatSettings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Oasis Influence") FOasisInfluenceSettings InfluenceSettings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Cluster Generation and Density") FOasisClusterSettings ClusterSettings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Ecology V2.3") FOasisV23Settings V23Settings;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Oasis|Ecology V2.4") FOasisV24Settings V24Settings;
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Debug") bool ExportV24Diagnostics();

    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void GenerateEnvironmentFields();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void GenerateSpeciesSuitability();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void GenerateClusters();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void GenerateVegetation();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void GenerateSelectedSpecies();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void GenerateAll();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Generate") void ClearGeneratedVegetation();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Debug") void ExportDebugCSV();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Debug") bool ExportHabitatDiagnostics();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Debug") bool ExportEcologyDiagnostics();
    UFUNCTION(CallInEditor, BlueprintCallable, Category="Oasis|Debug") bool ExportV23Diagnostics();

    virtual void Tick(float DeltaSeconds) override;
    virtual bool ShouldTickIfViewportsOnly() const override;

private:
    UPROPERTY() TArray<UHierarchicalInstancedStaticMeshComponent*> GeneratedComponents;
    UPROPERTY() TArray<int32> ComponentSpecies;
    TSharedPtr<FOasisEcologyCache> Cache;
    float LastGenerationSeconds = 0.f;

    bool IsGenerationCacheCurrent() const;
    bool IsSpeciesCacheCurrent() const;
    void ClearSpecies(int32 SpeciesIndex);
    void SpawnSpecies(int32 SpeciesIndex);
    void DrawV23Debug(EOasisDebugField Field, int32 Limit);
    UPROPERTY(EditAnywhere, Category="Oasis|Debug") EOasisV23Layer DebugPlantLevel = EOasisV23Layer::Canopy;
    void Report(const FString& Text);
};
