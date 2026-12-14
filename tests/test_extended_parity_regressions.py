#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_extended_parity_regressions.py.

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
HARNESS_PATH = REPO_ROOT / "tools" / "test_extended_parity_regressions.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_extended_parity_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


if sys.platform != "win32":
    raise unittest.SkipTest("Win32 bridge and path semantics")

ep = _load_harness()


@dataclass
class FakeTile:
    x: int
    y: int
    tile_type: int = 0
    slope: int = 0
    corner_north_height: int = 2
    entity_id: int = 0xFFFFFFFF


@dataclass
class FakeEntity:
    id: int
    tile_x: int
    tile_y: int
    kind: int = 1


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
    def __init__(self, *, map_w: int = 128, map_h: int = 128, save_path: pathlib.Path | None = None):
        self._request_sequence = 0
        self.magic = ep.EXPECTED_MAGIC
        self.version = ep.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1
        self.map_width = map_w
        self.map_height = map_h
        self.save_path = save_path

        self.response_sequence = 0
        self.status = ep.STATUS_READY
        self.request_kind = 0
        self.request_argument = 0
        self.request_x = 0
        self.request_y = 0
        self.request_width = 0
        self.request_height = 0
        self.request_expected_map_generation = 0
        self.request_filename = b""

        self.command_result = 0
        self.command_error = 0
        self.command_cost = 0

        self.company_valid = 1
        self.company_money = 100_000
        self.company_loan = 100_000
        self.finance_years = [SimpleNamespace(category_amounts=[0] * 13)]
        self.finance_year_count = 1

        self.tiles = [FakeTile(x=x, y=y) for y in range(20, 32) for x in range(20, 34)]
        self.tile_count = len(self.tiles)
        self.entities: list[FakeEntity] = [FakeEntity(id=5, tile_x=10, tile_y=10, kind=3)]
        self.entity_count = 1
        self.town_detail = SimpleNamespace(valid=1, town_id=5)
        self.renamed: dict[int, bytes] = {}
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
        if kind == ep.REQ_REGION_SNAPSHOT:
            self.status = ep.STATUS_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_INCREASE_LOAN:
            self.company_loan += 10_000
            self.company_money += 10_000
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_DECREASE_LOAN:
            self.company_loan -= 10_000
            self.company_money -= 10_000
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_BUILD_RAIL_DEPOT:
            for t in self.tiles:
                if t.x == x and t.y == y:
                    t.entity_id = 3  # DepotID published via GetDepotIndex(tile).base()
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_BUILD_RAIL_STATION:
            self.entities.append(FakeEntity(id=12, tile_x=x, tile_y=y, kind=1))
            self.entity_count = len(self.entities)
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_LIST_ENTITIES:
            self.status = ep.STATUS_ENTITY_DIRECTORY_READY
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_QUERY_TOWN_DETAIL:
            self.town_detail = SimpleNamespace(valid=1, town_id=x)
            self.status = ep.STATUS_TOWN_DETAIL_READY
            self.command_result = 1
            self.command_error = 0
        elif kind in (ep.REQ_RENAME_COMPANY, ep.REQ_RENAME_STATION, ep.REQ_RENAME_DEPOT):
            self.renamed[kind] = bytes(self.request_filename)
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_QUICK_SAVE:
            if self.save_path is not None:
                self.save_path.parent.mkdir(parents=True, exist_ok=True)
                self.save_path.write_bytes(b"private fixture")
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == ep.REQ_QUICK_LOAD:
            self.map_generation += 1
            self.status = ep.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind in (
            ep.REQ_TERRAFORM_LAND,
            ep.REQ_LEVEL_LAND,
            ep.REQ_CLEAR_AREA,
            ep.REQ_BUILD_RAIL_LINE,
            ep.REQ_BUILD_SIGNAL,
            ep.REQ_REMOVE_SIGNAL,
            ep.REQ_BUILD_CANAL_LINE,
            ep.REQ_DO_TOWN_ACTION,
            ep.REQ_CONFIRMED_QUIT,
        ):
            self.status = ep.STATUS_COMMAND_COMPLETE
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
        self.last_error = ep.ERROR_FILE_NOT_FOUND
        return 0

    def OpenFileMappingW(self, _acc, _inh, name: str) -> int:
        self.names.append(name)
        if self.mapping_exists:
            self._next += 1
            return self._next
        self.last_error = ep.ERROR_FILE_NOT_FOUND
        return 0

    def MapViewOfFile(self, *_args) -> int:
        return 999

    def UnmapViewOfFile(self, _v: int) -> int:
        return 1

    def WaitForSingleObject(self, _m: int, _ms: int) -> int:
        return ep.WAIT_OBJECT_0

    def ReleaseMutex(self, _m: int) -> int:
        return 1

    def CloseHandle(self, _h: int) -> int:
        return 1


