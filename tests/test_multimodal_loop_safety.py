#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_multimodal_transport_loop.py.

Never launches OpenTTD, never touches dist/, never opens real Win32 shared memory.
"""

from __future__ import annotations

import ast
from dataclasses import dataclass, field
import importlib.util
import pathlib
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest import mock

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS_PATH = REPO_ROOT / "tools" / "test_multimodal_transport_loop.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_multimodal_loop_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 bridge and path semantics")

ml = _load_harness()


@dataclass
class FakeTile:
    x: int
    y: int
    tile_type: int = 0
    slope: int = 0
    corner_north_height: int = 2
    road_bits: int = 0


@dataclass
class FakeEntity:
    id: int
    tile_x: int
    tile_y: int
    kind: int = 1
    cargo_acceptance_mask: int = 1


@dataclass
class FakeOrder:
    vehicle_id: int
    order_index: int
    destination: int
    order_type: int = 1


@dataclass
class FakeVehicle:
    id: int
    engine_id: int = 0
    owner: int = 0
    cargo_type: int = 0
    cargo_capacity: int = 31
    vehicle_type: int = 1
    x: int = 0
    y: int = 0
    current_order_type: int = 0


class FakeProc:
    def __init__(self, pid: int = 4242, exit_code: int = 0, wait_timeout: bool = False):
        self.pid = pid
        self.exit_code = exit_code
        self.wait_timeout = wait_timeout
        self.returncode: int | None = None
        self.terminated = False
        self.killed = False

    def poll(self) -> int | None:
        return self.returncode

    def wait(self, timeout: float | None = None) -> int:
        if self.wait_timeout:
            raise subprocess.TimeoutExpired(cmd="fake-openttd", timeout=timeout or 0)
        if self.returncode is None:
            self.returncode = self.exit_code
        return self.returncode

    def terminate(self) -> None:
        self.terminated = True
        if self.returncode is None:
            self.returncode = -15

    def kill(self) -> None:
        self.killed = True
        self.returncode = -9


class FakeSharedState:
    def __init__(self, *, save_path: pathlib.Path | None = None, on_request=None):
        self._on_request = on_request
        self._request_sequence = 0
        self.magic = ml.EXPECTED_MAGIC
        self.version = ml.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1
        self.save_path = save_path

        self.response_sequence = 0
        self.status = ml.STATUS_READY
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
        self.local_company = 0

        self.tiles: list[FakeTile] = [
            FakeTile(x=x, y=y) for y in range(105, 111) for x in range(90, 105)
        ]
        self.tile_count = len(self.tiles)
        self.entities: list[FakeEntity] = []
        self.entity_count = 0
        self.road_types = [
            SimpleNamespace(type=0, flags=0x03),  # ROADTYPE_ROAD
            SimpleNamespace(type=1, flags=0x07),  # ROADTYPE_TRAM (available + tram)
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

        self.refit_options_vehicle_id = 0xFFFFFFFF
        self.refit_options = [
            SimpleNamespace(cargo_type=0, subtype=0, capacity=31),
            SimpleNamespace(cargo_type=2, subtype=0, capacity=20),
        ]
        self.refit_option_count = len(self.refit_options)

        self.finance_years = [SimpleNamespace(category_amounts=[0] * 13)]
        self.finance_year_count = 1
        self.bus_income = 12
        self.tram_income = 18

        self.saved_road_bits: dict[tuple[int, int], int] = {}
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

    def _tile_at(self, x: int, y: int) -> FakeTile | None:
        for t in self.tiles:
            if t.x == x and t.y == y:
                return t
        return None

    def _default_handle(self, seq: int) -> None:
        kind = int(self.request_kind)
        if kind == ml.REQ_REGION_SNAPSHOT:
            self.status = ml.STATUS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_INCREASE_LOAN:
            self.company_loan += 10_000
            self.company_money += 10_000
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_BUILD_SINGLE_ROAD:
            for tx in range(int(self.request_x), int(self.request_width) + 1):
                tile = self._tile_at(tx, int(self.request_y))
                if tile is not None:
                    tile.road_bits = 5
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_REMOVE_SINGLE_ROAD:
            tile = self._tile_at(int(self.request_x), int(self.request_y))
            if tile is not None:
                tile.road_bits = 0
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_BUILD_ROAD_DEPOT:
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_BUILD_ROAD_STOP:
            self.entities.append(
                FakeEntity(id=50 + len(self.entities), tile_x=int(self.request_x), tile_y=int(self.request_y))
            )
            self.entity_count = len(self.entities)
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_LIST_ENTITIES:
            self.status = ml.STATUS_ENTITY_DIRECTORY_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_BUY_ROAD_VEHICLE:
            eng_id = int(self.request_argument)
            cap = 31 if eng_id == 0 else 40
            vid = 200 + len(self.vehicles)
            self.vehicles.append(FakeVehicle(id=vid, engine_id=eng_id, cargo_capacity=cap))
            self.vehicle_count = len(self.vehicles)
            self.vehicle_details = self.vehicles
            self.vehicle_detail_count = len(self.vehicles)
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_LIST_REFIT_OPTIONS:
            self.refit_options_vehicle_id = int(self.request_x)
            self.status = ml.STATUS_REFIT_OPTIONS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_REFIT_VEHICLE:
            vid = int(self.request_x)
            cargo = int(self.request_y)
            for v in self.vehicles:
                if v.id == vid:
                    v.cargo_type = cargo
                    v.cargo_capacity = 31 if cargo == 0 else 20
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_INSERT_STATION_ORDER:
            self.vehicle_orders.append(
                FakeOrder(int(self.request_x), int(self.request_argument), int(self.request_y))
            )
            self.vehicle_order_count = len(self.vehicle_orders)
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_START_STOP_VEHICLE:
            vid = int(self.request_x)
            if self.active_vehicle_id == vid:
                self.active_vehicle_id = None
            else:
                self.active_vehicle_id = vid
                self.visits_by_vehicle[vid] = 0
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_FLEET_SNAPSHOT:
            if self.active_vehicle_id is not None:
                vid = self.active_vehicle_id
                v = next(x for x in self.vehicles if x.id == vid)
                orders = [o for o in self.vehicle_orders if o.vehicle_id == vid]
                visit_idx = self.visits_by_vehicle.get(vid, 0)
                if orders:
                    dest_id = orders[visit_idx % len(orders)].destination
                    ent = next(e for e in self.entities if e.id == dest_id)
                    v.x = ent.tile_x * 16
                    v.y = ent.tile_y * 16
                    v.current_order_type = 3
                    self.visits_by_vehicle[vid] = visit_idx + 1
                    if visit_idx + 1 == 2:
                        income = self.bus_income if v.engine_id == 0 else self.tram_income
                        self.finance_years[0].category_amounts[ml.EXPENSE_ROAD_REVENUE] -= income
            self.status = ml.STATUS_FLEET_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_QUICK_SAVE:
            if self.save_path is not None:
                self.save_path.parent.mkdir(parents=True, exist_ok=True)
                self.save_path.write_bytes(b"private fixture")
            self.saved_road_bits = {(t.x, t.y): t.road_bits for t in self.tiles}
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ml.REQ_QUICK_LOAD:
            for t in self.tiles:
                t.road_bits = self.saved_road_bits.get((t.x, t.y), 0)
            self.map_generation += 1
            self.status = ml.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (ml.REQ_FAST_FORWARD, ml.REQ_CONFIRMED_QUIT):
            self.status = ml.STATUS_COMMAND_COMPLETE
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
        wait_result: int = ml.WAIT_OBJECT_0,
    ):
        self.server_mutex_exists = server_mutex_exists
        self.mapping_exists = mapping_exists_initially
        self.request_mutex_exists = request_mutex_exists
        self.wait_result = wait_result
        self.last_error = 0
        self.closed_handles: list[int] = []
        self.unmapped_views: list[int] = []
        self.released_mutexes: list[int] = []
        self.open_mapping_accesses: list[int] = []
        self._next_handle = 100
        self.names: list[str] = []

    def get_last_error(self) -> int:
        return self.last_error

    def set_last_error(self, value: int) -> None:
        self.last_error = value

    def CreateMutexW(self, _sa, _initial_owner, name: str) -> int:
        self.names.append(name)
        self._next_handle += 1
        if name.startswith(ml.SERVER_MUTEX_NAME + ".Test.") and self.server_mutex_exists:
            self.last_error = ml.ERROR_ALREADY_EXISTS
        else:
            self.last_error = 0
        return self._next_handle

    def OpenMutexW(self, _access: int, _inherit: bool, name: str) -> int:
        self.names.append(name)
        if name.startswith(ml.REQUEST_MUTEX_NAME + ".Test.") and self.request_mutex_exists:
            self._next_handle += 1
            return self._next_handle
        self.last_error = ml.ERROR_FILE_NOT_FOUND
        return 0

    def OpenFileMappingW(self, access: int, _inherit: bool, name: str) -> int:
        self.names.append(name)
        self.open_mapping_accesses.append(access)
        if self.mapping_exists:
            self._next_handle += 1
            return self._next_handle
        self.last_error = ml.ERROR_FILE_NOT_FOUND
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


class MultimodalLoopSafetyTests(unittest.TestCase):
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

    def test_fixed_executable_path_and_token_validation(self) -> None:
        accepted = ml.validate_executable_path(
            r"d:\projects\ttd3d\dist\Windows\OpenTTD\openttd.exe", require_exists=False
        )
        self.assertEqual(accepted, ml.FIXED_OPENTTD_EXE)
        for bad in ("", "openttd.exe", r"C:\OpenTTD\openttd.exe", r"D:\Projects\ttd3d\build\openttd.exe"):
            with self.assertRaises(ml.MultimodalLoopSafetyError):
                ml.validate_executable_path(bad, require_exists=False)
        for tok in ("", "a" * 31, "A" * 32, "z" * 32):
            with self.assertRaises(ml.MultimodalLoopSafetyError):
                ml.private_names(tok)

    def test_probe_refuses_existing_bridge_objects(self) -> None:
        mapping, request, server = ml.private_names("b" * 32)
        names = dict(mapping_name=mapping, request_mutex_name=request, server_mutex_name=server)
        for kwargs in (
            dict(server_mutex_exists=True),
            dict(mapping_exists_initially=True),
            dict(request_mutex_exists=True),
        ):
            k = FakeKernel32(**kwargs)
            with self.assertRaises(ml.MultimodalLoopSafetyError):
                ml.probe_no_existing_bridge(
                    k, get_last_error=k.get_last_error, set_last_error=k.set_last_error, **names
                )

    def test_full_offline_mock_road_and_tram_happy_path(self) -> None:
        kernel = FakeKernel32()
        proc = FakeProc(pid=4242, exit_code=0)
        state_holder: dict[str, FakeSharedState] = {}
        logs: list[str] = []
        captured_cfg: dict[str, str] = {}

        def fake_popen(cmd, **kwargs):
            cfg_path = pathlib.Path(cmd[cmd.index("-c") + 1])
            captured_cfg["text"] = cfg_path.read_text(encoding="utf-8")
            self.assertEqual(cfg_path.name, "ttd3d-" + "b" * 32 + ".cfg")
            self.assertEqual(kwargs["env"]["TTD3D_BRIDGE_INSTANCE"], "b" * 32)
            kernel.mapping_exists = True
            kernel.request_mutex_exists = True
            state_holder["state"] = FakeSharedState(
                save_path=cfg_path.parent / "save" / "ttd3d_quick.sav"
            )
            return proc

        rc = ml.run_live_multimodal_loop(
            ml.FIXED_OPENTTD_EXE,
            require_exe_exists=False,
            kernel32=kernel,
            get_last_error=kernel.get_last_error,
            set_last_error=kernel.set_last_error,
            popen_factory=fake_popen,
            view_to_state=lambda _v: state_holder["state"],
            token_factory=lambda: "b" * 32,
            sleep=lambda _s: None,
            log=logs.append,
        )
        self.assertEqual(rc, 0)
        self.assertTrue(all(n.endswith(".Test." + "b" * 32) for n in kernel.names))
        self.assertIn("autosave = off", captured_cfg["text"])
        self.assertIn("ttd3d_multimodal_fixture.grf", captured_cfg["text"])
        self.assertIn(ml.REQ_CONFIRMED_QUIT, state_holder["state"].requests_seen)
        self.assertTrue(any("RoadBus" in line and "RoadVehRevenue +12" in line for line in logs))
        self.assertTrue(any("Tram" in line and "RoadVehRevenue +18" in line for line in logs))

    def test_tram_zero_revenue_fails_explicitly(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            save = pathlib.Path(td) / "save" / "ttd3d_quick.sav"
            state = FakeSharedState(save_path=save)
            state.tram_income = 0
            client = ml.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1)
            ticks = iter(range(30))
            with self.assertRaisesRegex(ml.BridgeResponseError, "Tram: no native road revenue"):
                ml.execute_multimodal_loop(
                    client,
                    private_save=save,
                    service_timeout_s=5,
                    clock=lambda: next(ticks),
                    sleep=lambda _: None,
                    log=lambda _: None,
                )

    def test_refit_noop_fails_explicitly(self) -> None:
        def noop_refit(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == ml.REQ_REFIT_VEHICLE:
                st.status = ml.STATUS_COMMAND_COMPLETE
                st.command_result = 1
                st.response_sequence = seq
                return True
            return False

        state = FakeSharedState(on_request=noop_refit)
        client = ml.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaisesRegex(ml.BridgeResponseError, "did not take effect"):
            ml.execute_multimodal_loop(
                client, private_save=pathlib.Path("unused"), sleep=lambda _s: None, log=lambda _m: None
            )

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, sys
if __debug__:
    raise SystemExit("Expected -O")
spec = importlib.util.spec_from_file_location("ml_opt", {str(HARNESS_PATH)!r})
mod = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = mod
spec.loader.exec_module(mod)
try:
    mod.validate_executable_path(r"C:\\wrong\\openttd.exe", require_exists=False)
except mod.MultimodalLoopSafetyError:
    pass
else:
    raise SystemExit("exe check skipped under -O")
try:
    mod.private_names("bad")
except mod.MultimodalLoopSafetyError:
    pass
else:
    raise SystemExit("token check skipped under -O")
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
