#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "presentation_3d/PresentationTypes.hpp"
#include "presentation_3d/StationPropRenderer.hpp"
#include "presentation_3d/TrackMeshBuilder.hpp"
#include "presentation_3d/TrainViewController.hpp"
#include "sim_core/SimulationEngine.hpp"

#include <memory>
#include <vector>

#include "TtdSimWorldActor.generated.h"

class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;

UCLASS()
class TTD3DSIM_API ATtdSimWorldActor : public AActor
{
    GENERATED_BODY()

public:
    ATtdSimWorldActor();

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaTime) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|Presentation")
    TObjectPtr<UProceduralMeshComponent> TrackMeshComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|Presentation")
    TObjectPtr<UInstancedStaticMeshComponent> TrainCarInstances;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "TTD3D|Presentation")
    TObjectPtr<UInstancedStaticMeshComponent> StationPropInstances;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Simulation")
    int64 WorldSeed = 12345;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TTD3D|Simulation")
    int32 MaxTicksPerFrame = 8;

protected:
    void RebuildTrackMeshIfNeeded();
    void SyncTrainsFromSnapshot();
    void SyncStationPropsFromSnapshot();

private:
    std::unique_ptr<ttd3d::sim::SimulationEngine> Engine;
    std::unique_ptr<ttd3d::sim::SimulationRunner> Runner;

    ttd3d::presentation::TrainViewController TrainController{};
    ttd3d::presentation::StationPropRenderer PropRenderer{};
    ttd3d::presentation::TrackMeshBuilder TrackBuilder{};

    ttd3d::sim::RenderSnapshot CachedSnapshot{};
    std::vector<ttd3d::presentation::TrainVisualState> CachedTrainPoses{};
    std::vector<ttd3d::presentation::PropInstanceData> CachedProps{};
    ttd3d::presentation::MeshData CachedTrackMesh{};

    uint64 LastTopologyVersion = UINT64_MAX;
};
