#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_playable_rail_loop.py.

Never launches OpenTTD, never touches dist/, never opens real Win32 shared memory.
"""

from __future__ import annotations

import ast
from dataclasses import dataclass, field
import importlib.util
import io
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest import mock

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS_PATH = REPO_ROOT / "tools" / "test_playable_rail_loop.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_playable_rail_loop_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 bridge and path semantics")

rl = _load_harness()

@dataclass
class FakeTile:
    x: int
    y: int
    tile_type: int = 0
    slope: int = 0
    corner_north_height: int = 2
    rail_track_bits: int = 0
    entity_id: int = 0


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
    role_flags: int = 0
    owner: int = 0
    cargo_type: int = 0
    cargo_capacity: int = 40
    consist_head_id: int = 0
    vehicle_type: int = 0
    x: int = 0
    y: int = 0
    current_order_type: int = 0
    cargo_capacity_by_type: list[int] = field(default_factory=lambda: [40] + [0] * 63)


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
    """In-memory mock of SharedState that responds deterministically to request_sequence writes."""

    def __init__(
        self,
        *,
        save_path: pathlib.Path | None = None,
        on_request=None,
    ):
        self._on_request = on_request
        self._request_sequence = 0
        self.magic = rl.EXPECTED_MAGIC
        self.version = rl.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1
        self.save_path = save_path

        self.response_sequence = 0
        self.status = rl.STATUS_READY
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

        self.tiles: list[FakeTile] = [
            FakeTile(x=x, y=y) for y in range(105, 110) for x in range(90, 105)
        ]
        self.tile_count = len(self.tiles)
        self.entities: list[FakeEntity] = []
        self.entity_count = 0
        self.vehicle_orders: list[FakeOrder] = []
        self.vehicle_order_count = 0
        self.vehicle_orders_truncated = 0
        self.vehicles: list[FakeVehicle] = []
        self.vehicle_details: list[FakeVehicle] = []
        self.vehicle_detail_count = 0
        self.local_company = 0
        self.engines = [SimpleNamespace(id=27, vehicle_type=0, flags=1, cargo_type=0, capacity=40)]
        self.engine_count = 1
        self.refit_options_vehicle_id = 0xFFFFFFFF
        self.refit_options = [
            SimpleNamespace(cargo_type=0, subtype=0, capacity=40),
            SimpleNamespace(cargo_type=2, subtype=0, capacity=30),
        ]
        self.refit_option_count = 2
        self.finance_years = [SimpleNamespace(category_amounts=[0] * 13)]
        self.finance_year_count = 1
        self.ticket_income = 5
        self.vehicle_count = 0

        self.saved_tiles_rail: dict[tuple[int, int], int] = {}
        self.saved_tiles_entity: dict[tuple[int, int], int] = {}
        self.requests_seen: list[int] = []

    @property
    def request_sequence(self) -> int:
        return self._request_sequence

    @request_sequence.setter
    def request_sequence(self, value: int) -> None:
        self._request_sequence = value
        self.requests_seen.append(int(self.request_kind))
        if self._on_request is not None:
            handled = self._on_request(self, value)
            if handled:
                return
        self._default_handle(value)

    def _tile_at(self, x: int, y: int) -> FakeTile | None:
        for t in self.tiles:
            if t.x == x and t.y == y:
                return t
        return None

    def _default_handle(self, seq: int) -> None:
        kind = int(self.request_kind)
        if kind == rl.REQ_REGION_SNAPSHOT:
            self.status = rl.STATUS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_INCREASE_LOAN:
            self.company_loan += 10_000
            self.company_money += 10_000
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_BUILD_RAIL_LINE:
            for tx in range(int(self.request_x), int(self.request_width) + 1):
                tile = self._tile_at(tx, int(self.request_y))
                if tile is not None:
                    tile.rail_track_bits = 1
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (rl.REQ_BUILD_RAIL_DEPOT, rl.REQ_BUILD_SIGNAL):
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_BUILD_RAIL_STATION:
            if int(self.request_station_id) != 0xFFFFFFFF:
                joined_id = int(self.request_station_id)
                for tx in range(int(self.request_x), int(self.request_width) + 1):
                    tile = self._tile_at(tx, int(self.request_y))
                    if tile is not None:
                        tile.entity_id = joined_id
            else:
                new_id = 77 + len(self.entities)
                self.entities.append(FakeEntity(id=new_id, tile_x=int(self.request_x), tile_y=int(self.request_y)))
                self.entity_count = len(self.entities)
                for tx in range(int(self.request_x), int(self.request_width) + 1):
                    tile = self._tile_at(tx, int(self.request_y))
                    if tile is not None:
                        tile.entity_id = new_id
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_QUERY_RAIL_STATION_JOIN_CANDIDATES:
            self.status = rl.STATUS_RAIL_STATION_JOIN_CANDIDATES_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_LIST_REFIT_OPTIONS:
            self.refit_options_vehicle_id = int(self.request_x)
            self.status = rl.STATUS_REFIT_OPTIONS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_REFIT_VEHICLE:
            target_cargo = int(self.request_y)
            if len(self.vehicles) >= 2:
                self.vehicles[1].cargo_type = target_cargo
                self.vehicles[0].cargo_capacity_by_type = [0] * 64
                self.vehicles[0].cargo_capacity_by_type[target_cargo] = 40 if target_cargo == 0 else 30
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_LIST_ENTITIES:
            self.status = rl.STATUS_ENTITY_DIRECTORY_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_BUILD_SINGLE_RAIL:
            # Expected rejection on station tile
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 0
            self.command_error = 500
        elif kind == rl.REQ_BUY_TRAIN:
            self.vehicles.append(FakeVehicle(id=102, role_flags=8) if self.request_argument == 27 else FakeVehicle(id=101))
            self.vehicle_count = len(self.vehicles)
            self.vehicle_details = self.vehicles
            self.vehicle_detail_count = len(self.vehicles)
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == 33:
            self.vehicles[1].consist_head_id = self.request_y
            self.vehicles[0].cargo_capacity_by_type = [0] * 64
            self.vehicles[0].cargo_capacity_by_type[0] = self.vehicles[1].cargo_capacity
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
        elif kind == rl.REQ_FLEET_SNAPSHOT:
            if rl.REQ_START_STOP_VEHICLE in self.requests_seen:
                platform = self.entities[self.visits % 2]
                self.vehicles[0].x = 16 * platform.tile_x
                self.vehicles[0].y = 16 * platform.tile_y
                self.vehicles[0].current_order_type = 3
                self.vehicle_details = self.vehicles
                self.vehicle_detail_count = len(self.vehicles)
                self.visits += 1
                if self.visits == 2:
                    self.finance_years[0].category_amounts[7] = -self.ticket_income
            self.status = rl.STATUS_FLEET_READY
            self.command_result = 1
            self.command_error = 0
        elif kind in (rl.REQ_INSERT_STATION_ORDER, rl.REQ_START_STOP_VEHICLE, rl.REQ_FAST_FORWARD):
            if kind == rl.REQ_START_STOP_VEHICLE:
                self.visits = 0
            if kind == rl.REQ_INSERT_STATION_ORDER:
                self.vehicle_orders.append(FakeOrder(self.request_x, self.request_argument, self.request_y))
                self.vehicle_order_count = len(self.vehicle_orders)
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_QUICK_SAVE:
            if self.save_path is not None:
                self.save_path.parent.mkdir(parents=True, exist_ok=True)
                self.save_path.write_bytes(b"private fixture")
            self.saved_tiles_rail = {(t.x, t.y): t.rail_track_bits for t in self.tiles}
            self.saved_tiles_entity = {(t.x, t.y): t.entity_id for t in self.tiles}
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_REMOVE_SINGLE_RAIL:
            tile = self._tile_at(int(self.request_x), int(self.request_y))
            if tile is not None:
                tile.rail_track_bits = 0
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_QUICK_LOAD:
            for t in self.tiles:
                t.rail_track_bits = self.saved_tiles_rail.get((t.x, t.y), 0)
                t.entity_id = self.saved_tiles_entity.get((t.x, t.y), 0)
            self.map_generation += 1
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_CONFIRMED_QUIT:
            self.status = rl.STATUS_COMMAND_COMPLETE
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
        wait_result: int = rl.WAIT_OBJECT_0,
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
        if name.startswith(rl.SERVER_MUTEX_NAME + ".Test.") and self.server_mutex_exists:
            self.last_error = rl.ERROR_ALREADY_EXISTS
        else:
            self.last_error = 0
        return self._next_handle

    def OpenMutexW(self, _access: int, _inherit: bool, name: str) -> int:
        self.names.append(name)
        if name.startswith(rl.REQUEST_MUTEX_NAME + ".Test.") and self.request_mutex_exists:
            self._next_handle += 1
            return self._next_handle
        self.last_error = rl.ERROR_FILE_NOT_FOUND
        return 0

    def OpenFileMappingW(self, access: int, _inherit: bool, _name: str) -> int:
        self.names.append(_name)
        self.open_mapping_accesses.append(access)
        if self.mapping_exists:
            self._next_handle += 1
            return self._next_handle
        self.last_error = rl.ERROR_FILE_NOT_FOUND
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


class RailLoopSafetyTests(unittest.TestCase):
    def test_no_assert_statements_in_harness(self) -> None:
        source = HARNESS_PATH.read_text(encoding="utf-8")
        tree = ast.parse(source, filename=str(HARNESS_PATH))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [], f"Harness must not contain assert statements (lines: {asserts})")

    def test_import_has_no_sys_path_or_smoke_side_effects(self) -> None:
        before_path = list(sys.path)
        had_smoke = "ttd3d_bridge_smoke" in sys.modules
        _load_harness()
        self.assertEqual(sys.path, before_path)
        if not had_smoke:
            self.assertNotIn("ttd3d_bridge_smoke", sys.modules)

    def test_fixed_executable_path_enforced(self) -> None:
        # Exact fixed path accepted (case-insensitive on Windows) without touching dist
        accepted = rl.validate_executable_path(
            r"d:\projects\ttd3d\dist\Windows\OpenTTD\openttd.exe",
            require_exists=False,
        )
        self.assertEqual(accepted, rl.FIXED_OPENTTD_EXE)

        # Reject non-canonical, relative, empty, and traversal paths
        bad_paths = [
            "",
            "   ",
            "openttd.exe",
            r"dist\Windows\OpenTTD\openttd.exe",
            r"C:\OpenTTD\openttd.exe",
            r"D:\Projects\ttd3d\build\openttd.exe",
            r"D:\Projects\ttd3d\dist\Windows\OpenTTD\other.exe",
        ]
        for bad in bad_paths:
            with self.subTest(bad=bad):
                with self.assertRaises(rl.RailLoopSafetyError):
                    rl.validate_executable_path(bad, require_exists=False)

    def test_symlink_executable_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = pathlib.Path(td)
            real_exe = root / "real_openttd.exe"
            real_exe.write_bytes(b"fake")
            fake_expected = root / "openttd.exe"
            with mock.patch.object(pathlib.Path, "is_symlink", return_value=True):
                with self.assertRaises(rl.RailLoopSafetyError):
                    rl.validate_executable_path(
                        fake_expected,
                        expected_exe=fake_expected,
                        require_exists=True,
                    )

    def test_probe_refuses_existing_server_mutex_mapping_or_request_mutex(self) -> None:
        mapping, request, server = rl.private_names("a" * 32)
        names = dict(mapping_name=mapping, request_mutex_name=request, server_mutex_name=server)
        # 1. Existing server mutex
        k1 = FakeKernel32(server_mutex_exists=True)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(k1, get_last_error=k1.get_last_error, set_last_error=k1.set_last_error, **names)
        self.assertEqual(len(k1.closed_handles), 1)

        # 2. Existing mapping (must be probed read-only)
        k2 = FakeKernel32(mapping_exists_initially=True)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(k2, get_last_error=k2.get_last_error, set_last_error=k2.set_last_error, **names)
        self.assertEqual(k2.open_mapping_accesses, [rl.FILE_MAP_READ])
        self.assertEqual(len(k2.closed_handles), 2)

        # 3. Existing request mutex
        k3 = FakeKernel32(request_mutex_exists=True)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(k3, get_last_error=k3.get_last_error, set_last_error=k3.set_last_error, **names)
        self.assertEqual(len(k3.closed_handles), 2)

        # 4. Clean system passes
        k4 = FakeKernel32()
        rl.probe_no_existing_bridge(k4, get_last_error=k4.get_last_error, set_last_error=k4.set_last_error, **names)
        self.assertEqual(k4.open_mapping_accesses, [rl.FILE_MAP_READ])
        self.assertEqual(len(k4.closed_handles), 1)

    def test_token_validation(self) -> None:
        for token in ("", "a" * 31, "A" * 32, "g" * 32, "a" * 33):
            with self.assertRaises(rl.RailLoopSafetyError):
                rl.private_names(token)
        self.assertEqual(rl.private_names("a" * 32), tuple(n + ".Test." + "a" * 32 for n in (rl.MAPPING_NAME, rl.REQUEST_MUTEX_NAME, rl.SERVER_MUTEX_NAME)))

    def test_full_offline_mock_rail_loop_happy_path(self) -> None:
        kernel = FakeKernel32()
        proc = FakeProc(pid=4242, exit_code=0)
        state_holder: dict[str, FakeSharedState] = {}
        logs: list[str] = []
        captured_cfg: dict[str, str] = {}

        def fake_popen(cmd, **kwargs):
            cfg_path = pathlib.Path(cmd[cmd.index("-c") + 1])
            captured_cfg["text"] = cfg_path.read_text(encoding="utf-8")
            self.assertTrue(cfg_path.is_absolute())
            self.assertEqual(cfg_path.name, "ttd3d-" + "a" * 32 + ".cfg")
            self.assertEqual(kwargs["env"]["TTD3D_BRIDGE_INSTANCE"], "a" * 32)
            kernel.mapping_exists = True
            kernel.request_mutex_exists = True
            state_holder["state"] = FakeSharedState(save_path=cfg_path.parent / "save" / "ttd3d_quick.sav")
            return proc

        rc = rl.run_live_rail_loop(
            rl.FIXED_OPENTTD_EXE,
            require_exe_exists=False,
            kernel32=kernel,
            get_last_error=kernel.get_last_error,
            set_last_error=kernel.set_last_error,
            popen_factory=fake_popen,
            view_to_state=lambda _v: state_holder["state"],
            token_factory=lambda: "a" * 32,
            sleep=lambda _s: None,
            log=logs.append,
        )
        self.assertEqual(rc, 0)
        self.assertTrue(kernel.names)
        self.assertTrue(all(name.endswith(".Test." + "a" * 32) for name in kernel.names))
        self.assertEqual(proc.returncode, 0)
        self.assertFalse(proc.terminated)
        self.assertIn("autosave = off", captured_cfg["text"])
        self.assertIn("autosave_on_exit = false", captured_cfg["text"])
        self.assertIn(rl.REQ_CONFIRMED_QUIT, state_holder["state"].requests_seen)
        self.assertEqual(len(kernel.unmapped_views), 1)
        self.assertTrue(any("exited cleanly" in line for line in logs))

    def test_response_and_ownership_drift_errors(self) -> None:
        # 1. Abandoned mutex refused and released
        kernel_abandoned = FakeKernel32(wait_result=rl.WAIT_ABANDONED)
        state = FakeSharedState()
        proc = FakeProc()
        client = rl.BridgeClient(state, kernel_abandoned, 55, proc, expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.RailLoopSafetyError):
            client.request(rl.REQ_REGION_SNAPSHOT, expected_status=rl.STATUS_READY)
        self.assertEqual(kernel_abandoned.released_mutexes, [55])
        self.assertEqual(state.requests_seen, [])

        # 2. Epoch drift before request refuses mutation
        kernel_ok = FakeKernel32()
        state2 = FakeSharedState()
        state2.server_epoch = 2
        client2 = rl.BridgeClient(state2, kernel_ok, 55, proc, expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.ProtocolOwnershipError):
            client2.request(rl.REQ_INCREASE_LOAN, expected_status=rl.STATUS_COMMAND_COMPLETE)
        self.assertEqual(state2.requests_seen, [])

        # 3. Unexpected status rejected
        def bad_status(st: FakeSharedState, seq: int) -> bool:
            st.status = rl.STATUS_READY  # Wrong for CommandComplete
            st.command_result = 1
            st.response_sequence = seq
            return True

        state3 = FakeSharedState(on_request=bad_status)
        client3 = rl.BridgeClient(state3, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.BridgeResponseError):
            client3.command(rl.REQ_INCREASE_LOAN, "IncreaseLoan")

        # 4. Rejected build that drifts cash raises explicit error
        def cash_drift_on_reject(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == rl.REQ_BUILD_SINGLE_RAIL:
                st.company_money -= 500
                st.status = rl.STATUS_COMMAND_COMPLETE
                st.command_result = 0
                st.command_error = 500
                st.response_sequence = seq
                return True
            return False

        state4 = FakeSharedState(on_request=cash_drift_on_reject)
        client4 = rl.BridgeClient(state4, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.BridgeResponseError) as ctx:
            rl.execute_rail_loop(client4, private_save=pathlib.Path("unused"), sleep=lambda _s: None, log=lambda _m: None)
        self.assertIn("drifted cash", str(ctx.exception))

        # 5. QuickLoad failing to restore track bits raises explicit error
        def no_restore(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == rl.REQ_QUICK_LOAD:
                st.map_generation += 1
                st.status = rl.STATUS_COMMAND_COMPLETE
                st.command_result = 1
                st.command_error = 0
                st.response_sequence = seq
                return True
            return False

        temp_save = tempfile.TemporaryDirectory()
        self.addCleanup(temp_save.cleanup)
        state5 = FakeSharedState(on_request=no_restore, save_path=pathlib.Path(temp_save.name) / "save" / "ttd3d_quick.sav")
        client5 = rl.BridgeClient(state5, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.BridgeResponseError) as ctx5:
            rl.execute_rail_loop(client5, private_save=state5.save_path, sleep=lambda _s: None, log=lambda _m: None)
        self.assertIn("did not restore rail_track_bits", str(ctx5.exception))

    def test_platform_visits_without_revenue_fail(self):
        with tempfile.TemporaryDirectory() as td:
            save = pathlib.Path(td) / "save" / "ttd3d_quick.sav"
            state = FakeSharedState(save_path=save)
            state.ticket_income = 0
            client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1)
            ticks = iter(range(12))
            with self.assertRaisesRegex(rl.BridgeResponseError, "No native train revenue"):
                rl.execute_rail_loop(client, private_save=save, service_timeout_s=5,
                                     clock=lambda: next(ticks), sleep=lambda _: None, log=lambda _: None)
            self.assertGreaterEqual(state.visits, 2)
            self.assertEqual(state.request_argument, 0)

    def test_pass_through_does_not_count_as_loading(self) -> None:
        def drive_past(st, seq):
            if st.request_kind != rl.REQ_FLEET_SNAPSHOT or rl.REQ_START_STOP_VEHICLE not in st.requests_seen:
                return False
            train = st.vehicles[0]
            train.x = st.entities[0].tile_x * 16
            train.y = st.entities[0].tile_y * 16
            train.current_order_type = 1  # travelling, not loading
            st.vehicle_details = [train]
            st.vehicle_detail_count = 1
            st.status = rl.STATUS_FLEET_READY
            st.response_sequence = seq
            return True

        with tempfile.TemporaryDirectory() as td:
            save = pathlib.Path(td) / "save" / "ttd3d_quick.sav"
            state = FakeSharedState(on_request=drive_past, save_path=save)
            client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1)
            ticks = iter(range(10))
            with self.assertRaisesRegex(rl.BridgeResponseError, "Expected loading"):
                rl.execute_rail_loop(client, private_save=save, service_timeout_s=3,
                                     clock=lambda: next(ticks), sleep=lambda _: None, log=lambda _: None)
            self.assertEqual(state.requests_seen[-1], rl.REQ_FAST_FORWARD)
            self.assertEqual(state.request_argument, 0)
            self.assertNotIn(rl.REQ_CONFIRMED_QUIT, state.requests_seen)

    def test_exact_station_order_readback(self):
        st = FakeSharedState()
        st.vehicle_orders = [FakeOrder(3, 1, 9), FakeOrder(8, 0, 1), FakeOrder(3, 0, 5)]
        st.vehicle_order_count = 3
        rl.check_station_orders(st, 3, (5, 9))
        for stops in ((9, 5), (5, 5), (5, 6)):
            with self.assertRaises(rl.BridgeResponseError):
                rl.check_station_orders(st, 3, stops)
        st.vehicle_orders_truncated = 1
        with self.assertRaises(rl.BridgeResponseError):
            rl.check_station_orders(st, 3, (5, 9))

    def test_noop_removal_cannot_pass_restoration_check(self):
        def ignore_removal(st, seq):
            if st.request_kind != rl.REQ_REMOVE_SINGLE_RAIL:
                return False
            st.status = rl.STATUS_COMMAND_COMPLETE
            st.command_result = 1
            st.response_sequence = seq
            return True

        with tempfile.TemporaryDirectory() as td:
            save = pathlib.Path(td) / "save" / "ttd3d_quick.sav"
            state = FakeSharedState(on_request=ignore_removal, save_path=save)
            client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
            with self.assertRaisesRegex(rl.BridgeResponseError, "removed rail tile"):
                rl.execute_rail_loop(client, private_save=save, sleep=lambda _s: None, log=lambda _m: None)
            self.assertNotIn(rl.REQ_QUICK_LOAD, state.requests_seen)

    def test_missing_or_preexisting_save_blocks_quickload(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            save = pathlib.Path(td) / "save" / "ttd3d_quick.sav"
            state = FakeSharedState()
            client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
            with self.assertRaises(rl.RailLoopSafetyError):
                rl.execute_rail_loop(client, private_save=save, sleep=lambda _s: None, log=lambda _m: None)
            self.assertNotIn(rl.REQ_QUICK_LOAD, state.requests_seen)
            save.parent.mkdir()
            save.write_bytes(b"old")
            state2 = FakeSharedState()
            client2 = rl.BridgeClient(state2, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
            with self.assertRaises(rl.RailLoopSafetyError):
                rl.execute_rail_loop(client2, private_save=save, sleep=lambda _s: None, log=lambda _m: None)
            self.assertNotIn(rl.REQ_QUICK_SAVE, state2.requests_seen)

    def test_probe_failure_is_not_treated_as_absence(self) -> None:
        kernel = FakeKernel32()
        def denied(*args):
            kernel.last_error = 5
            return 0
        kernel.OpenFileMappingW = denied
        mapping, request, server = rl.private_names("a" * 32)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(kernel, get_last_error=kernel.get_last_error, set_last_error=kernel.set_last_error,
                mapping_name=mapping, request_mutex_name=request, server_mutex_name=server)

    def test_confirmed_quit_and_exit_validation(self) -> None:
        # 1. Non-zero exit code after ConfirmedQuit rejected
        state = FakeSharedState()
        proc_bad = FakeProc(exit_code=7)
        client = rl.BridgeClient(state, FakeKernel32(), 55, proc_bad, expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.BridgeResponseError) as ctx:
            client.confirmed_quit_and_wait()
        self.assertIn("non-zero return code 7", str(ctx.exception))

        # 2. Timeout waiting for process exit after ConfirmedQuit rejected
        proc_hang = FakeProc(wait_timeout=True)
        client2 = rl.BridgeClient(FakeSharedState(), FakeKernel32(), 55, proc_hang, expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.BridgeResponseError) as ctx2:
            client2.confirmed_quit_and_wait(exit_timeout_s=0.1)
        self.assertIn("did not exit", str(ctx2.exception))

        # 3. ConfirmedQuit rejected by bridge (command_result == 0)
        def quit_failed(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == rl.REQ_CONFIRMED_QUIT:
                st.status = rl.STATUS_COMMAND_COMPLETE
                st.command_result = 0
                st.command_error = 123
                st.response_sequence = seq
                return True
            return False

        client3 = rl.BridgeClient(
            FakeSharedState(on_request=quit_failed),
            FakeKernel32(),
            55,
            FakeProc(),
            expected_epoch=1,
            sleep=lambda _s: None,
        )
        with self.assertRaises(rl.BridgeResponseError) as ctx3:
            client3.confirmed_quit_and_wait()
        self.assertIn("ConfirmedQuit failed", str(ctx3.exception))

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, pathlib, sys
if __debug__:
    raise SystemExit("Expected -O to disable __debug__")
spec = importlib.util.spec_from_file_location("rl_opt", {str(HARNESS_PATH)!r})
mod = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = mod
spec.loader.exec_module(mod)

# 1. Fixed exe enforced under -O
try:
    mod.validate_executable_path(r"C:\\wrong\\openttd.exe", require_exists=False)
except mod.RailLoopSafetyError:
    pass
else:
    raise SystemExit("validate_executable_path did not fail under -O")

# 2. Token validation enforced under -O
try:
    mod.private_names("invalid")
except mod.RailLoopSafetyError:
    pass
else:
    raise SystemExit("invalid token accepted under -O")

# 3. Header validation enforced under -O
class BadState:
    magic = 0
    version = 168
    server_epoch = 1
    map_generation = 1
try:
    mod.validate_bridge_header(BadState())
except mod.BridgeResponseError:
    pass
else:
    raise SystemExit("validate_bridge_header did not fail under -O")

print("OPT_OK")
"""
        proc = subprocess.run(
            [sys.executable, "-B", "-O", "-c", script],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, f"python -B -O check failed: {proc.stderr}")
        self.assertIn("OPT_OK", proc.stdout)

    def test_joined_station_expansion_failure_raises(self) -> None:
        def no_join_tile(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == rl.REQ_BUILD_RAIL_STATION and int(st.request_station_id) != 0xFFFFFFFF:
                st.status = rl.STATUS_COMMAND_COMPLETE
                st.command_result = 1
                st.command_error = 0
                st.response_sequence = seq
                return True
            return False

        state = FakeSharedState(on_request=no_join_tile)
        client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaisesRegex(rl.BridgeResponseError, "Joined station expansion"):
            rl.execute_rail_loop(client, private_save=pathlib.Path("unused"), sleep=lambda _s: None, log=lambda _m: None)

    def test_exact_passenger_count_mismatch_raises(self) -> None:
        def wrong_capacity(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == 33:
                st.vehicles[1].consist_head_id = st.request_y
                st.vehicles[0].cargo_capacity_by_type = [0] * 64
                st.vehicles[0].cargo_capacity_by_type[0] = 39  # off by 1
                st.status = rl.STATUS_COMMAND_COMPLETE
                st.command_result = 1
                st.response_sequence = seq
                return True
            return False

        state = FakeSharedState(on_request=wrong_capacity)
        client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaisesRegex(rl.BridgeResponseError, "exact passenger capacity"):
            rl.execute_rail_loop(client, private_save=pathlib.Path("unused"), sleep=lambda _s: None, log=lambda _m: None)

    def test_refit_noop_raises(self) -> None:
        def noop_refit(st: FakeSharedState, seq: int) -> bool:
            if st.request_kind == rl.REQ_REFIT_VEHICLE:
                st.status = rl.STATUS_COMMAND_COMPLETE
                st.command_result = 1
                st.command_error = 0
                st.response_sequence = seq
                return True
            return False

        state = FakeSharedState(on_request=noop_refit)
        client = rl.BridgeClient(state, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaisesRegex(rl.BridgeResponseError, "RefitTrainAlt"):
            rl.execute_rail_loop(client, private_save=pathlib.Path("unused"), sleep=lambda _s: None, log=lambda _m: None)


if __name__ == "__main__":
    unittest.main()
