#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_multiplayer_and_editor_regressions.py.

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
from types import SimpleNamespace

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS_PATH = REPO_ROOT / "tools" / "test_multiplayer_and_editor_regressions.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_mp_editor_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 bridge and path semantics")

me = _load_harness()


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


@dataclass
class FakeVehicle:
    id: int
    vehicle_type: int = 0
    engine_id: int = 8
    group_id: int = 0xFFFE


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
    def __init__(self, *, mode: str = "singleplayer"):
        self.mode = mode
        self._request_sequence = 0
        self.magic = me.EXPECTED_MAGIC
        self.version = me.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1

        self.response_sequence = 0
        self.status = me.STATUS_READY
        self.request_kind = 0
        self.request_argument = 0
        self.request_x = 0
        self.request_y = 0
        self.request_width = 0
        self.request_height = 0
        self.request_station_id = 0xFFFFFFFF
        self.request_expected_map_generation = 0
        self.request_filename = b""

        self.command_result = 0
        self.command_error = 0
        self.command_cost = 0

        self.tiles = [FakeTile(x=x, y=y) for y in range(10, 24) for x in range(10, 24)]
        self.tile_count = len(self.tiles)
        self.entities: list[FakeEntity] = [FakeEntity(id=1, tile_x=5, tile_y=5, kind=3)]
        self.entity_count = 1
        self.vehicles: list[FakeVehicle] = []
        self.vehicle_count = 0
        self.vehicle_details: list[FakeVehicle] = []
        self.vehicle_detail_count = 0
        self.groups: list[SimpleNamespace] = []
        self.group_count = 0
        self.autoreplace_candidate_from_engine = 0xFFFF
        self.requests_seen: list[int] = []

    @property
    def request_sequence(self) -> int:
        return self._request_sequence

    @request_sequence.setter
    def request_sequence(self, value: int) -> None:
        self._request_sequence = value
        self.requests_seen.append(int(self.request_kind))
        self._handle(value)

    def _handle(self, seq: int) -> None:
        kind = int(self.request_kind)
        x, y = int(self.request_x), int(self.request_y)
        if kind == me.REQ_REGION_SNAPSHOT:
            self.status = me.STATUS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_CONFIRMED_QUIT:
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif self.mode == "dedicated":
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 0
            self.command_error = me.NETWORK_COMMAND_NOT_SUPPORTED
        elif kind == me.REQ_BUILD_RAIL_STATION:
            self.entities.append(FakeEntity(id=10, tile_x=x, tile_y=y, kind=1))
            self.entity_count = len(self.entities)
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_LIST_ENTITIES:
            self.status = me.STATUS_ENTITY_DIRECTORY_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_BUY_TRAIN:
            self.vehicles.append(FakeVehicle(id=50))
            self.vehicle_count = len(self.vehicles)
            self.vehicle_details = self.vehicles
            self.vehicle_detail_count = len(self.vehicles)
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_FLEET_SNAPSHOT:
            self.status = me.STATUS_FLEET_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_CREATE_GROUP:
            self.groups.append(SimpleNamespace(id=7))
            self.group_count = len(self.groups)
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_ASSIGN_VEHICLE_GROUP:
            for v in self.vehicles:
                if v.id == x:
                    v.group_id = y
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_DELETE_GROUP:
            self.groups = [g for g in self.groups if g.id != x]
            self.group_count = len(self.groups)
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_LIST_AUTOREPLACE_CANDIDATES:
            self.autoreplace_candidate_from_engine = x
            self.status = me.STATUS_AUTOREPLACE_CANDIDATES_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == me.REQ_FOUND_TOWN:
            self.entities.append(FakeEntity(id=2, tile_x=x, tile_y=y, kind=3))
            self.entity_count = len(self.entities)
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (
            me.REQ_INCREASE_LOAN,
            me.REQ_BUILD_RAIL_DEPOT,
            me.REQ_RENAME_GROUP,
            me.REQ_SET_GROUP_FLAG,
            me.REQ_INSERT_STATION_ORDER,
            me.REQ_CHANGE_VEHICLE_TIMETABLE,
            me.REQ_SET_VEHICLE_TIMETABLE_AUTOFILL,
            me.REQ_SET_VEHICLE_ON_TIME,
            me.REQ_EXPAND_TOWN,
        ):
            self.status = me.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        else:
            self.status = 2
            self.command_result = 0
            self.command_error = 0xFFFFFFFB
        self.response_sequence = seq


