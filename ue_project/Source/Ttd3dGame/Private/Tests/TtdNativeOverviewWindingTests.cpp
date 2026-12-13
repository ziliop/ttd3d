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
    // One overview cell per native chunk makes the omitted footprint unambiguous.
    Actor->NativeMapWidth = Side * Ttd3dBridge::MAX_REGION_SIDE;
    Actor->NativeMapHeight = Side * Ttd3dBridge::MAX_REGION_SIDE;
    Actor->NativeOpenTTDSnapshot.MapOverview.SetNumZeroed(Ttd3dBridge::MAP_OVERVIEW_CELLS);
    for (uint32 Y = 0; Y < Side; ++Y)
        for (uint32 X = 0; X < Side; ++X)
            Actor->NativeOpenTTDSnapshot.MapOverview[Y * Side + X].tile_type = ((X + Y) % 2) ? 6 : 0;
    Actor->NativeChunkCache.Add(FIntPoint(0, 0), FTtdOpenTTDRegionSnapshot{});
    Actor->RebuildNativeOverviewTerrain();

    const double CellSize = static_cast<double>(Ttd3dBridge::MAX_REGION_SIDE) * Actor->TrainController.Config().tile_size_cm;
    int32 TotalTriangles = 0;
    double TotalArea = 0.0;
    auto CheckMesh = [&](UProceduralMeshComponent* Component, const TCHAR* Label)
    {
        const FProcMeshSection* Section = Component->GetProcMeshSection(0);
        if (!TestNotNull(Label, Section)) return;
        const auto& Indices = Section->ProcIndexBuffer;
        const auto& Vertices = Section->ProcVertexBuffer;
        TestTrue(TEXT("Far mesh contains complete triangles"), Indices.Num() > 0 && Indices.Num() % 3 == 0);
        for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
        {
            if (!TestTrue(TEXT("Far triangle indices are valid"),
                Indices[I] < static_cast<uint32>(Vertices.Num()) &&
                Indices[I + 1] < static_cast<uint32>(Vertices.Num()) &&
                Indices[I + 2] < static_cast<uint32>(Vertices.Num()))) return;
            const FVector& A = Vertices[Indices[I]].Position;
            const FVector& B = Vertices[Indices[I + 1]].Position;
            const FVector& C = Vertices[Indices[I + 2]].Position;
            const double SignedDoubleArea = (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
            TestTrue(TEXT("Uploaded far triangle has negative XY winding"), SignedDoubleArea < 0.0);
            const FVector Center = (A + B + C) / 3.0;
            TestTrue(TEXT("Far triangle excludes the loaded chunk"), Center.X >= CellSize || Center.Y >= CellSize);
            TotalArea += -SignedDoubleArea * 0.5;
            ++TotalTriangles;
        }
    };
    CheckMesh(Actor->FarTerrainMeshComponent, TEXT("Far terrain section exists"));
    CheckMesh(Actor->FarWaterMeshComponent, TEXT("Far water section exists"));
    const int32 ExpectedCells = static_cast<int32>(Side * Side - 1);
    TestEqual(TEXT("Far meshes contain two triangles per unloaded cell"), TotalTriangles, ExpectedCells * 2);
    TestTrue(TEXT("Far meshes cover the map except the loaded chunk"),
        FMath::IsNearlyEqual(TotalArea, ExpectedCells * CellSize * CellSize, CellSize * CellSize * 0.001));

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
