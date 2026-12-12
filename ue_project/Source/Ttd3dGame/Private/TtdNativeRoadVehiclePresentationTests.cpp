#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "TtdGameWorldActor.h"
#include "presentation_3d/NativeVehiclePresentation.hpp"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTtdNativeRoadVehiclePresentationSyncTest,
	"Ttd3d.NativeVehicles.RoadBodySync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTtdNativeRoadVehiclePresentationSyncTest::RunTest(const FString& Parameters)
{
	UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false,
		FName(TEXT("TTD3D_NativeRoadVehiclePresentationSyncTestWorld")));
	if (!TestNotNull(TEXT("Transient test world can be created without starting a helper"), TestWorld)) return false;
	ATtdGameWorldActor* Actor = TestWorld->SpawnActor<ATtdGameWorldActor>();
	if (!TestNotNull(TEXT("Native-world actor can spawn without starting its BeginPlay helper"), Actor))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}

	UStaticMesh* TestMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Engine cube mesh is available for instanced presentation"), TestMesh))
	{
		TestWorld->DestroyWorld(false);
		return false;
	}
	for (UInstancedStaticMeshComponent* Component : {Actor->BusInstances.Get(), Actor->TruckInstances.Get(),
		Actor->TankTruckInstances.Get(), Actor->BoxTruckInstances.Get()})
	{
		if (!TestNotNull(TEXT("Road body instance component is constructed"), Component))
		{
			TestWorld->DestroyWorld(false);
			return false;
		}
		Component->SetStaticMesh(TestMesh);
	}
	Actor->bNativeOpenTTDViewActive = true;

	FTtdOpenTTDRegionSnapshot& Snapshot = Actor->NativeOpenTTDSnapshot;
	Ttd3dBridge::CargoRecord LiquidCargo{};
	LiquidCargo.cargo_type = 1;
	LiquidCargo.reserved[0] = 1u << 6;
	Snapshot.Cargos.Add(LiquidCargo);
	Ttd3dBridge::CargoRecord BulkCargo{};
	BulkCargo.cargo_type = 2;
	BulkCargo.reserved[0] = 1u << 4;
	Snapshot.Cargos.Add(BulkCargo);
	Ttd3dBridge::CargoRecord MixedBusCargo{};
	MixedBusCargo.cargo_type = 3;
	MixedBusCargo.reserved[0] = (1u << 6) | (1u << 4);
	Snapshot.Cargos.Add(MixedBusCargo);

	auto MakeRoadVehicle = [](uint32 Id, uint16 CargoType, uint8 RoleFlags, int32 X, uint8 Direction)
	{
		Ttd3dBridge::VehicleRecord Vehicle{};
		Vehicle.id = Id;
		Vehicle.vehicle_type = 1;
		Vehicle.cargo_type = CargoType;
		Vehicle.role_flags = RoleFlags;
		Vehicle.x = X;
		Vehicle.y = 20 * 16;
		Vehicle.direction = Direction;
		return Vehicle;
	};
	Snapshot.Vehicles.Add(MakeRoadVehicle(101, 3, 0x04, 10 * 16, 1)); // Bus role wins over mixed cargo classes.
	Snapshot.Vehicles.Add(MakeRoadVehicle(102, 1, 0, 16 * 16, 5));  // Liquid cargo.
	Snapshot.Vehicles.Add(MakeRoadVehicle(103, 2, 0, 22 * 16, 5));  // Bulk cargo.
	Snapshot.Vehicles.Add(MakeRoadVehicle(104, 99, 0, 28 * 16, 5)); // Missing cargo metadata.

	Actor->SyncNativeOpenTTDVehicles();
	TestEqual(TEXT("Bus role is routed to the bus component"), Actor->BusInstances->GetInstanceCount(), 1);
	TestEqual(TEXT("Liquid cargo is routed to the tank truck component"), Actor->TankTruckInstances->GetInstanceCount(), 1);
	TestEqual(TEXT("Bulk cargo is routed to the tipper component"), Actor->TruckInstances->GetInstanceCount(), 1);
	TestEqual(TEXT("Missing cargo metadata falls back to the box truck component"), Actor->BoxTruckInstances->GetInstanceCount(), 1);

	// Isolate ID 102 so the following count assertions prove one vehicle moves
	// between exactly one old and one new body component.
	const Ttd3dBridge::VehicleRecord RefitVehicle = Snapshot.Vehicles[1];
	Snapshot.Vehicles.Reset();
	Snapshot.Vehicles.Add(RefitVehicle);
	Actor->SyncNativeOpenTTDVehicles();
	FTransform OldTankTransform;
	if (!TestTrue(TEXT("Initial tank presentation has an instance transform"),
		Actor->TankTruckInstances->GetInstanceTransform(0, OldTankTransform, false))) return false;

	// Refit the same native vehicle ID to a bus and move/turn it. The body component
	// changes, but interpolation should begin at the prior component's last pose.
	Actor->NativeVehicleInterpolationElapsed = 0.4f;
	Actor->NativeVehicleInterpolationDuration = 1.0f;
	Snapshot.Vehicles[0].role_flags = 0x04;
	Snapshot.Vehicles[0].cargo_type = 3;
	Snapshot.Vehicles[0].x = 30 * 16;
	Snapshot.Vehicles[0].direction = 3;
	Actor->SyncNativeOpenTTDVehicles();
	TestEqual(TEXT("Refit removes the old tank instance"), Actor->TankTruckInstances->GetInstanceCount(), 0);
	TestEqual(TEXT("Refit adds exactly one instance to the new bus component"), Actor->BusInstances->GetInstanceCount(), 1);
	TestEqual(TEXT("Unrelated tipper component stays empty in the isolated refit"), Actor->TruckInstances->GetInstanceCount(), 0);
	TestEqual(TEXT("Unrelated box component stays empty in the isolated refit"), Actor->BoxTruckInstances->GetInstanceCount(), 0);

	FTransform BusRefitStart;
	if (!TestTrue(TEXT("Refit bus instance transform is readable"),
		Actor->BusInstances->GetInstanceTransform(0, BusRefitStart, false))) return false;
	TestTrue(TEXT("Same-ID refit preserves the previous world position at interpolation start"),
		BusRefitStart.GetLocation().Equals(OldTankTransform.GetLocation(), 0.1f));
	TestTrue(TEXT("Same-ID refit preserves the previous heading at interpolation start"),
		BusRefitStart.GetRotation().AngularDistance(OldTankTransform.GetRotation()) < 0.001f);
	TestTrue(TEXT("Same-ID refit preserves the native vehicle instance scale"),
		BusRefitStart.GetScale3D().Equals(FVector(ttd3d::presentation::kNativeVehicleInstanceScale), 0.001f));

	Actor->UpdateNativeVehiclePresentation(0.2f);
	FTransform MidRefitTransform;
	if (!TestTrue(TEXT("Interpolated refit transform is readable"),
		Actor->BusInstances->GetInstanceTransform(0, MidRefitTransform, false))) return false;
	const FVector ExpectedRefitTarget(
		static_cast<float>(Snapshot.Vehicles[0].x) * (Actor->TrainController.Config().tile_size_cm / 16.0f),
		static_cast<float>(Snapshot.Vehicles[0].y) * (Actor->TrainController.Config().tile_size_cm / 16.0f),
		ttd3d::presentation::NativeVehicleWorldZCm(Snapshot.Vehicles[0].vehicle_type,
			Snapshot.Vehicles[0].z, Actor->TrainController.Config().height_step_cm));
	TestTrue(TEXT("Refit moves continuously between the old and new positions"),
		MidRefitTransform.GetLocation().Equals(FMath::Lerp(OldTankTransform.GetLocation(), ExpectedRefitTarget, 0.5f), 0.1f));
	TestTrue(TEXT("Refit interpolation reaches the new heading continuously"),
		FMath::Abs(MidRefitTransform.GetRotation().AngularDistance(OldTankTransform.GetRotation())) > 0.1f);
	TestTrue(TEXT("Interpolated refit scale remains stable"),
		MidRefitTransform.GetScale3D().Equals(FVector(ttd3d::presentation::kNativeVehicleInstanceScale), 0.001f));

	// Unknown/missing cargo metadata remains a closed box even when the vehicle
	// was previously rendered with a bus body under the same native ID.
	Snapshot.Cargos.Reset();
	Snapshot.Vehicles[0].role_flags = 0;
	Snapshot.Vehicles[0].cargo_type = 99;
	Actor->SyncNativeOpenTTDVehicles();
	TestEqual(TEXT("Missing cargo refit removes the bus body"), Actor->BusInstances->GetInstanceCount(), 0);
	TestEqual(TEXT("Missing cargo refit uses exactly one box body"), Actor->BoxTruckInstances->GetInstanceCount(), 1);

	// Match map-generation replacement/session reset: clear the authoritative
	// snapshot and previous presentation state, then run the real sync path.
	Snapshot = FTtdOpenTTDRegionSnapshot{};
	Actor->NativeVehiclePresentations.Reset();
	Actor->NativeVehicleInterpolationElapsed = 0.0f;
	Actor->SyncNativeOpenTTDVehicles();
	TestEqual(TEXT("Map reset clears bus instances"), Actor->BusInstances->GetInstanceCount(), 0);
	TestEqual(TEXT("Map reset clears tipper instances"), Actor->TruckInstances->GetInstanceCount(), 0);
	TestEqual(TEXT("Map reset clears tank instances"), Actor->TankTruckInstances->GetInstanceCount(), 0);
	TestEqual(TEXT("Map reset clears box instances"), Actor->BoxTruckInstances->GetInstanceCount(), 0);
	TestTrue(TEXT("Map reset drops prior per-ID interpolation state"), Actor->NativeVehiclePresentations.IsEmpty());

	TestWorld->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
