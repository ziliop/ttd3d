#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "TtdGameWorldActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeOverviewWindingTest,
    "Ttd3d.OpenTTD.NativeOverviewWinding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeOverviewWindingTest::RunTest(const FString& Parameters)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("TTD3D_OverviewWindingTestWorld")));
    if (!TestNotNull(TEXT("Transient world exists"), World)) return false;
    struct FWorldGuard
    {
        UWorld* World;
        ~FWorldGuard() { World->DestroyWorld(false); }
    } Guard{World};

    ATtdGameWorldActor* Actor = World->SpawnActor<ATtdGameWorldActor>();
    if (!TestNotNull(TEXT("Actor exists"), Actor)) return false;
    if (!TestNotNull(TEXT("Far terrain component exists"), Actor->FarTerrainMeshComponent.Get()) ||
        !TestNotNull(TEXT("Far water component exists"), Actor->FarWaterMeshComponent.Get())) return false;

    const uint32 Side = Ttd3dBridge::MAP_OVERVIEW_SIDE;
    // One overview cell per tile; the cached chunk occupies the top-left square.
    Actor->NativeMapWidth = Side;
    Actor->NativeMapHeight = Side;
    Actor->NativeOpenTTDSnapshot.MapOverview.SetNumZeroed(Ttd3dBridge::MAP_OVERVIEW_CELLS);
    for (uint32 Y = 0; Y < Side; ++Y)
        for (uint32 X = 0; X < Side; ++X)
            Actor->NativeOpenTTDSnapshot.MapOverview[Y * Side + X].tile_type = ((X + Y) % 2) ? 6 : 0;
    // Include a station alongside the clear and water samples.
    Actor->NativeOpenTTDSnapshot.MapOverview[Side - 2].tile_type = 5;
    Actor->NativeChunkCache.Add(FIntPoint(0, 0), FTtdOpenTTDRegionSnapshot{});
    Actor->RebuildNativeOverviewTerrain();

    const double CellSize = Actor->TrainController.Config().tile_size_cm;
    const double ChunkExtent = Ttd3dBridge::MAX_REGION_SIDE * CellSize;
    int32 TotalTriangles = 0;
    double TotalArea = 0.0;
    auto CheckMesh = [&](UProceduralMeshComponent* Component, const TCHAR* Label) -> bool
    {
        const FProcMeshSection* Section = Component->GetProcMeshSection(0);
        if (!TestNotNull(Label, Section)) return false;
        const auto& Indices = Section->ProcIndexBuffer;
        const auto& Vertices = Section->ProcVertexBuffer;
        if (!TestTrue(TEXT("Far mesh contains complete triangles"), Indices.Num() > 0 && Indices.Num() % 3 == 0)) return false;
        for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
        {
            if (!TestTrue(TEXT("Far triangle indices are valid"),
                Indices[I] < static_cast<uint32>(Vertices.Num()) &&
                Indices[I + 1] < static_cast<uint32>(Vertices.Num()) &&
                Indices[I + 2] < static_cast<uint32>(Vertices.Num()))) return false;
            const FVector& A = Vertices[Indices[I]].Position;
            const FVector& B = Vertices[Indices[I + 1]].Position;
            const FVector& C = Vertices[Indices[I + 2]].Position;
            const double SignedDoubleArea = (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
            if (!TestTrue(TEXT("Uploaded far triangle has negative XY winding"), SignedDoubleArea < 0.0)) return false;
            const FVector Center = (A + B + C) / 3.0;
            if (!TestTrue(TEXT("Far triangle excludes the loaded chunk"),
                Center.X >= ChunkExtent || Center.Y >= ChunkExtent)) return false;
            TotalArea += -SignedDoubleArea * 0.5;
            ++TotalTriangles;
        }
        return true;
    };
    if (!CheckMesh(Actor->FarTerrainMeshComponent, TEXT("Far terrain section exists")) ||
        !CheckMesh(Actor->FarWaterMeshComponent, TEXT("Far water section exists"))) return false;
    const int32 ExpectedCells = static_cast<int32>(Side * Side -
        Ttd3dBridge::MAX_REGION_SIDE * Ttd3dBridge::MAX_REGION_SIDE);
    TestEqual(TEXT("Far meshes contain two triangles per unloaded cell"), TotalTriangles, ExpectedCells * 2);
    TestTrue(TEXT("Far meshes cover the map except the loaded chunk"),
        FMath::IsNearlyEqual(TotalArea, ExpectedCells * CellSize * CellSize, CellSize * CellSize * 0.001));

    // A display cell may include other tile classes. Station, water and void
    // presence bits must never turn the representative ground snowy, desert
    // or rainforest. Compare the actual uploaded colors at identical positions.
    auto TerrainColors = [&]()
    {
        TArray<FColor> Colors;
        if (const auto* Section = Actor->FarTerrainMeshComponent->GetProcMeshSection(0))
        {
            Colors.Reserve(Section->ProcVertexBuffer.Num());
            for (const auto& Vertex : Section->ProcVertexBuffer) Colors.Add(Vertex.Color);
        }
        return Colors;
    };
    const TArray<FColor> Baseline = TerrainColors();
    if (!TestTrue(TEXT("Baseline contains terrain colors"), !Baseline.IsEmpty())) return false;
    for (uint32 I = 0; I < Ttd3dBridge::MAP_OVERVIEW_CELLS; ++I)
    {
        auto& Cell = Actor->NativeOpenTTDSnapshot.MapOverview[I];
        Cell.feature_flags = (1u << Cell.tile_type) | (1u << (5 + I % 3));
    }
    Actor->RebuildNativeOverviewTerrain();
    TestTrue(TEXT("Tile presence bits preserve representative terrain colors"), TerrainColors() == Baseline);

    Actor->NativeOpenTTDSnapshot.MapOverview.Pop();
    Actor->RebuildNativeOverviewTerrain();
    auto IsCleared = [](UProceduralMeshComponent* Component)
    {
        const FProcMeshSection* Section = Component->GetProcMeshSection(0);
        return Section == nullptr || Section->ProcIndexBuffer.IsEmpty();
    };
    TestTrue(TEXT("Incomplete overview clears far terrain"), IsCleared(Actor->FarTerrainMeshComponent));
    TestTrue(TEXT("Incomplete overview clears far water"), IsCleared(Actor->FarWaterMeshComponent));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
