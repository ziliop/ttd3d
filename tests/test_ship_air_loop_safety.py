#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_ship_air_loops.py.

Never launches OpenTTD, never touches dist/, never opens real Win32 shared memory.
"""

from __future__ import annotations

import ast
from dataclasses import dataclass
import importlib.util
import pathlib
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS_PATH = REPO_ROOT / "tools" / "test_ship_air_loops.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_ship_air_loop_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 bridge and path semantics")

sa = _load_harness()


@dataclass
class FakeTile:
    x: int
    y: int
    tile_type: int = 0
    slope: int = 0
    corner_north_height: int = 2
    entity_id: int = 0


@dataclass
class FakeEntity:
    id: int
    tile_x: int
    tile_y: int
    kind: int = 1
    cargo_acceptance_mask: int = 0x05  # Passengers (bit 0) + Mail (bit 2)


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
    role_flags: int = 1
    cargo_type: int = 0
    cargo_capacity: int = 50
    order_destination: int = 0
    current_order_type: int = 0
    current_order_index: int = 0


class FakeProc:
    def __init__(self, pid: int = 4242, exit_code: int = 0):
        self.pid = pid
        self.exit_code = exit_code
        self.returncode: int | None = None
        self.terminated = False

    def poll(self) -> int | None:
        return self.returncode

    def wait(self, timeout: float | None = None) -> int:
        if self.returncode is None:
            self.returncode = self.exit_code
        return self.returncode

    def terminate(self) -> None:
        self.terminated = True
        if self.returncode is None:
            self.returncode = -15

    def kill(self) -> None:
        self.returncode = -9


class FakeSharedState:
    def __init__(self, *, save_path: pathlib.Path | None = None, on_request=None):
        self._on_request = on_request
        self._request_sequence = 0
        self.magic = sa.EXPECTED_MAGIC
        self.version = sa.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1
        self.save_path = save_path

        self.response_sequence = 0
        self.status = sa.STATUS_READY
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

        # Build a tiny deterministic grid with two 4x3 clear patches, two coast slopes, and flat water
        tiles: list[FakeTile] = []
        for y in range(10, 35):
            for x in range(10, 40):
                if y >= 28:
                    tiles.append(FakeTile(x=x, y=y, tile_type=6, slope=0, corner_north_height=0))
                elif y == 27 and x in (14, 28):
                    tiles.append(FakeTile(x=x, y=y, tile_type=0, slope=12, corner_north_height=1))
                else:
                    tiles.append(FakeTile(x=x, y=y, tile_type=0, slope=0, corner_north_height=2))
        self.tiles = tiles
        self.tile_count = len(tiles)
        self.entities: list[FakeEntity] = []
        self.entity_count = 0
        self.engines = [
            SimpleNamespace(id=2, vehicle_type=2, cargo_type=0, capacity=100, refit_mask=0),
            SimpleNamespace(id=7, vehicle_type=2, cargo_type=1, capacity=160, refit_mask=0x3E),
        ]
        self.engine_count = len(self.engines)
        self.vehicles: list[FakeVehicle] = []
        self.vehicle_count = 0
        self.vehicle_details: list[FakeVehicle] = []
        self.vehicle_detail_count = 0
        self.vehicle_orders: list[FakeOrder] = []
        self.vehicle_order_count = 0
        self.vehicle_orders_truncated = 0

        self.refit_options_vehicle_id = 0xFFFFFFFF
        self.refit_options = [
            SimpleNamespace(cargo_type=0, subtype=0, capacity=40),
            SimpleNamespace(cargo_type=1, subtype=0, capacity=160),
            SimpleNamespace(cargo_type=2, subtype=0, capacity=80),
        ]
        self.refit_option_count = len(self.refit_options)

        self.finance_years = [SimpleNamespace(category_amounts=[0] * 13)]
        self.finance_year_count = 1
        self.air_income = 25
        self.ship_income = 30

        self.requests_seen: list[int] = []
        self.active_vehicle_id: int | None = None
        self.visits_by_vehicle: dict[int, int] = {}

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
        if kind == sa.REQ_REGION_SNAPSHOT:
            self.status = sa.STATUS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_INCREASE_LOAN:
            self.company_loan += 10_000
            self.company_money += 10_000
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (sa.REQ_BUILD_AIRPORT, sa.REQ_BUILD_DOCK):
            new_id = 80 + len(self.entities)
            self.entities.append(
                FakeEntity(id=new_id, tile_x=int(self.request_x), tile_y=int(self.request_y))
            )
            self.entity_count = len(self.entities)
            for t in self.tiles:
                if t.x == int(self.request_x) and t.y == int(self.request_y):
                    t.entity_id = new_id
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_LIST_ENTITIES:
            self.status = sa.STATUS_ENTITY_DIRECTORY_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_BUILD_SHIP_DEPOT:
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_BUY_AIRCRAFT:
            vid = 300 + len(self.vehicles)
            self.vehicles.append(FakeVehicle(id=vid, vehicle_type=3, cargo_type=0))
            self.vehicle_count = len(self.vehicles)
            self.vehicle_details = self.vehicles
            self.vehicle_detail_count = len(self.vehicles)
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_BUY_SHIP:
            vid = 400 + len(self.vehicles)
            cargo = 0 if int(self.request_argument) == 2 else 1
            self.vehicles.append(FakeVehicle(id=vid, vehicle_type=2, cargo_type=cargo))
            self.vehicle_count = len(self.vehicles)
            self.vehicle_details = self.vehicles
            self.vehicle_detail_count = len(self.vehicles)
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_LIST_REFIT_OPTIONS:
            self.refit_options_vehicle_id = int(self.request_x)
            self.status = sa.STATUS_REFIT_OPTIONS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_REFIT_VEHICLE:
            vid = int(self.request_x)
            cargo = int(self.request_y)
            for v in self.vehicles:
                if v.id == vid:
                    v.cargo_type = cargo
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_INSERT_STATION_ORDER:
            self.vehicle_orders.append(
                FakeOrder(int(self.request_x), int(self.request_argument), int(self.request_y))
            )
            self.vehicle_order_count = len(self.vehicle_orders)
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_START_STOP_VEHICLE:
            vid = int(self.request_x)
            if self.active_vehicle_id == vid:
                self.active_vehicle_id = None
            else:
                self.active_vehicle_id = vid
                self.visits_by_vehicle[vid] = 0
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_FLEET_SNAPSHOT:
            if self.active_vehicle_id is not None:
                vid = self.active_vehicle_id
                v = next(x for x in self.vehicles if x.id == vid)
                orders = [o for o in self.vehicle_orders if o.vehicle_id == vid]
                visit_idx = self.visits_by_vehicle.get(vid, 0)
                if orders:
                    idx = visit_idx % len(orders)
                    v.order_destination = 65535
                    v.current_order_index = idx
                    v.current_order_type = 3
                    self.visits_by_vehicle[vid] = visit_idx + 1
                    if visit_idx + 1 == 2:
                        if v.vehicle_type == 3:
                            self.finance_years[0].category_amounts[sa.EXPENSE_AIRCRAFT_REVENUE] -= self.air_income
                        else:
                            self.finance_years[0].category_amounts[sa.EXPENSE_SHIP_REVENUE] -= self.ship_income
            self.status = sa.STATUS_FLEET_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_QUICK_SAVE:
            if self.save_path is not None:
                self.save_path.parent.mkdir(parents=True, exist_ok=True)
                self.save_path.write_bytes(b"private fixture")
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == sa.REQ_QUICK_LOAD:
            self.map_generation += 1
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (sa.REQ_FAST_FORWARD, sa.REQ_CONFIRMED_QUIT):
            self.status = sa.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        else:
            self.status = 2
            self.command_result = 0
            self.command_error = 0xFFFFFFFB
        self.response_sequence = seq


class FakeKernel32:
    def __init__(
        self,
        *,
        server_mutex_exists: bool = False,
        mapping_exists_initially: bool = False,
        request_mutex_exists: bool = False,
        wait_result: int = sa.WAIT_OBJECT_0,
    ):
        self.server_mutex_exists = server_mutex_exists
        self.mapping_exists = mapping_exists_initially
        self.request_mutex_exists = request_mutex_exists
        self.wait_result = wait_result
        self.last_error = 0
        self.closed_handles: list[int] = []
        self.unmapped_views: list[int] = []
        self.released_mutexes: list[int] = []
        self._next_handle = 100
        self.names: list[str] = []

    def get_last_error(self) -> int:
        return self.last_error

    def set_last_error(self, value: int) -> None:
        self.last_error = value

    def CreateMutexW(self, _sa, _initial_owner, name: str) -> int:
        self.names.append(name)
        self._next_handle += 1
        if name.startswith(sa.SERVER_MUTEX_NAME + ".Test.") and self.server_mutex_exists:
            self.last_error = sa.ERROR_ALREADY_EXISTS
        else:
            self.last_error = 0
        return self._next_handle

    def OpenMutexW(self, _access: int, _inherit: bool, name: str) -> int:
        self.names.append(name)
        if name.startswith(sa.REQUEST_MUTEX_NAME + ".Test.") and self.request_mutex_exists:
            self._next_handle += 1
            return self._next_handle
        self.last_error = sa.ERROR_FILE_NOT_FOUND
        return 0

    def OpenFileMappingW(self, _access: int, _inherit: bool, name: str) -> int:
        self.names.append(name)
        if self.mapping_exists:
            self._next_handle += 1
            return self._next_handle
        self.last_error = sa.ERROR_FILE_NOT_FOUND
        return 0

    def MapViewOfFile(self, _mapping, _access, _hi, _lo, _size) -> int:
        return 999

    def UnmapViewOfFile(self, view: int) -> int:
        self.unmapped_views.append(view)
        return 1

    def WaitForSingleObject(self, _mutex: int, _ms: int) -> int:
        return self.wait_result

    def ReleaseMutex(self, mutex: int) -> int:
        self.released_mutexes.append(mutex)
        return 1

    def CloseHandle(self, handle: int) -> int:
        self.closed_handles.append(handle)
        return 1


class ShipAirLoopSafetyTests(unittest.TestCase):
    def test_no_assert_statements_in_harness(self) -> None:
        source = HARNESS_PATH.read_text(encoding="utf-8")
        tree = ast.parse(source, filename=str(HARNESS_PATH))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [], f"Harness must not contain assert statements: {asserts}")

    def test_import_has_no_sys_path_or_smoke_side_effects(self) -> None:
        before_path = list(sys.path)
        had_smoke = "ttd3d_bridge_smoke" in sys.modules
        _load_harness()
        self.assertEqual(sys.path, before_path)
        if not had_smoke:
            self.assertNotIn("ttd3d_bridge_smoke", sys.modules)

    def test_fixed_executable_and_private_ipc_probe(self) -> None:
        self.assertEqual(
            sa.validate_executable_path(r"d:\projects\ttd3d\dist\Windows\OpenTTD\openttd.exe", require_exists=False),
            sa.FIXED_OPENTTD_EXE,
        )
        with self.assertRaises(sa.ShipAirLoopSafetyError):
            sa.validate_executable_path(r"C:\wrong\openttd.exe", require_exists=False)
        mapping, request, server = sa.private_names("c" * 32)
        k = FakeKernel32(mapping_exists_initially=True)
        with self.assertRaises(sa.ShipAirLoopSafetyError):
            sa.probe_no_existing_bridge(
                k,
                get_last_error=k.get_last_error,
                set_last_error=k.set_last_error,
                mapping_name=mapping,
                request_mutex_name=request,
                server_mutex_name=server,
            )

    def test_full_offline_mock_ship_and_air_happy_path(self) -> None:
        kernel = FakeKernel32()
        proc = FakeProc(pid=4242, exit_code=0)
        state_holder: dict[str, FakeSharedState] = {}
        logs: list[str] = []

        def fake_popen(cmd, **kwargs):
            cfg_path = pathlib.Path(cmd[cmd.index("-c") + 1])
            self.assertEqual(cfg_path.name, "ttd3d-" + "c" * 32 + ".cfg")
            self.assertEqual(kwargs["env"]["TTD3D_BRIDGE_INSTANCE"], "c" * 32)
            kernel.mapping_exists = True
            kernel.request_mutex_exists = True
            state_holder["state"] = FakeSharedState(
                save_path=cfg_path.parent / "save" / "ttd3d_quick.sav"
            )
            return proc

        rc = sa.run_live_ship_air_loop(
            sa.FIXED_OPENTTD_EXE,
            require_exe_exists=False,
            kernel32=kernel,
            get_last_error=kernel.get_last_error,
            set_last_error=kernel.set_last_error,
            popen_factory=fake_popen,
            view_to_state=lambda _v: state_holder["state"],
            token_factory=lambda: "c" * 32,
            sleep=lambda _s: None,
            log=logs.append,
        )
        self.assertEqual(rc, 0)
        self.assertTrue(all(n.endswith(".Test." + "c" * 32) for n in kernel.names))
        self.assertTrue(any("Aircraft" in line and "+25" in line for line in logs))
        self.assertTrue(any("Ship" in line and "+30" in line for line in logs))

    def test_zero_ship_revenue_fails_explicitly(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            save = pathlib.Path(td) / "save" / "ttd3d_quick.sav"
            state = FakeSharedState(save_path=save)
            state.ship_income = 0
            client = sa.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1)
            ticks = iter(range(30))
            with self.assertRaisesRegex(sa.BridgeResponseError, "Ship: no native revenue"):
                sa.execute_ship_air_loop(
                    client,
                    private_save=save,
                    service_timeout_s=5,
                    clock=lambda: next(ticks),
                    sleep=lambda _: None,
                    log=lambda _: None,
                )

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, sys
if __debug__:
    raise SystemExit("Expected -O")
spec = importlib.util.spec_from_file_location("sa_opt", {str(HARNESS_PATH)!r})
mod = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = mod
spec.loader.exec_module(mod)
try:
    mod.validate_executable_path(r"C:\\wrong\\openttd.exe", require_exists=False)
except mod.ShipAirLoopSafetyError:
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


if __name__ == "__main__":
    unittest.main()
