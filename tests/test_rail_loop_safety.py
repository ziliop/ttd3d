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

MOCK_PROVABLE_CAPABILITIES = rl.ProtocolCapabilities(
    version=168,
    supports_per_instance_mapping=False,
    exposes_server_pid=True,
    exposes_session_nonce=True,
    exposes_verified_save_root=True,
    supports_explicit_private_save_path=False,
)


@dataclass
class FakeTile:
    x: int
    y: int
    tile_type: int = 0
    slope: int = 0
    corner_north_height: int = 2
    rail_track_bits: int = 0


@dataclass
class FakeEntity:
    id: int
    tile_x: int
    tile_y: int


@dataclass
class FakeVehicle:
    id: int
    vehicle_type: int = 0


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
        pid: int = 4242,
        nonce: str = "test-nonce-1234",
        save_root: str = "",
        on_request=None,
    ):
        self._on_request = on_request
        self._request_sequence = 0
        self.magic = rl.EXPECTED_MAGIC
        self.version = rl.EXPECTED_VERSION
        self.server_epoch = 1
        self.map_generation = 1
        self.server_pid = pid
        self.session_nonce = nonce.encode("utf-8")
        self.save_root = save_root.encode("utf-8")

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
            FakeTile(x=x, y=y) for y in range(10, 20) for x in range(10, 25)
        ]
        self.tile_count = len(self.tiles)
        self.entities: list[FakeEntity] = []
        self.entity_count = 0
        self.vehicles: list[FakeVehicle] = []
        self.vehicle_count = 0

        self.saved_tiles_rail: dict[tuple[int, int], int] = {}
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
            self.entities.append(FakeEntity(id=77, tile_x=int(self.request_x), tile_y=int(self.request_y)))
            self.entity_count = len(self.entities)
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
            self.vehicles.append(FakeVehicle(id=101, vehicle_type=0))
            self.vehicle_count = len(self.vehicles)
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_FLEET_SNAPSHOT:
            self.status = rl.STATUS_FLEET_READY
            self.command_result = 1
            self.command_error = 0
        elif kind in (rl.REQ_INSERT_STATION_ORDER, rl.REQ_START_STOP_VEHICLE):
            self.status = rl.STATUS_COMMAND_COMPLETE
            self.command_result = 1
            self.command_error = 0
        elif kind == rl.REQ_QUICK_SAVE:
            self.saved_tiles_rail = {(t.x, t.y): t.rail_track_bits for t in self.tiles}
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

    def get_last_error(self) -> int:
        return self.last_error

    def set_last_error(self, value: int) -> None:
        self.last_error = value

    def CreateMutexW(self, _sa, _initial_owner, name: str) -> int:
        self._next_handle += 1
        if name == rl.SERVER_MUTEX_NAME and self.server_mutex_exists:
            self.last_error = rl.ERROR_ALREADY_EXISTS
        else:
            self.last_error = 0
        return self._next_handle

    def OpenMutexW(self, _access: int, _inherit: bool, name: str) -> int:
        if name == rl.REQUEST_MUTEX_NAME and self.request_mutex_exists:
            self._next_handle += 1
            return self._next_handle
        return 0

    def OpenFileMappingW(self, access: int, _inherit: bool, _name: str) -> int:
        self.open_mapping_accesses.append(access)
        if self.mapping_exists:
            self._next_handle += 1
            return self._next_handle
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

    def test_protocol_168_refuses_live_mutation_and_reports_dependency(self) -> None:
        with self.assertRaises(rl.ProtocolOwnershipError) as ctx:
            rl.require_provable_live_mutation_protocol(rl.PROTOCOL_168_CAPABILITIES)
        msg = str(ctx.exception)
        self.assertIn("v168", msg)
        self.assertIn("server_pid", msg)
        self.assertIn("session_nonce", msg)
        self.assertIn("save_root", msg)
        self.assertIn("ttd3d_quick.sav", msg)

        # Partial capabilities must also be refused
        only_ownership = rl.ProtocolCapabilities(
            version=169,
            supports_per_instance_mapping=True,
            exposes_server_pid=True,
            exposes_session_nonce=True,
            exposes_verified_save_root=False,
            supports_explicit_private_save_path=False,
        )
        with self.assertRaises(rl.ProtocolOwnershipError):
            rl.require_provable_live_mutation_protocol(only_ownership)

        only_save = rl.ProtocolCapabilities(
            version=169,
            supports_per_instance_mapping=False,
            exposes_server_pid=True,
            exposes_session_nonce=False,
            exposes_verified_save_root=True,
            supports_explicit_private_save_path=True,
        )
        with self.assertRaises(rl.ProtocolOwnershipError):
            rl.require_provable_live_mutation_protocol(only_save)

    def test_main_refuses_protocol_168_without_launching_or_touching_bridge(self) -> None:
        stderr_buf = io.StringIO()
        with (
            mock.patch.object(rl, "validate_executable_path", return_value=rl.FIXED_OPENTTD_EXE),
            mock.patch.object(rl.subprocess, "Popen", side_effect=AssertionError("Popen must not run")),
            mock.patch.object(rl, "probe_no_existing_bridge", side_effect=AssertionError("probe must not run")),
            mock.patch("sys.stderr", stderr_buf),
        ):
            rc = rl.main([str(rl.FIXED_OPENTTD_EXE)])
        self.assertEqual(rc, 3)
        self.assertIn("REFUSED:", stderr_buf.getvalue())
        self.assertIn("server_pid", stderr_buf.getvalue())

    def test_probe_refuses_existing_server_mutex_mapping_or_request_mutex(self) -> None:
        # 1. Existing server mutex
        k1 = FakeKernel32(server_mutex_exists=True)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(k1, get_last_error=k1.get_last_error, set_last_error=k1.set_last_error)
        self.assertEqual(len(k1.closed_handles), 1)

        # 2. Existing mapping (must be probed read-only)
        k2 = FakeKernel32(mapping_exists_initially=True)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(k2, get_last_error=k2.get_last_error, set_last_error=k2.set_last_error)
        self.assertEqual(k2.open_mapping_accesses, [rl.FILE_MAP_READ])
        self.assertEqual(len(k2.closed_handles), 2)

        # 3. Existing request mutex
        k3 = FakeKernel32(request_mutex_exists=True)
        with self.assertRaises(rl.RailLoopSafetyError):
            rl.probe_no_existing_bridge(k3, get_last_error=k3.get_last_error, set_last_error=k3.set_last_error)
        self.assertEqual(len(k3.closed_handles), 2)

        # 4. Clean system passes
        k4 = FakeKernel32()
        rl.probe_no_existing_bridge(k4, get_last_error=k4.get_last_error, set_last_error=k4.set_last_error)
        self.assertEqual(k4.open_mapping_accesses, [rl.FILE_MAP_READ])
        self.assertEqual(len(k4.closed_handles), 1)

    def test_validate_exclusive_ownership_and_save_path(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = pathlib.Path(td)
            valid_save = root / "save"
            state = FakeSharedState(pid=4242, nonce="abc", save_root=str(valid_save))
            rl.validate_exclusive_ownership_and_save_path(
                state, expected_pid=4242, expected_nonce="abc", private_root=root
            )

            # Wrong PID
            with self.assertRaises(rl.ProtocolOwnershipError):
                rl.validate_exclusive_ownership_and_save_path(
                    state, expected_pid=9999, expected_nonce="abc", private_root=root
                )

            # Wrong nonce
            with self.assertRaises(rl.ProtocolOwnershipError):
                rl.validate_exclusive_ownership_and_save_path(
                    state, expected_pid=4242, expected_nonce="wrong", private_root=root
                )

            # Save root escaping private temp root
            escaped = FakeSharedState(
                pid=4242, nonce="abc", save_root=str(root.parent / "other_save")
            )
            with self.assertRaises(rl.ProtocolOwnershipError):
                rl.validate_exclusive_ownership_and_save_path(
                    escaped, expected_pid=4242, expected_nonce="abc", private_root=root
                )

            # Relative save root
            rel = FakeSharedState(pid=4242, nonce="abc", save_root="save")
            with self.assertRaises(rl.ProtocolOwnershipError):
                rl.validate_exclusive_ownership_and_save_path(
                    rel, expected_pid=4242, expected_nonce="abc", private_root=root
                )

    def test_full_offline_mock_rail_loop_happy_path(self) -> None:
        kernel = FakeKernel32()
        proc = FakeProc(pid=4242, exit_code=0)
        state_holder: dict[str, FakeSharedState] = {}
        logs: list[str] = []
        captured_cfg: dict[str, str] = {}

        def fake_popen(cmd, **_kwargs):
            cfg_path = pathlib.Path(cmd[cmd.index("-c") + 1])
            captured_cfg["text"] = cfg_path.read_text(encoding="utf-8")
            kernel.mapping_exists = True
            state_holder["state"] = FakeSharedState(
                pid=proc.pid,
                nonce="fixed-test-nonce",
                save_root=str(cfg_path.parent / "save"),
            )
            return proc

        rc = rl.run_live_rail_loop(
            rl.FIXED_OPENTTD_EXE,
            require_exe_exists=False,
            capabilities=MOCK_PROVABLE_CAPABILITIES,
            kernel32=kernel,
            get_last_error=kernel.get_last_error,
            set_last_error=kernel.set_last_error,
            popen_factory=fake_popen,
            view_to_state=lambda _v: state_holder["state"],
            session_nonce_factory=lambda: "fixed-test-nonce",
            sleep=lambda _s: None,
            log=logs.append,
        )
        self.assertEqual(rc, 0)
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
            rl.execute_rail_loop(client4, sleep=lambda _s: None, log=lambda _m: None)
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

        state5 = FakeSharedState(on_request=no_restore)
        client5 = rl.BridgeClient(state5, FakeKernel32(), 55, FakeProc(), expected_epoch=1, sleep=lambda _s: None)
        with self.assertRaises(rl.BridgeResponseError) as ctx5:
            rl.execute_rail_loop(client5, sleep=lambda _s: None, log=lambda _m: None)
        self.assertIn("did not restore rail_track_bits", str(ctx5.exception))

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

# 2. Protocol 168 refusal enforced under -O
try:
    mod.require_provable_live_mutation_protocol(mod.PROTOCOL_168_CAPABILITIES)
except mod.ProtocolOwnershipError:
    pass
else:
    raise SystemExit("require_provable_live_mutation_protocol did not fail under -O")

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


if __name__ == "__main__":
    unittest.main()
