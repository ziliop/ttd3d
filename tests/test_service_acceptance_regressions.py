#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_service_acceptance_regressions.py.

Never launches OpenTTD, never touches dist/, never opens real Win32 shared memory.
"""

from __future__ import annotations

import ast
from dataclasses import dataclass
import importlib.util
import pathlib
import subprocess
import sys
import unittest
from unittest.mock import patch
from types import SimpleNamespace

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS_PATH = REPO_ROOT / "tools" / "test_service_acceptance_regressions.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_service_acceptance_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 bridge and path semantics")

sr = _load_harness()


@dataclass
class FakeTile:
    x: int
    y: int
    tile_type: int = 0
    slope: int = 0
    corner_north_height: int = 2


@dataclass
class FakeEntity:
    id: int
    tile_x: int
    tile_y: int
    kind: int = 1
    station_kind: str = "rail"


@dataclass
class FakeOrder:
    vehicle_id: int
    order_index: int
    destination: int
    order_type: int = 1


@dataclass
class FakeVehicle:
    id: int
    vehicle_type: int
    engine_id: int = 0
    cargo_type: int = 0


class FakeProc:
    def __init__(self, exit_code: int = 0):
        self.exit_code = exit_code
        self.returncode: int | None = None

    def poll(self) -> int | None:
        return self.returncode

    def wait(self, timeout: float | None = None) -> int:
        if self.returncode is None:
            self.returncode = self.exit_code
        return self.returncode

    def terminate(self) -> None:
        if self.returncode is None:
            self.returncode = -15

    def kill(self) -> None:
        self.returncode = -9


class FakeSharedState:
    def __init__(self, *, save_path: pathlib.Path | None = None, on_request=None):
        self._on_request = on_request
        self._request_sequence = 0
        self.magic = sr.EXPECTED_MAGIC
        self.version = sr.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1
        self.save_path = save_path

        self.response_sequence = 0
        self.status = sr.STATUS_READY
        self.request_kind = 0
        self.request_argument = 0
        self.request_x = 0
        self.request_y = 0
        self.request_width = 0
        self.request_height = 0
        self.request_station_id = 0xFFFFFFFF
        self.request_expected_map_generation = 0

        self.command_result = 0
        self.command_error = 0
        self.command_cost = 0

        self.company_valid = 1
        self.company_money = 100_000
        self.company_loan = 100_000

        self.tiles = [FakeTile(x=x, y=y) for y in range(20, 35) for x in range(20, 36)]
        self.tile_count = len(self.tiles)
        self.depots: dict[tuple[int, int], str] = {}
        self.canal_tiles: set[tuple[int, int]] = set()
        self.entities: list[FakeEntity] = []
        self.entity_count = 0
        self.road_types = [
            SimpleNamespace(type=0, flags=0x03),
            SimpleNamespace(type=1, flags=0x07),
        ]
        self.road_type_count = len(self.road_types)
        self.engines = [
            SimpleNamespace(id=0, vehicle_type=1, cargo_type=0, capacity=31, reserved=(0, 0, 0)),
            SimpleNamespace(id=4, vehicle_type=1, cargo_type=0, capacity=40, reserved=(0, 1, 0)),
        ]
        self.engine_count = len(self.engines)
        self.vehicles: list[FakeVehicle] = []
        self.vehicle_count = 0
        self.vehicle_details: list[FakeVehicle] = []
        self.vehicle_detail_count = 0
        self.vehicle_orders: list[FakeOrder] = []
        self.vehicle_order_count = 0
        self.vehicle_orders_truncated = 0
        self.requests_seen: list[int] = []

    @property
    def request_sequence(self) -> int:
        return self._request_sequence

    @request_sequence.setter
    def request_sequence(self, value: int) -> None:
        self._request_sequence = value
        self.requests_seen.append(int(self.request_kind))
        if self._on_request is not None and self._on_request(self, value):
            return
        self._default_handle(value)

    def _default_handle(self, seq: int) -> None:
        kind = int(self.request_kind)
        x, y, arg = int(self.request_x), int(self.request_y), int(self.request_argument)
        if kind == sr.REQ_REGION_SNAPSHOT:
            self.status = sr.STATUS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_INCREASE_LOAN:
            self.company_loan += 10_000
            self.company_money += 10_000
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_BUILD_RAIL_DEPOT:
            self.depots[(x, y)] = "rail"
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_BUILD_ROAD_DEPOT:
            rt = (arg >> 8) & 0xFF
            self.depots[(x, y)] = "tram" if rt == 1 else "road"
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_BUILD_CANAL_LINE:
            for cy in range(min(y, int(self.request_height)), max(y, int(self.request_height)) + 1):
                for cx in range(min(x, int(self.request_width)), max(x, int(self.request_width)) + 1):
                    self.canal_tiles.add((cx, cy))
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_BUILD_SHIP_DEPOT:
            ok = (x, y) in self.canal_tiles
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1 if ok else 0
            self.command_error = 0 if ok else 501
            if ok:
                self.depots[(x, y)] = "ship"
        elif kind == sr.REQ_BUILD_AIRPORT:
            self.depots[(x, y)] = "air"
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (sr.REQ_BUILD_RAIL_STATION, sr.REQ_BUILD_ROAD_STOP):
            sk = "rail" if kind == sr.REQ_BUILD_RAIL_STATION else "road"
            self.entities.append(FakeEntity(id=40 + len(self.entities), tile_x=x, tile_y=y, station_kind=sk))
            self.entity_count = len(self.entities)
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_LIST_ENTITIES:
            self.status = sr.STATUS_ENTITY_DIRECTORY_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_BUY_TRAIN:
            ok = self.depots.get((x, y)) == "rail"
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1 if ok else 0
            self.command_error = 0 if ok else 502
            if ok:
                self.vehicles.append(FakeVehicle(id=100 + len(self.vehicles), vehicle_type=0))
                self.vehicle_count = len(self.vehicles)
                self.vehicle_details = self.vehicles
                self.vehicle_detail_count = len(self.vehicles)
        elif kind == sr.REQ_BUY_ROAD_VEHICLE:
            if arg not in (0, 4):
                ok = False
            else:
                want = "tram" if arg == 4 else "road"
                ok = self.depots.get((x, y)) == want
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1 if ok else 0
            self.command_error = 0 if ok else 503
            if ok:
                self.vehicles.append(FakeVehicle(id=200 + len(self.vehicles), vehicle_type=1, engine_id=arg))
                self.vehicle_count = len(self.vehicles)
                self.vehicle_details = self.vehicles
                self.vehicle_detail_count = len(self.vehicles)
        elif kind in (sr.REQ_BUY_SHIP, sr.REQ_BUY_AIRCRAFT):
            want = "ship" if kind == sr.REQ_BUY_SHIP else "air"
            ok = self.depots.get((x, y)) == want
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1 if ok else 0
            self.command_error = 0 if ok else 504
        elif kind == sr.REQ_REFIT_VEHICLE:
            ok = y != 63
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1 if ok else 0
            self.command_error = 0 if ok else 505
        elif kind == sr.REQ_INSERT_STATION_ORDER:
            veh = next((v for v in self.vehicles if v.id == x), None)
            st = next((e for e in self.entities if e.id == y), None)
            existing = [o for o in self.vehicle_orders if o.vehicle_id == x]
            insert_at = len(existing) if arg == 0xFF else arg
            compatible = (
                veh is not None
                and st is not None
                and ((veh.vehicle_type == 0 and st.station_kind == "rail") or (veh.vehicle_type == 1 and st.station_kind == "road"))
                and insert_at <= len(existing)
            )
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1 if compatible else 0
            self.command_error = 0 if compatible else 506
            if compatible:
                self.vehicle_orders.append(FakeOrder(vehicle_id=x, order_index=insert_at, destination=y))
                self.vehicle_order_count = len(self.vehicle_orders)
        elif kind == sr.REQ_FLEET_SNAPSHOT:
            self.status = sr.STATUS_FLEET_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_QUICK_SAVE:
            if self.save_path is not None:
                self.save_path.parent.mkdir(parents=True, exist_ok=True)
                self.save_path.write_bytes(b"private fixture")
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_QUICK_LOAD:
            self.map_generation += 1
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sr.REQ_CONFIRMED_QUIT:
            self.status = sr.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        else:
            self.status = 2
            self.command_result = 0
            self.command_error = 0xFFFFFFFB
        self.response_sequence = seq


class FakeKernel32:
    def __init__(self, *, mapping_exists: bool = False):
        self.mapping_exists = mapping_exists
        self.request_mutex_exists = False
        self.last_error = 0
        self._next = 100
        self.names: list[str] = []

    def get_last_error(self) -> int:
        return self.last_error

    def set_last_error(self, value: int) -> None:
        self.last_error = value

    def CreateMutexW(self, _sa, _own, name: str) -> int:
        self.names.append(name)
        self.last_error = 0
        self._next += 1
        return self._next

    def OpenMutexW(self, _acc, _inh, name: str) -> int:
        self.names.append(name)
        if self.request_mutex_exists:
            self._next += 1
            return self._next
        self.last_error = sr.ERROR_FILE_NOT_FOUND
        return 0

    def OpenFileMappingW(self, _acc, _inh, name: str) -> int:
        self.names.append(name)
        if self.mapping_exists:
            self._next += 1
            return self._next
        self.last_error = sr.ERROR_FILE_NOT_FOUND
        return 0

    def MapViewOfFile(self, *_args) -> int:
        return 999

    def UnmapViewOfFile(self, _v: int) -> int:
        return 1

    def WaitForSingleObject(self, _m: int, _ms: int) -> int:
        return sr.WAIT_OBJECT_0

    def ReleaseMutex(self, _m: int) -> int:
        return 1

    def CloseHandle(self, _h: int) -> int:
        return 1


class ServiceAcceptanceRegressionTests(unittest.TestCase):
    def test_no_assert_statements_in_harness(self) -> None:
        tree = ast.parse(HARNESS_PATH.read_text(encoding="utf-8"), filename=str(HARNESS_PATH))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [])

    def test_dynamic_protocol_version_matches_header(self) -> None:
        self.assertEqual(sr.EXPECTED_VERSION, 169)
        self.assertIn("v169.CommandParity1", sr.MAPPING_NAME)

    def test_bridge_cpp_uses_get_if_valid_and_0xff_append(self) -> None:
        bridge = (REPO_ROOT / "third_party" / "openttd" / "src" / "ttd3d_bridge.cpp").read_text(
            encoding="utf-8"
        )
        start = bridge.index("void ProcessInsertStationOrderCommand(")
        end = bridge.index("void ProcessStartStopVehicleCommand(", start)
        fn = bridge[start:end]
        self.assertIn("Vehicle::GetIfValid", fn)
        self.assertIn("Station::GetIfValid", fn)
        self.assertIn("IsPrimaryVehicle()", fn)
        self.assertIn("order_index == UINT8_MAX", fn)
        self.assertNotIn("Vehicle::Get(", fn)
        self.assertNotIn("Station::Get(", fn)
        self.assertIn("out.entity_id = GetDepotIndex(tile).base();", bridge)
        self.assertIn("IsShipDepotTile(tile)", bridge)

    def test_full_offline_mock_service_acceptance_regressions(self) -> None:
        kernel = FakeKernel32()
        proc = FakeProc(exit_code=0)
        holder: dict[str, FakeSharedState] = {}
        logs: list[str] = []

        def fake_popen(cmd, **kwargs):
            cfg = pathlib.Path(cmd[cmd.index("-c") + 1])
            self.assertEqual(cfg.name, "ttd3d-" + "d" * 32 + ".cfg")
            self.assertEqual(kwargs["env"]["TTD3D_BRIDGE_INSTANCE"], "d" * 32)
            kernel.mapping_exists = True
            kernel.request_mutex_exists = True
            holder["state"] = FakeSharedState(save_path=cfg.parent / "save" / "ttd3d_quick.sav")
            return proc

        with patch.object(sr, "verify_wagon_purchase_consists"):
            rc = sr.run_live_regressions(
                sr.FIXED_OPENTTD_EXE,
                require_exe_exists=False,
                kernel32=kernel,
                get_last_error=kernel.get_last_error,
                set_last_error=kernel.set_last_error,
                popen_factory=fake_popen,
                view_to_state=lambda _v: holder["state"],
                token_factory=lambda: "d" * 32,
                sleep=lambda _s: None,
                log=logs.append,
            )
        self.assertEqual(rc, 0)
        self.assertTrue(all(n.endswith(".Test." + "d" * 32) for n in kernel.names))
        self.assertTrue(any("depot_checks" in line for line in logs))

    def test_wagon_fixture_checks_vehicle_ids_and_consists(self) -> None:
        class FixtureClient:
            def __init__(self, broken: bool = False, truncated: bool = False) -> None:
                self.state = SimpleNamespace(
                    vehicles_truncated=int(truncated), vehicle_count=0, vehicles=[], local_company=0,
                    engine_count=2, engines=[
                        SimpleNamespace(id=1, vehicle_type=0, flags=1, purchase_cost=1),
                        SimpleNamespace(id=2, vehicle_type=0, flags=0, purchase_cost=2),
                    ],
                )
                self.stage = 0
                self.broken = broken

            def command(self, *_args, **_kwargs):
                self.stage += 1

            def request(self, *_args, **_kwargs):
                rows = {
                    0: [],
                    1: [(90, 8, 90)],
                    2: [(90, 0, 4), (4, 1, 4), (7, 2, 4)],
                    3: [(90, 0, 4), (4, 1, 4), (7, 2, 4), (3, 0, 90 if self.broken else 4)],
                    4: [(90, 0, 4), (4, 1, 4), (7, 2, 4), (3, 0, 4), (5, 1, 5)],
                    5: [(90, 0, 4), (4, 1, 4), (7, 2, 4), (3, 0, 4), (5, 1, 5), (6, 8, 6)],
                }[self.stage]
                self.state.vehicles = [SimpleNamespace(id=i, vehicle_type=0, owner=0, role_flags=role,
                                                       consist_head_id=head, next_vehicle_id=0xFFFF)
                                       for i, role, head in rows]
                self.state.vehicle_count = len(rows)

        sr.verify_wagon_purchase_consists(FixtureClient(), 4, 5)
        with self.assertRaisesRegex(sr.BridgeResponseError, "not attached to sole engine"):
            sr.verify_wagon_purchase_consists(FixtureClient(broken=True), 4, 5)
        with self.assertRaisesRegex(sr.BridgeResponseError, "truncated"):
            sr.verify_wagon_purchase_consists(FixtureClient(truncated=True), 4, 5)

    def test_truncated_order_snapshot_rejected(self) -> None:
        st = FakeSharedState()
        st.vehicle_orders = [FakeOrder(100, 0, 40), FakeOrder(100, 1, 41)]
        st.vehicle_order_count = 2
        sr.verify_orders_exact(st, 100, (40, 41))
        st.vehicle_orders_truncated = 1
        with self.assertRaisesRegex(sr.BridgeResponseError, "Order snapshot truncated"):
            sr.verify_orders_exact(st, 100, (40, 41))

    def test_cash_drift_on_rejected_purchase_raises(self) -> None:
        def drift(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == sr.REQ_BUY_ROAD_VEHICLE:
                st.company_money -= 250
                st.status = sr.STATUS_COMMAND_COMPLETE
                st.command_result = 0
                st.command_error = 503
                st.response_sequence = seq
                return True
            return False

        st = FakeSharedState(on_request=drift)
        client = sr.BridgeClient(st, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _: None)
        with self.assertRaisesRegex(sr.BridgeResponseError, "drifted cash"):
            client.expect_rejected_zero_cash_drift(sr.REQ_BUY_ROAD_VEHICLE, "RejectBus", arg=0, x=20, y=22)

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, sys
if __debug__:
    raise SystemExit("Expected -O")
spec = importlib.util.spec_from_file_location("sr_opt", {str(HARNESS_PATH)!r})
mod = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = mod
spec.loader.exec_module(mod)
try:
    mod.validate_executable_path(r"C:\\wrong\\openttd.exe", require_exists=False)
except mod.RegressionSafetyError:
    pass
else:
    raise SystemExit("exe check skipped under -O")
print("OPT_OK")
"""
        proc = subprocess.run(
            [sys.executable, "-B", "-O", "-c", script],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        self.assertIn("OPT_OK", proc.stdout)

    def test_single_tile_road_command_uses_full_road_bits(self) -> None:
        bridge_cpp = REPO_ROOT / "third_party" / "openttd" / "src" / "ttd3d_bridge.cpp"
        text = bridge_cpp.read_text(encoding="utf-8")
        start = text.index("void ProcessSingleRoadCommand(")
        end = text.index("void ProcessBuildRailDepotCommand(", start)
        body = text[start:end]
        self.assertIn("if (start_tile == end_tile)", body)
        self.assertIn("(axis == Axis::X) ? ROAD_X : ROAD_Y", body)
        self.assertIn("Command<Commands::BuildRoad>::Do(", body)
        self.assertIn("Command<Commands::BuildRoad>::Post(", body)
        self.assertIn("if (quote_only)", body)

    def test_buy_wagon_uses_created_id_and_waits_for_move(self) -> None:
        source = (REPO_ROOT / "third_party/openttd/src/ttd3d_bridge.cpp").read_text(encoding="utf-8")
        start = source.index("void OnTrainBuilt(Commands cmd")
        end = source.index("void CaptureMultiplayerChat(", start)
        body = source[start:end]
        self.assertIn("RailVehicleType::Wagon", body)
        self.assertIn("selection.AddFront(t->index.base())", body)
        self.assertIn("!selection.ShouldMove()", body)
        self.assertIn("VehicleID{selection.wagon}, last->index, false", body)
        self.assertIn("pending_wagon_move = true", body)
        self.assertIn("!posted && active_command_sequence == sequence", body)
        self.assertNotIn("IsFreeWagon()", body)
        network = source[source.index("void NetworkCommandComplete("):]
        self.assertIn("wagon_move_source != source", network)
        self.assertIn("wagon_move_destination != destination", network)
        self.assertIn("Wagon purchased but coupling failed", source)
        self.assertIn("VehicleID{created_vehicle_id}", network)
        command = (REPO_ROOT / "third_party/openttd/src/command_func.h").read_text(encoding="utf-8")
        self.assertIn("created_vehicle_id = std::get<1>(res).base()", command)

    def test_road_depot_connects_spur_to_adjacent_road(self) -> None:
        bridge_cpp = REPO_ROOT / "third_party" / "openttd" / "src" / "ttd3d_bridge.cpp"
        text = bridge_cpp.read_text(encoding="utf-8")
        start = text.index("void ProcessBuildRoadDepotCommand(")
        end = text.index("void ProcessBuildRailWaypointCommand(", start)
        body = text[start:end]
        self.assertIn("TileAddByDiagDir(tile, depot_direction)", body)
        self.assertIn("DiagDirToRoadBits(ReverseDiagDir(depot_direction))", body)
        self.assertIn("Command<Commands::BuildRoad>::Post(", body)
        self.assertLess(body.index("Commands::BuildRoad>::Post("), body.index("Commands::BuildRoadDepot>::Post("))


if __name__ == "__main__":
    unittest.main()