class ExtendedParityRegressionTests(unittest.TestCase):
    def test_no_assert_statements_in_harness(self) -> None:
        tree = ast.parse(HARNESS_PATH.read_text(encoding="utf-8"), filename=str(HARNESS_PATH))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [])

    def test_dynamic_protocol_version_is_169(self) -> None:
        self.assertEqual(ep.EXPECTED_VERSION, 169)
        self.assertIn("v169.CommandParity1", ep.MAPPING_NAME)

    def test_full_offline_mock_terrain_economy_and_large_world(self) -> None:
        kernel = FakeKernel32()
        tokens = iter(["e" * 32, "f" * 32])
        states: list[FakeSharedState] = []
        logs: list[str] = []

        def fake_popen(cmd, **kwargs):
            cfg = pathlib.Path(cmd[cmd.index("-c") + 1])
            text = cfg.read_text(encoding="utf-8")
            is_large = "map_x = 10" in text and "map_y = 9" in text
            st = FakeSharedState(
                map_w=1024 if is_large else 128,
                map_h=512 if is_large else 128,
                save_path=cfg.parent / "save" / "ttd3d_quick.sav",
            )
            states.append(st)
            kernel.mapping_exists = True
            kernel.request_mutex_exists = True
            return FakeProc(exit_code=0)

        def view_to_state(_v):
            # Reset mapping_exists so the second session's probe_no_existing_bridge sees clean IPC
            kernel.mapping_exists = False
            kernel.request_mutex_exists = False
            return states[-1]

        rc = ep.run_live_extended_regressions(
            ep.FIXED_OPENTTD_EXE,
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
        self.assertEqual(len(states), 2)
        self.assertIn(ep.REQ_RENAME_DEPOT, states[0].renamed)
        self.assertEqual(states[1].map_width, 1024)
        self.assertEqual(states[1].map_height, 512)
        self.assertTrue(any("Large-world (1024x512)" in line for line in logs))

    def test_missing_depot_entity_id_raises(self) -> None:
        st = FakeSharedState()
        orig = st._handle

        def no_depot_id(seq: int) -> None:
            orig(seq)
            if int(st.request_kind) == ep.REQ_BUILD_RAIL_DEPOT:
                for t in st.tiles:
                    t.entity_id = 0xFFFFFFFF

        st._handle = no_depot_id  # type: ignore[method-assign]
        client = ep.BridgeClient(st, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _: None)
        with self.assertRaisesRegex(ep.BridgeResponseError, "missing DepotID"):
            ep.execute_terrain_and_economy_regressions(
                client, private_save=pathlib.Path("unused"), sleep=lambda _: None, log=lambda _: None
            )

    def test_safety_enforced_under_python_dash_O(self) -> None:
        script = f"""
import importlib.util, sys
if __debug__:
    raise SystemExit("Expected -O")
spec = importlib.util.spec_from_file_location("ep_opt", {str(HARNESS_PATH)!r})
mod = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = mod
spec.loader.exec_module(mod)
try:
    mod.validate_executable_path(r"C:\\wrong\\openttd.exe", require_exists=False)
except mod.ExtendedParitySafetyError:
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
