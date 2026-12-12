#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "ProceduralMeshComponent.h"
#include "TtdGameWorldActor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeWaterSeamsTest,
	"Ttd3d.OpenTTD.NativeWaterSeams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeWaterSeamsTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false,
		FName(TEXT("TTD3D_NativeWaterSeamsTestWorld")));
	if (!TestNotNull(TEXT("Transient test world can be created without starting a helper"), TestWorld))
	{
		return false;
	}

	struct FTransientWorldGuard
	{
		UWorld* World = nullptr;
		~FTransientWorldGuard()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}
	} WorldGuard{TestWorld};

	ATtdGameWorldActor* Actor = TestWorld->SpawnActor<ATtdGameWorldActor>();
	if (!TestNotNull(TEXT("Native-world actor can spawn without starting its BeginPlay helper"), Actor))
	{
		return false;
	}
	if (!TestNotNull(TEXT("Water procedural mesh component is constructed"), Actor->WaterMeshComponent.Get()))
	{
		return false;
	}

	auto MakeWaterTile = [](uint16 X, uint16 Y, uint8 Reserved)
	{
		Ttd3dBridge::TileRecord Tile{};
		Tile.x = X;
		Tile.y = Y;
		Tile.tile_type = 6; // OpenTTD MP_WATER.
		Tile.reserved = Reserved;
		return Tile;
	};

	// Non-lock water packs WaterTileType in [0:2] (0 = clear) and WaterClass in [3:4]
	// (0 = Sea, 1 = Canal, 2 = River). Locks pack WaterTileType = 2 in [0:2].
	constexpr uint8 SeaReserved = (0u << 3) | 0u;
	constexpr uint8 CanalReserved = (1u << 3) | 0u;
	constexpr uint8 RiverReserved = (2u << 3) | 0u;
	constexpr uint8 LockReserved = 2u;

	// Layout:
	// 1) Straight River/Sea boundary along CornerX = 3 (y = 2..3):
	//    River: (2,2), (2,3) | Sea: (3,2), (3,3)
	// 2) Isolated Canal adjacent to Sea:
	//    Canal: (8,2) | Sea: (9,2)
	// 3) Isolated Lock adjacent to River:
	//    Lock: (8,5) | River: (9,5)
	const TArray<FIntPoint> ExpectedWaterTiles = {
		FIntPoint(2, 2), FIntPoint(2, 3),
		FIntPoint(3, 2), FIntPoint(3, 3),
		FIntPoint(8, 2), FIntPoint(9, 2),
		FIntPoint(8, 5), FIntPoint(9, 5)
	};

	Actor->bNativeOpenTTDViewActive = true;
	Actor->NativeMapWidth = 16;
	Actor->NativeMapHeight = 16;
	FTtdOpenTTDRegionSnapshot& Snapshot = Actor->NativeOpenTTDSnapshot;
	Snapshot = FTtdOpenTTDRegionSnapshot{};
	Snapshot.Status = Ttd3dBridge::Status::Ready;
	Snapshot.MapWidth = 16;
	Snapshot.MapHeight = 16;
	Snapshot.Tiles.Add(MakeWaterTile(2, 2, RiverReserved));
	Snapshot.Tiles.Add(MakeWaterTile(2, 3, RiverReserved));
	Snapshot.Tiles.Add(MakeWaterTile(3, 2, SeaReserved));
	Snapshot.Tiles.Add(MakeWaterTile(3, 3, SeaReserved));
	Snapshot.Tiles.Add(MakeWaterTile(8, 2, CanalReserved));
	Snapshot.Tiles.Add(MakeWaterTile(9, 2, SeaReserved));
	Snapshot.Tiles.Add(MakeWaterTile(8, 5, LockReserved));
	Snapshot.Tiles.Add(MakeWaterTile(9, 5, RiverReserved));

	Actor->RebuildNativeOpenTTDWorld();

	TestEqual(TEXT("Water mesh component has exactly one section"), Actor->WaterMeshComponent->GetNumSections(), 1);
	const FProcMeshSection* WaterSection = Actor->WaterMeshComponent->GetProcMeshSection(0);
	if (!TestNotNull(TEXT("Water mesh section 0 exists after RebuildNativeOpenTTDWorld"), WaterSection))
	{
		return false;
	}

	// Topology preservation: each water tile contributes 2 unshared triangles (6 vertices, 6 indices).
	const int32 ExpectedWaterTileCount = ExpectedWaterTiles.Num();
	TestEqual(TEXT("Water mesh preserves 6 indices (2 triangles) per water tile"),
		WaterSection->ProcIndexBuffer.Num(), ExpectedWaterTileCount * 6);
	TestEqual(TEXT("Water mesh preserves 6 vertices per water tile"),
		WaterSection->ProcVertexBuffer.Num(), ExpectedWaterTileCount * 6);
	if (WaterSection->ProcIndexBuffer.Num() != ExpectedWaterTileCount * 6 ||
		WaterSection->ProcVertexBuffer.Num() != ExpectedWaterTileCount * 6)
	{
		return false;
	}

	const double TileSize = static_cast<double>(Actor->TrainController.Config().tile_size_cm);
	const double ExpectedTriangleArea = 0.5 * TileSize * TileSize;
	auto ToGridCorner = [TileSize](const FVector& Position, FIntPoint& OutCorner) -> bool
	{
		const int32 CornerX = FMath::RoundToInt(Position.X / TileSize);
		const int32 CornerY = FMath::RoundToInt(Position.Y / TileSize);
		if (!FMath::IsNearlyEqual(Position.X, static_cast<double>(CornerX) * TileSize, 0.1) ||
			!FMath::IsNearlyEqual(Position.Y, static_cast<double>(CornerY) * TileSize, 0.1) ||
			!FMath::IsNearlyEqual(Position.Z, 0.0, 0.1))
		{
			return false;
		}
		OutCorner = FIntPoint(CornerX, CornerY);
		return true;
	};

	TMap<FIntPoint, int32> TriangleCountByTile;
	TMap<FIntPoint, TSet<FIntPoint>> CornersByTile;
	TMap<FIntPoint, TMap<FIntPoint, TArray<FColor>>> ColorsByTileCorner;
	const uint32 VertexCount = static_cast<uint32>(WaterSection->ProcVertexBuffer.Num());

	for (int32 IndexOffset = 0; IndexOffset < WaterSection->ProcIndexBuffer.Num(); IndexOffset += 3)
	{
		const uint32 I0 = WaterSection->ProcIndexBuffer[IndexOffset];
		const uint32 I1 = WaterSection->ProcIndexBuffer[IndexOffset + 1];
		const uint32 I2 = WaterSection->ProcIndexBuffer[IndexOffset + 2];
		if (!TestTrue(TEXT("Water triangle indices are in bounds"),
			I0 < VertexCount && I1 < VertexCount && I2 < VertexCount))
		{
			return false;
		}

		const FProcMeshVertex& V0 = WaterSection->ProcVertexBuffer[I0];
		const FProcMeshVertex& V1 = WaterSection->ProcVertexBuffer[I1];
		const FProcMeshVertex& V2 = WaterSection->ProcVertexBuffer[I2];

		FIntPoint C0 = FIntPoint::ZeroValue, C1 = FIntPoint::ZeroValue, C2 = FIntPoint::ZeroValue;
		if (!TestTrue(TEXT("Water triangle vertices lie on exact flat tile-grid corners"),
			ToGridCorner(V0.Position, C0) && ToGridCorner(V1.Position, C1) && ToGridCorner(V2.Position, C2)))
		{
			return false;
		}

		const int32 MinX = FMath::Min3(C0.X, C1.X, C2.X);
		const int32 MinY = FMath::Min3(C0.Y, C1.Y, C2.Y);
		const int32 MaxX = FMath::Max3(C0.X, C1.X, C2.X);
		const int32 MaxY = FMath::Max3(C0.Y, C1.Y, C2.Y);
		TestEqual(TEXT("Water triangle spans exactly one tile in X"), MaxX - MinX, 1);
		TestEqual(TEXT("Water triangle spans exactly one tile in Y"), MaxY - MinY, 1);

		const double Area = FVector::CrossProduct(V1.Position - V0.Position, V2.Position - V0.Position).Size() * 0.5;
		TestTrue(TEXT("Water triangle has exact half-tile area"),
			FMath::IsNearlyEqual(Area, ExpectedTriangleArea, 1.0));
		TestTrue(TEXT("Water triangle vertex normals point upward"),
			V0.Normal.Z > 0.99f && V1.Normal.Z > 0.99f && V2.Normal.Z > 0.99f);

		const FIntPoint TileCoord(MinX, MinY);
		TriangleCountByTile.FindOrAdd(TileCoord) += 1;
		TSet<FIntPoint>& TileCorners = CornersByTile.FindOrAdd(TileCoord);
		TileCorners.Add(C0);
		TileCorners.Add(C1);
		TileCorners.Add(C2);

		TMap<FIntPoint, TArray<FColor>>& CornerColorMap = ColorsByTileCorner.FindOrAdd(TileCoord);
		CornerColorMap.FindOrAdd(C0).Add(V0.Color);
		CornerColorMap.FindOrAdd(C1).Add(V1.Color);
		CornerColorMap.FindOrAdd(C2).Add(V2.Color);
	}

	TestEqual(TEXT("Water mesh covers only the expected water tiles"),
		TriangleCountByTile.Num(), ExpectedWaterTileCount);
	for (const FIntPoint& TileCoord : ExpectedWaterTiles)
	{
		const int32* TriCount = TriangleCountByTile.Find(TileCoord);
		if (!TestNotNull(TEXT("Expected water tile is present in water mesh"), TriCount))
		{
			return false;
		}
		TestEqual(TEXT("Each water tile emits exactly 2 triangles"), *TriCount, 2);

		const TSet<FIntPoint>* TileCorners = CornersByTile.Find(TileCoord);
		if (!TestNotNull(TEXT("Expected water tile has recorded corners"), TileCorners))
		{
			return false;
		}
		TestEqual(TEXT("Each water tile covers all 4 tile corners"), TileCorners->Num(), 4);
		TestTrue(TEXT("Water tile includes North corner"), TileCorners->Contains(FIntPoint(TileCoord.X, TileCoord.Y)));
		TestTrue(TEXT("Water tile includes West corner"), TileCorners->Contains(FIntPoint(TileCoord.X + 1, TileCoord.Y)));
		TestTrue(TEXT("Water tile includes South corner"), TileCorners->Contains(FIntPoint(TileCoord.X + 1, TileCoord.Y + 1)));
		TestTrue(TEXT("Water tile includes East corner"), TileCorners->Contains(FIntPoint(TileCoord.X, TileCoord.Y + 1)));
	}

	auto GetUniformCornerColor = [this, &ColorsByTileCorner](const FIntPoint& TileCoord, const FIntPoint& CornerCoord, FColor& OutColor) -> bool
	{
		const TMap<FIntPoint, TArray<FColor>>* CornerMap = ColorsByTileCorner.Find(TileCoord);
		if (!TestNotNull(TEXT("Tile has corner color records"), CornerMap))
		{
			return false;
		}
		const TArray<FColor>* Samples = CornerMap->Find(CornerCoord);
		if (!TestTrue(TEXT("Tile corner has at least one vertex color sample"), Samples != nullptr && Samples->Num() > 0))
		{
			return false;
		}
		OutColor = (*Samples)[0];
		for (int32 i = 1; i < Samples->Num(); ++i)
		{
			TestEqual(TEXT("Duplicate vertices on the same tile corner share one colour"),
				(*Samples)[i].ToString(), OutColor.ToString());
		}
		return true;
	};

	// 1) Shared vertices along the straight river/sea boundary (CornerX = 3, CornerY = 2..4) must agree.
	FColor River22_32, Sea32_32;
	if (!GetUniformCornerColor(FIntPoint(2, 2), FIntPoint(3, 2), River22_32) ||
		!GetUniformCornerColor(FIntPoint(3, 2), FIntPoint(3, 2), Sea32_32))
	{
		return false;
	}
	TestEqual(TEXT("Shared boundary corner (3,2) agrees between river (2,2) and sea (3,2)"),
		River22_32.ToString(), Sea32_32.ToString());

	FColor River22_33, River23_33, Sea32_33, Sea33_33;
	if (!GetUniformCornerColor(FIntPoint(2, 2), FIntPoint(3, 3), River22_33) ||
		!GetUniformCornerColor(FIntPoint(2, 3), FIntPoint(3, 3), River23_33) ||
		!GetUniformCornerColor(FIntPoint(3, 2), FIntPoint(3, 3), Sea32_33) ||
		!GetUniformCornerColor(FIntPoint(3, 3), FIntPoint(3, 3), Sea33_33))
	{
		return false;
	}
	TestEqual(TEXT("Shared interior boundary corner (3,3) agrees between river (2,2) and river (2,3)"),
		River22_33.ToString(), River23_33.ToString());
	TestEqual(TEXT("Shared interior boundary corner (3,3) agrees between river (2,2) and sea (3,2)"),
		River22_33.ToString(), Sea32_33.ToString());
	TestEqual(TEXT("Shared interior boundary corner (3,3) agrees between river (2,2) and sea (3,3)"),
		River22_33.ToString(), Sea33_33.ToString());

	FColor River23_34, Sea33_34;
	if (!GetUniformCornerColor(FIntPoint(2, 3), FIntPoint(3, 4), River23_34) ||
		!GetUniformCornerColor(FIntPoint(3, 3), FIntPoint(3, 4), Sea33_34))
	{
		return false;
	}
	TestEqual(TEXT("Shared boundary corner (3,4) agrees between river (2,3) and sea (3,3)"),
		River23_34.ToString(), Sea33_34.ToString());

	// 2) Outer river and outer sea corners keep distinct colours, and shared seam corners blend between them.
	FColor OuterRiver22, OuterRiver23FromTop, OuterRiver23FromBottom, OuterRiver24;
	if (!GetUniformCornerColor(FIntPoint(2, 2), FIntPoint(2, 2), OuterRiver22) ||
		!GetUniformCornerColor(FIntPoint(2, 2), FIntPoint(2, 3), OuterRiver23FromTop) ||
		!GetUniformCornerColor(FIntPoint(2, 3), FIntPoint(2, 3), OuterRiver23FromBottom) ||
		!GetUniformCornerColor(FIntPoint(2, 3), FIntPoint(2, 4), OuterRiver24))
	{
		return false;
	}
	TestEqual(TEXT("Outer river corner (2,3) on tile (2,2) matches outer river colour"),
		OuterRiver23FromTop.ToString(), OuterRiver22.ToString());
	TestEqual(TEXT("Outer river corner (2,3) on tile (2,3) matches outer river colour"),
		OuterRiver23FromBottom.ToString(), OuterRiver22.ToString());
	TestEqual(TEXT("Outer river corner (2,4) matches outer river colour"),
		OuterRiver24.ToString(), OuterRiver22.ToString());

	FColor OuterSea42, OuterSea43FromTop, OuterSea43FromBottom, OuterSea44;
	if (!GetUniformCornerColor(FIntPoint(3, 2), FIntPoint(4, 2), OuterSea42) ||
		!GetUniformCornerColor(FIntPoint(3, 2), FIntPoint(4, 3), OuterSea43FromTop) ||
		!GetUniformCornerColor(FIntPoint(3, 3), FIntPoint(4, 3), OuterSea43FromBottom) ||
		!GetUniformCornerColor(FIntPoint(3, 3), FIntPoint(4, 4), OuterSea44))
	{
		return false;
	}
	TestEqual(TEXT("Outer sea corner (4,3) on tile (3,2) matches outer sea colour"),
		OuterSea43FromTop.ToString(), OuterSea42.ToString());
	TestEqual(TEXT("Outer sea corner (4,3) on tile (3,3) matches outer sea colour"),
		OuterSea43FromBottom.ToString(), OuterSea42.ToString());
	TestEqual(TEXT("Outer sea corner (4,4) matches outer sea colour"),
		OuterSea44.ToString(), OuterSea42.ToString());

	TestNotEqual(TEXT("Outer river corners and outer sea corners remain distinct colours"),
		OuterRiver22.ToString(), OuterSea42.ToString());
	TestNotEqual(TEXT("Shared river/sea boundary corner differs from pure outer river colour"),
		River22_33.ToString(), OuterRiver22.ToString());
	TestNotEqual(TEXT("Shared river/sea boundary corner differs from pure outer sea colour"),
		River22_33.ToString(), OuterSea42.ToString());
	// The straight boundary is an equal mix. Allow one byte of rounding at upload.
	const auto IsMidpoint = [](uint8 Mixed, uint8 River, uint8 Sea)
	{
		return FMath::Abs(2 * Mixed - River - Sea) <= 2;
	};
	TestTrue(TEXT("The shared colour is halfway between the two natural water classes"),
		IsMidpoint(River22_33.R, OuterRiver22.R, OuterSea42.R) &&
		IsMidpoint(River22_33.G, OuterRiver22.G, OuterSea42.G) &&
		IsMidpoint(River22_33.B, OuterRiver22.B, OuterSea42.B));

	// 3) Canal and Lock tiles must not be averaged with adjacent natural water tiles.
	auto VerifyUniformTileColor = [this, &GetUniformCornerColor](const FIntPoint& TileCoord, const TCHAR* Label, FColor& OutColor) -> bool
	{
		FColor C00, C10, C11, C01;
		if (!GetUniformCornerColor(TileCoord, FIntPoint(TileCoord.X, TileCoord.Y), C00) ||
			!GetUniformCornerColor(TileCoord, FIntPoint(TileCoord.X + 1, TileCoord.Y), C10) ||
			!GetUniformCornerColor(TileCoord, FIntPoint(TileCoord.X + 1, TileCoord.Y + 1), C11) ||
			!GetUniformCornerColor(TileCoord, FIntPoint(TileCoord.X, TileCoord.Y + 1), C01))
		{
			return false;
		}
		TestEqual(*FString::Printf(TEXT("%s West corner matches North corner"), Label), C10.ToString(), C00.ToString());
		TestEqual(*FString::Printf(TEXT("%s South corner matches North corner"), Label), C11.ToString(), C00.ToString());
		TestEqual(*FString::Printf(TEXT("%s East corner matches North corner"), Label), C01.ToString(), C00.ToString());
		OutColor = C00;
		return true;
	};

	FColor CanalColor, AdjacentSeaColor;
	if (!VerifyUniformTileColor(FIntPoint(8, 2), TEXT("Canal (8,2)"), CanalColor) ||
		!VerifyUniformTileColor(FIntPoint(9, 2), TEXT("Sea (9,2) next to canal"), AdjacentSeaColor))
	{
		return false;
	}
	TestEqual(TEXT("Sea tile next to canal retains unaveraged outer sea colour on all corners"),
		AdjacentSeaColor.ToString(), OuterSea42.ToString());
	TestNotEqual(TEXT("Canal retains distinct colour from adjacent sea"),
		CanalColor.ToString(), OuterSea42.ToString());
	TestNotEqual(TEXT("Canal retains distinct colour from river"),
		CanalColor.ToString(), OuterRiver22.ToString());

	FColor LockColor, AdjacentRiverColor;
	if (!VerifyUniformTileColor(FIntPoint(8, 5), TEXT("Lock (8,5)"), LockColor) ||
		!VerifyUniformTileColor(FIntPoint(9, 5), TEXT("River (9,5) next to lock"), AdjacentRiverColor))
	{
		return false;
	}
	TestEqual(TEXT("River tile next to lock retains unaveraged outer river colour on all corners"),
		AdjacentRiverColor.ToString(), OuterRiver22.ToString());
	TestNotEqual(TEXT("Lock retains distinct colour from adjacent river"),
		LockColor.ToString(), OuterRiver22.ToString());
	TestNotEqual(TEXT("Lock retains distinct colour from sea"),
		LockColor.ToString(), OuterSea42.ToString());
	TestNotEqual(TEXT("Lock retains distinct colour from canal"),
		LockColor.ToString(), CanalColor.ToString());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
