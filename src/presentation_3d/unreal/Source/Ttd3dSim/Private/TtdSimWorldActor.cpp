#include "TtdSimWorldActor.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "ProceduralMeshComponent.h"

namespace
{
FTransform ToUnrealTransform(const ttd3d::presentation::Transform3D& In)
{
    const FVector Pos(In.position.x, In.position.y, In.position.z);
    const FQuat Rot(In.rotation.x, In.rotation.y, In.rotation.z, In.rotation.w);
    const FVector Scale(In.scale.x, In.scale.y, In.scale.z);
    return FTransform(Rot, Pos, Scale);
}
}  // namespace

ATtdSimWorldActor::ATtdSimWorldActor()
{
    PrimaryActorTick.bCanEverTick = true;

    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

    TrackMeshComponent = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TrackMesh"));
    TrackMeshComponent->SetupAttachment(RootComponent);
    TrackMeshComponent->bUseAsyncCooking = true;

    TrainCarInstances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TrainCarInstances"));
    TrainCarInstances->SetupAttachment(RootComponent);
    TrainCarInstances->NumCustomDataFloats = 1;  // [0] = soot_weathering

    StationPropInstances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("StationPropInstances"));
    StationPropInstances->SetupAttachment(RootComponent);
    StationPropInstances->NumCustomDataFloats = 2;  // [0] = fill_ratio, [1] = category
}

void ATtdSimWorldActor::BeginPlay()
{
    Super::BeginPlay();

    Engine = std::make_unique<ttd3d::sim::SimulationEngine>(static_cast<uint64_t>(WorldSeed));
    Runner = std::make_unique<ttd3d::sim::SimulationRunner>(
        *Engine,
        static_cast<uint32_t>(FMath::Max(1, MaxTicksPerFrame)));
    LastTopologyVersion = UINT64_MAX;
}

void ATtdSimWorldActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (!Engine || !Runner)
    {
        return;
    }

    Runner->Update(static_cast<double>(DeltaTime));
    Runner->CaptureSnapshot(CachedSnapshot);

    RebuildTrackMeshIfNeeded();
    SyncTrainsFromSnapshot();
    SyncStationPropsFromSnapshot();
}

void ATtdSimWorldActor::RebuildTrackMeshIfNeeded()
{
    const uint64 Version = Engine->Track().TopologyVersion();
    if (Version == LastTopologyVersion)
    {
        return;
    }
    LastTopologyVersion = Version;

    TrackBuilder.BuildTrackMesh(Engine->Track(), CachedTrackMesh, TrainController.Config());
    if (!CachedTrackMesh.IsValid() || CachedTrackMesh.positions.empty())
    {
        TrackMeshComponent->ClearAllMeshSections();
        return;
    }

    TArray<FVector> Vertices;
    TArray<FVector> Normals;
    TArray<FVector2D> UVs;
    TArray<int32> Triangles;

    Vertices.Reserve(static_cast<int32>(CachedTrackMesh.positions.size()));
    Normals.Reserve(static_cast<int32>(CachedTrackMesh.normals.size()));
    UVs.Reserve(static_cast<int32>(CachedTrackMesh.uvs.size()));
    Triangles.Reserve(static_cast<int32>(CachedTrackMesh.indices.size()));

    for (size_t i = 0; i < CachedTrackMesh.positions.size(); ++i)
    {
        const auto& P = CachedTrackMesh.positions[i];
        const auto& N = CachedTrackMesh.normals[i];
        const auto& UV = CachedTrackMesh.uvs[i];
        Vertices.Emplace(P.x, P.y, P.z);
        Normals.Emplace(N.x, N.y, N.z);
        UVs.Emplace(UV.x, UV.y);
    }
    for (const uint32_t Idx : CachedTrackMesh.indices)
    {
        Triangles.Add(static_cast<int32>(Idx));
    }

    TArray<FColor> EmptyColors;
    TArray<FProcMeshTangent> EmptyTangents;
    TrackMeshComponent->CreateMeshSection(
        0,
        Vertices,
        Triangles,
        Normals,
        UVs,
        EmptyColors,
        EmptyTangents,
        false);
}

void ATtdSimWorldActor::SyncTrainsFromSnapshot()
{
    TrainController.UpdateFromSnapshot(CachedSnapshot, Engine->Track(), CachedTrainPoses);
    TrainCarInstances->ClearInstances();

    int32 InstanceIdx = 0;
    for (const auto& Train : CachedTrainPoses)
    {
        for (const auto& Car : Train.cars)
        {
            TrainCarInstances->AddInstance(ToUnrealTransform(Car.transform), false);
            TrainCarInstances->SetCustomDataValue(InstanceIdx, 0, Car.soot_weathering, false);
            ++InstanceIdx;
        }
    }
    TrainCarInstances->MarkRenderStateDirty();
}

void ATtdSimWorldActor::SyncStationPropsFromSnapshot()
{
    PropRenderer.BuildPropInstances(CachedSnapshot, CachedProps);
    StationPropInstances->ClearInstances();

    int32 InstanceIdx = 0;
    for (const auto& Prop : CachedProps)
    {
        StationPropInstances->AddInstance(ToUnrealTransform(Prop.transform), false);
        StationPropInstances->SetCustomDataValue(InstanceIdx, 0, Prop.fill_ratio, false);
        StationPropInstances->SetCustomDataValue(
            InstanceIdx,
            1,
            static_cast<float>(Prop.category),
            false);
        ++InstanceIdx;
    }
    StationPropInstances->MarkRenderStateDirty();
}