class FakeKernel32:
    def __init__(self):
        self.mapping_exists = False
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
        self.last_error = me.ERROR_FILE_NOT_FOUND
        return 0

    def OpenFileMappingW(self, _acc, _inh, name: str) -> int:
        self.names.append(name)
        if self.mapping_exists:
            self._next += 1
            return self._next
        self.last_error = me.ERROR_FILE_NOT_FOUND
        return 0

    def MapViewOfFile(self, *_args) -> int:
        return 999

    def UnmapViewOfFile(self, _v: int) -> int:
        return 1

    def WaitForSingleObject(self, _m: int, _ms: int) -> int:
        return me.WAIT_OBJECT_0

    def ReleaseMutex(self, _m: int) -> int:
        return 1

    def CloseHandle(self, _h: int) -> int:
        return 1


class MultiplayerAndEditorRegressionTests(unittest.TestCase):
    def test_no_assert_statements_in_harness(self) -> None:
        tree = ast.parse(HARNESS_PATH.read_text(encoding="utf-8"), filename=str(HARNESS_PATH))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [])

    def test_dynamic_protocol_version_is_171(self) -> None:
        self.assertEqual(me.EXPECTED_VERSION, 171)
        self.assertIn("v171.CommandParity1", me.MAPPING_NAME)

    def test_full_offline_mock_groups_editor_and_dedicated(self) -> None:
        kernel = FakeKernel32()
        tokens = iter(["1" * 32, "2" * 32, "3" * 32])
        states: list[FakeSharedState] = []
        logs: list[str] = []

        def fake_popen(cmd, **kwargs):
            mode = "dedicated" if "-D" in cmd else ("editor" if "-e" in cmd else "singleplayer")
            states.append(FakeSharedState(mode=mode))
            kernel.mapping_exists = True
            kernel.request_mutex_exists = True
            return FakeProc(exit_code=0)

        def view_to_state(_v):
            kernel.mapping_exists = False
            kernel.request_mutex_exists = False
            return states[-1]

        rc = me.run_live_multiplayer_and_editor_regressions(
            me.FIXED_OPENTTD_EXE,
            require_exe_exists=False,
            kernel32=kernel,
            get_last_error=kernel.get_last_error,
            set_last_error=kernel.set_last_error,
            popen_factory=fake_popen,
            view_to_state=view_to_state,
            token_factory=lambda: next(tokens),
            sleep=lambda _s: None,
            log=logs.append,
        )
        self.assertEqual(rc, 0)
        self.assertEqual(len(states), 3)
        self.assertTrue(any("Vehicle Group lifecycle" in line for line in logs))
        self.assertTrue(any("Scenario Editor FoundTown" in line for line in logs))
        self.assertTrue(any("Dedicated server rejected" in line for line in logs))

    def test_dedicated_allowing_mutation_raises(self) -> None:
        st = FakeSharedState(mode="singleplayer")  # wrongly allows IncreaseLoan
        client = me.BridgeClient(st, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _: None)
        with self.assertRaisesRegex(me.BridgeResponseError, "NETWORK_COMMAND_NOT_SUPPORTED"):
            me.execute_dedicated_authority_regressions(client, log=lambda _: None)

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, sys
if __debug__:
    raise SystemExit("Expected -O")
spec = importlib.util.spec_from_file_location("me_opt", {str(HARNESS_PATH)!r})
mod = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = mod
spec.loader.exec_module(mod)
try:
    mod.validate_executable_path(r"C:\\wrong\\openttd.exe", require_exists=False)
except mod.MultiplayerEditorSafetyError:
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
