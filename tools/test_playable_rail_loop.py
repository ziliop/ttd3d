"""Gate 2 playable rail loop conformance harness with strict safety guards."""

from __future__ import annotations

import ctypes
import os
import pathlib
import re
import secrets
import struct
import subprocess
import sys
import tempfile
import time
from typing import Any, Callable

FIXED_OPENTTD_EXE = pathlib.Path(r"D:\Projects\ttd3d\dist\Windows\OpenTTD\openttd.exe")

# Protocol constants read dynamically from src/ttd3d_bridge_protocol.h (no import-time side effects).
_DEFAULT_MAPPING_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService"
_DEFAULT_REQUEST_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService.RequestMutex"
_DEFAULT_SERVER_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService.ServerMutex"
EXPECTED_MAGIC = 0x33445454  # "TTD3"
_DEFAULT_VERSION = 168


def _load_protocol_constants() -> tuple[str, str, str, int]:
    header = pathlib.Path(__file__).resolve().parents[1] / "src" / "ttd3d_bridge_protocol.h"
    if not header.is_file():
        return (
            _DEFAULT_MAPPING_NAME,
            _DEFAULT_REQUEST_MUTEX_NAME,
            _DEFAULT_SERVER_MUTEX_NAME,
            _DEFAULT_VERSION,
        )
    text = header.read_text(encoding="utf-8")

    def _str(name: str, default: str) -> str:
        m = re.search(rf'\b{name}\[\]\s*=\s*"([^"]+)"', text)
        return m.group(1).replace("\\\\", "\\") if m else default

    m_ver = re.search(r"\bVERSION\s*=\s*(\d+)\s*;", text)
    version = int(m_ver.group(1)) if m_ver else _DEFAULT_VERSION
    return (
        _str("SHARED_MEMORY_NAME", _DEFAULT_MAPPING_NAME),
        _str("REQUEST_MUTEX_NAME", _DEFAULT_REQUEST_MUTEX_NAME),
        _str("SERVER_MUTEX_NAME", _DEFAULT_SERVER_MUTEX_NAME),
        version,
    )


MAPPING_NAME, REQUEST_MUTEX_NAME, SERVER_MUTEX_NAME, EXPECTED_VERSION = _load_protocol_constants()

FILE_MAP_READ = 0x0004
FILE_MAP_ALL_ACCESS = 0xF001F
SYNCHRONIZE = 0x00100000
WAIT_OBJECT_0 = 0x00000000
WAIT_ABANDONED = 0x00000080
ERROR_ALREADY_EXISTS = 183
ERROR_FILE_NOT_FOUND = 2

# Bridge RequestKind values (src/ttd3d_bridge_protocol.h).
REQ_REGION_SNAPSHOT = 1
REQ_BUILD_SINGLE_RAIL = 2
REQ_REMOVE_SINGLE_RAIL = 3
REQ_BUILD_RAIL_LINE = 6
REQ_BUILD_SIGNAL = 8
REQ_BUILD_RAIL_STATION = 10
REQ_FAST_FORWARD = 13
REQ_QUICK_SAVE = 14
REQ_QUICK_LOAD = 15
REQ_INCREASE_LOAN = 20
REQ_BUILD_RAIL_DEPOT = 22
REQ_BUY_TRAIN = 23
REQ_INSERT_STATION_ORDER = 24
REQ_START_STOP_VEHICLE = 25
REQ_FLEET_SNAPSHOT = 32
REQ_REFIT_VEHICLE = 44
REQ_LIST_REFIT_OPTIONS = 45
REQ_LIST_ENTITIES = 46
REQ_CONFIRMED_QUIT = 131
REQ_QUERY_RAIL_STATION_JOIN_CANDIDATES = 135

REQUEST_FLAG_JOIN_ADJACENT = 1 << 17

# Bridge Status values (src/ttd3d_bridge_protocol.h).
STATUS_READY = 1
STATUS_COMMAND_COMPLETE = 4
STATUS_FLEET_READY = 6
STATUS_REFIT_OPTIONS_READY = 8
STATUS_ENTITY_DIRECTORY_READY = 9
STATUS_RAIL_STATION_JOIN_CANDIDATES_READY = 23


class RailLoopError(RuntimeError):
    """Base error for Gate 2 playable rail loop verification failures."""


class RailLoopSafetyError(RailLoopError):
    """Raised when a safety precondition fails before or during bridge access."""


class ProtocolOwnershipError(RailLoopSafetyError):
    """Raised when the bridge protocol cannot prove exclusive ownership or private save paths."""


class BridgeResponseError(RailLoopError):
    """Raised when a bridge response or process exit status is invalid."""


def private_names(token: str) -> tuple[str, str, str]:
    if not isinstance(token, str) or re.fullmatch(r"[0-9a-f]{32}", token) is None:
        raise RailLoopSafetyError("Instance token must be exactly 32 lowercase hexadecimal characters")
    suffix = ".Test." + token
    return MAPPING_NAME + suffix, REQUEST_MUTEX_NAME + suffix, SERVER_MUTEX_NAME + suffix


def _norm_windows_path(path: pathlib.Path) -> str:
    return os.path.normcase(os.path.abspath(str(path)))


def validate_executable_path(
    exe_arg: str | pathlib.Path,
    *,
    expected_exe: pathlib.Path = FIXED_OPENTTD_EXE,
    require_exists: bool = True,
) -> pathlib.Path:
    """Enforce the exact fixed OpenTTD executable path without symlink redirection."""
    if not isinstance(exe_arg, (str, pathlib.Path)) or not str(exe_arg).strip():
        raise RailLoopSafetyError("Executable path must be a non-empty path")
    raw_path = pathlib.Path(exe_arg)
    if not raw_path.is_absolute():
        raise RailLoopSafetyError(
            f"Refusing relative executable path {str(exe_arg)!r}; required exact path {expected_exe}"
        )

    expected_norm = _norm_windows_path(expected_exe)
    candidate_norm = _norm_windows_path(raw_path)
    if candidate_norm != expected_norm:
        raise RailLoopSafetyError(
            f"Refusing non-canonical openttd.exe path {str(exe_arg)!r}; required {expected_exe}"
        )

    resolved_expected = _norm_windows_path(expected_exe.resolve(strict=False))
    resolved_candidate = _norm_windows_path(raw_path.resolve(strict=False))
    if resolved_candidate != resolved_expected:
        raise RailLoopSafetyError(
            f"Refusing redirected executable path {str(exe_arg)!r} -> {resolved_candidate!r}; "
            f"required {expected_exe}"
        )

    if require_exists:
        if raw_path.is_symlink():
            raise RailLoopSafetyError(f"Refusing symlink executable: {raw_path}")
        if not raw_path.is_file():
            raise FileNotFoundError(f"openttd.exe not found: {raw_path}")

    return expected_exe


def _configure_kernel32(kernel32: Any) -> None:
    """Configure Win32 ctypes prototypes when using the real kernel32 DLL."""
    if not isinstance(kernel32, ctypes.WinDLL):
        return
    kernel32.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.OpenFileMappingW.restype = ctypes.c_void_p
    kernel32.MapViewOfFile.argtypes = [
        ctypes.c_void_p,
        ctypes.c_uint32,
        ctypes.c_uint32,
        ctypes.c_uint32,
        ctypes.c_size_t,
    ]
    kernel32.MapViewOfFile.restype = ctypes.c_void_p
    kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    kernel32.UnmapViewOfFile.restype = ctypes.c_int
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    kernel32.OpenMutexW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.OpenMutexW.restype = ctypes.c_void_p
    kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel32.WaitForSingleObject.restype = ctypes.c_uint32
    kernel32.ReleaseMutex.argtypes = [ctypes.c_void_p]
    kernel32.ReleaseMutex.restype = ctypes.c_int
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.restype = ctypes.c_int


def probe_no_existing_bridge(
    kernel32: Any,
    *,
    get_last_error: Callable[[], int] = lambda: ctypes.get_last_error(),
    set_last_error: Callable[[int], None] = lambda value: ctypes.set_last_error(value),
    mapping_name: str,
    server_mutex_name: str,
    request_mutex_name: str,
) -> None:
    """Refuse to proceed if any TTD3D bridge mutex or shared memory mapping already exists."""
    set_last_error(0)
    server_mutex = kernel32.CreateMutexW(None, False, server_mutex_name)
    last_err = get_last_error()
    if not server_mutex:
        raise RailLoopSafetyError(
            f"Failed to probe server mutex {server_mutex_name!r} (Win32 error {last_err})"
        )
    try:
        if last_err == ERROR_ALREADY_EXISTS:
            raise RailLoopSafetyError(
                f"Existing bridge server mutex {server_mutex_name!r} detected; "
                "refusing to write into an existing or unowned bridge session"
            )
    finally:
        kernel32.CloseHandle(server_mutex)

    set_last_error(0)
    existing_mapping = kernel32.OpenFileMappingW(FILE_MAP_READ, False, mapping_name)
    mapping_error = get_last_error()
    if existing_mapping:
        kernel32.CloseHandle(existing_mapping)
        raise RailLoopSafetyError(
            f"Existing shared memory mapping {mapping_name!r} detected; "
            "refusing to write into an existing or unowned mapping"
        )

    if mapping_error != ERROR_FILE_NOT_FOUND:
        raise RailLoopSafetyError(f"Cannot establish mapping absence (Win32 error {mapping_error})")

    set_last_error(0)
    existing_req_mutex = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    request_error = get_last_error()
    if existing_req_mutex:
        kernel32.CloseHandle(existing_req_mutex)
        raise RailLoopSafetyError(
            f"Existing request mutex {request_mutex_name!r} detected; "
            "refusing to share an existing or unowned bridge session"
        )
    if request_error != ERROR_FILE_NOT_FOUND:
        raise RailLoopSafetyError(f"Cannot establish request mutex absence (Win32 error {request_error})")


def validate_bridge_header(
    state: Any,
    *,
    expected_magic: int = EXPECTED_MAGIC,
    expected_version: int = EXPECTED_VERSION,
) -> int:
    """Validate bridge ABI header and return the initial nonzero server_epoch."""
    if int(state.magic) != expected_magic:
        raise BridgeResponseError(
            f"Bridge header magic mismatch: got 0x{int(state.magic):08X}, expected 0x{expected_magic:08X}"
        )
    if int(state.version) != expected_version:
        raise BridgeResponseError(
            f"Bridge header version mismatch: got {int(state.version)}, expected {expected_version}"
        )
    epoch = int(state.server_epoch)
    if epoch <= 0:
        raise BridgeResponseError(f"Bridge published invalid server_epoch={epoch}")
    if int(state.map_generation) <= 0:
        raise BridgeResponseError(
            f"Bridge published invalid map_generation={int(state.map_generation)}"
        )
    return epoch


class BridgeClient:
    """Validated request/response client over a verified shared-memory bridge."""

    def __init__(
        self,
        state: Any,
        kernel32: Any,
        mutex: Any,
        proc: Any,
        *,
        expected_epoch: int,
        expected_magic: int = EXPECTED_MAGIC,
        expected_version: int = EXPECTED_VERSION,
        timeout_s: float = 10.0,
        poll_interval_s: float = 0.005,
        clock: Callable[[], float] = time.monotonic,
        sleep: Callable[[float], None] = time.sleep,
    ) -> None:
        self.state = state
        self.kernel32 = kernel32
        self.mutex = mutex
        self.proc = proc
        self.expected_epoch = expected_epoch
        self.expected_magic = expected_magic
        self.expected_version = expected_version
        self.timeout_s = timeout_s
        self.poll_interval_s = poll_interval_s
        self.clock = clock
        self.sleep = sleep
        self.seq = max(int(state.request_sequence), int(state.response_sequence))

    def _check_header_invariant(self, context: str) -> None:
        if int(self.state.magic) != self.expected_magic:
            raise BridgeResponseError(
                f"{context}: bridge magic changed to 0x{int(self.state.magic):08X}"
            )
        if int(self.state.version) != self.expected_version:
            raise BridgeResponseError(
                f"{context}: bridge version changed to {int(self.state.version)}"
            )
        if int(self.state.server_epoch) != self.expected_epoch:
            raise ProtocolOwnershipError(
                f"{context}: bridge server_epoch changed from {self.expected_epoch} "
                f"to {int(self.state.server_epoch)}; refusing to touch replaced mapping"
            )

    def request(
        self,
        kind: int,
        *,
        expected_status: int,
        arg: int = 0,
        x: int = 0,
        y: int = 0,
        w: int = 0,
        h: int = 0,
        station_id: int = 0xFFFFFFFF,
        timeout_s: float | None = None,
    ) -> tuple[int, int, int]:
        if self.proc.poll() is not None:
            raise BridgeResponseError(
                f"OpenTTD exited before request kind={kind} (returncode={self.proc.returncode})"
            )

        wait_result = self.kernel32.WaitForSingleObject(self.mutex, 1000)
        if wait_result == WAIT_ABANDONED:
            self.kernel32.ReleaseMutex(self.mutex)
            raise RailLoopSafetyError(
                f"Request mutex was abandoned before kind={kind}; refusing to mutate unowned state"
            )
        if wait_result != WAIT_OBJECT_0:
            raise TimeoutError(
                f"Failed to acquire request mutex for kind={kind} (wait_result={wait_result})"
            )

        try:
            self._check_header_invariant(f"pre-request kind={kind}")
            self.seq += 1
            seq = self.seq
            self.state.request_kind = kind
            self.state.request_argument = arg
            self.state.request_x = x
            self.state.request_y = y
            self.state.request_width = w
            self.state.request_height = h
            self.state.request_station_id = station_id
            self.state.request_expected_map_generation = self.state.map_generation
            self.state.request_sequence = seq

            deadline = self.clock() + (self.timeout_s if timeout_s is None else timeout_s)
            while int(self.state.response_sequence) != seq:
                if self.proc.poll() is not None:
                    raise BridgeResponseError(
                        f"OpenTTD exited while awaiting response for kind={kind} seq={seq} "
                        f"(returncode={self.proc.returncode})"
                    )
                if self.clock() >= deadline:
                    raise TimeoutError(f"Request kind={kind} seq={seq} timed out")
                self.sleep(self.poll_interval_s)

            self._check_header_invariant(f"post-response kind={kind} seq={seq}")
            actual_status = int(self.state.status)
            if actual_status != expected_status:
                raise BridgeResponseError(
                    f"Request kind={kind} seq={seq} returned unexpected status {actual_status}, "
                    f"expected {expected_status} (result={int(self.state.command_result)}, "
                    f"err={int(self.state.command_error)})"
                )
            return (
                int(self.state.command_result),
                int(self.state.command_error),
                int(self.state.command_cost),
            )
        finally:
            self.kernel32.ReleaseMutex(self.mutex)

    def command(
        self,
        kind: int,
        label: str,
        *,
        arg: int = 0,
        x: int = 0,
        y: int = 0,
        w: int = 0,
        h: int = 0,
        station_id: int = 0xFFFFFFFF,
        expect_success: bool = True,
    ) -> tuple[int, int, int]:
        res, err, cost = self.request(
            kind,
            expected_status=STATUS_COMMAND_COMPLETE,
            arg=arg,
            x=x,
            y=y,
            w=w,
            h=h,
            station_id=station_id,
        )
        if expect_success:
            if res != 1:
                raise BridgeResponseError(f"{label} failed: result={res}, error={err}")
        else:
            if res != 0 or err == 0:
                raise BridgeResponseError(
                    f"{label} unexpectedly succeeded or lacked error code: result={res}, error={err}"
                )
        return res, err, cost

    def confirmed_quit_and_wait(self, *, exit_timeout_s: float = 10.0) -> None:
        self.command(REQ_CONFIRMED_QUIT, "ConfirmedQuit", arg=0, expect_success=True)
        try:
            returncode = self.proc.wait(timeout=exit_timeout_s)
        except subprocess.TimeoutExpired as exc:
            raise BridgeResponseError(
                f"OpenTTD did not exit within {exit_timeout_s}s after ConfirmedQuit"
            ) from exc
        if returncode != 0:
            raise BridgeResponseError(
                f"OpenTTD exited with non-zero return code {returncode} after ConfirmedQuit"
            )


def check_station_orders(state: Any, train_id: int, stops: tuple[int, int]) -> None:
    """Require both station destinations in order, without relying on fleet row order."""
    if state.vehicle_orders_truncated or stops[0] == stops[1]:
        raise BridgeResponseError("Incomplete orders or duplicate station IDs")
    actual = sorted((int(o.order_index), int(o.order_type), int(o.destination))
                    for o in state.vehicle_orders[:state.vehicle_order_count]
                    if int(o.vehicle_id) == train_id)
    expected = [(i, 1, stop) for i, stop in enumerate(stops)]  # OT_GOTO_STATION
    if actual != expected:
        raise BridgeResponseError(f"Train {train_id} station orders {actual}, expected {expected}")


def execute_rail_loop(
    client: BridgeClient,
    *,
    private_save: pathlib.Path,
    quickload_timeout_s: float = 10.0,
    service_timeout_s: float = 60.0,
    exit_timeout_s: float = 10.0,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> None:
    """Execute the 6-stage Gate 2 rail loop with explicit validation and zero asserts."""
    state = client.state

    # 1. Snapshot & borrow
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_valid) != 1:
        raise BridgeResponseError(
            f"Expected valid local company after RegionSnapshot, got company_valid={int(state.company_valid)}"
        )
    cash0, loan0 = int(state.company_money), int(state.company_loan)
    client.command(REQ_INCREASE_LOAN, "IncreaseLoan", arg=0)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_loan) <= loan0 or int(state.company_money) <= cash0:
        raise BridgeResponseError(
            f"IncreaseLoan did not increase loan/cash: loan {loan0}->{int(state.company_loan)}, "
            f"cash {cash0}->{int(state.company_money)}"
        )
    log(
        f"PASS: IncreaseLoan loan {loan0}->{int(state.company_loan)}, "
        f"cash {cash0}->{int(state.company_money)}"
    )

    # Seed 13129393, 128x128 temperate. Both platforms border passenger-producing houses.
    ox, oy = 91, 107
    client.command(REQ_BUILD_RAIL_LINE, "BuildRailLine", arg=0, x=ox + 1, y=oy, w=ox + 3, h=oy)
    # DiagDirection::SW (2) exits toward increasing X, onto our track.
    client.command(REQ_BUILD_RAIL_DEPOT, "BuildRailDepot", arg=2, x=ox, y=oy)
    client.command(REQ_BUILD_SIGNAL, "BuildSignal", arg=0, x=ox + 2, y=oy)
    # Station from (ox+4, oy) to (ox+5, oy), axis=0 (X-axis), tracks=1 -> arg = (1 << 1) | 0 = 2
    client.command(
        REQ_BUILD_RAIL_STATION,
        "BuildRailStation",
        arg=2,
        x=ox + 4,
        y=oy,
        w=ox + 5,
        h=oy,
    )
    # Extend the X-axis line through the first platform to a second terminus.
    client.command(REQ_BUILD_RAIL_LINE, "ExtendRailLine", arg=0, x=ox + 6, y=oy, w=ox + 9, h=oy)
    client.command(REQ_BUILD_RAIL_STATION, "BuildSecondStation", arg=2, x=ox + 10, y=oy,
                   w=ox + 11, h=oy)
    client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)

    def station_at(x: int) -> int:
        matches = [int(e.id) for e in state.entities[:state.entity_count]
                   if e.kind == 1 and e.cargo_acceptance_mask & 1 and (int(e.tile_x), int(e.tile_y)) == (x, oy)]
        if len(matches) != 1:
            raise BridgeResponseError(f"Expected one passenger-accepting station at ({x}, {oy}), found {matches}")
        return matches[0]

    stops = (station_at(ox + 4), station_at(ox + 10))
    if stops[0] == stops[1]:
        raise BridgeResponseError("Two separate station IDs required")
    log(f"PASS: Depot=({ox},{oy}), signal=({ox + 2},{oy}), stations={stops}")

    # 2b. Joined-station expansion check on first station (adjacent platform)
    join_y = None
    for candidate_y in (oy - 1, oy + 1):
        res, _, _ = client.request(
            REQ_QUERY_RAIL_STATION_JOIN_CANDIDATES,
            expected_status=STATUS_RAIL_STATION_JOIN_CANDIDATES_READY,
            arg=2 | REQUEST_FLAG_JOIN_ADJACENT,
            x=ox + 4,
            y=candidate_y,
            w=ox + 5,
            h=candidate_y,
        )
        candidate_ids = [
            int(state.entities[i].id)
            for i in range(int(state.entity_count))
            if int(state.entities[i].kind) == 1
        ]
        if res == 1 and stops[0] in candidate_ids:
            join_y = candidate_y
            break
    if join_y is None:
        raise BridgeResponseError(
            f"QueryRailStationJoinCandidates did not return station {stops[0]} adjacent to ({ox + 4}, {oy})"
        )
    client.command(
        REQ_BUILD_RAIL_STATION,
        "JoinExpandRailStation",
        arg=2 | REQUEST_FLAG_JOIN_ADJACENT,
        x=ox + 4,
        y=join_y,
        w=ox + 5,
        h=join_y,
        station_id=stops[0],
    )
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    joined_tile = next(
        (
            state.tiles[i]
            for i in range(int(state.tile_count))
            if int(state.tiles[i].x) == ox + 4 and int(state.tiles[i].y) == join_y
        ),
        None,
    )
    if joined_tile is None or int(joined_tile.entity_id) != stops[0]:
        raise BridgeResponseError(
            f"Joined station expansion at ({ox + 4}, {join_y}) did not attach to station {stops[0]}"
        )
    log(f"PASS: Joined-station expansion attached ({ox + 4},{join_y})..({ox + 5},{join_y}) to station {stops[0]}")

    # 3. Rejected build preserves cash
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    cash_before_fail = int(state.company_money)
    _, err, _ = client.command(
        REQ_BUILD_SINGLE_RAIL,
        "RejectedBuildSingleRail",
        arg=0,
        x=ox + 4,
        y=oy,
        expect_success=False,
    )
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_money) != cash_before_fail:
        raise BridgeResponseError(
            f"Rejected rail build drifted cash: {cash_before_fail} -> {int(state.company_money)}"
        )
    log(f"PASS: Rejected invalid rail build (err={err}) with zero cash drift")

    # 4. Buy train, insert station order, start train
    client.command(REQ_BUY_TRAIN, "BuyTrain", arg=0, x=ox, y=oy)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    trains = [
        state.vehicles[i]
        for i in range(int(state.vehicle_count))
        if int(state.vehicles[i].vehicle_type) == 0
    ]
    if not trains:
        raise BridgeResponseError("BuyTrain succeeded but FleetSnapshot reported zero trains")
    train_id = int(trains[-1].id)
    coach = next((e for e in state.engines[:state.engine_count]
                  if e.vehicle_type == 0 and e.flags & 1 and e.cargo_type == 0 and e.capacity), None)
    if coach is None:
        raise BridgeResponseError("No passenger coach available")
    client.command(REQ_BUY_TRAIN, "Passenger coach", arg=coach.id, x=ox, y=oy)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    wagon = next((v for v in state.vehicles[:state.vehicle_count]
                  if v.vehicle_type == 0 and v.role_flags & 8 and v.owner == state.local_company
                  and v.cargo_type == 0 and v.cargo_capacity), None)
    expected_passengers = int(coach.capacity)
    wagon_id = None
    if expected_passengers <= 0:
        raise BridgeResponseError(f"Passenger coach has invalid capacity {expected_passengers}")
    if wagon is None:
        # The bridge auto-couples a wagon bought in a depot onto the newest stopped
        # train (stock CcBuildWagon behaviour), so no free wagon must remain.
        coupled = next((v for v in state.vehicles[:state.vehicle_count]
                        if v.vehicle_type == 0 and int(v.id) != train_id
                        and int(v.consist_head_id) == train_id and int(v.cargo_type) == 0
                        and int(v.cargo_capacity) == expected_passengers), None)
        if coupled is None:
            raise BridgeResponseError("Bought passenger coach neither free nor coupled to the train")
        wagon_id = int(coupled.id)
        log(f"INFO: passenger coach {wagon_id} auto-coupled by bridge (no stranded free wagon)")
    else:
        wagon_id = int(wagon.id)
        if int(wagon.cargo_capacity) != expected_passengers:
            raise BridgeResponseError(
                f"Passenger coach capacity mismatch: wagon={int(wagon.cargo_capacity)}, engine={expected_passengers}"
            )
        client.command(33, "Attach coach", arg=1, x=wagon_id, y=train_id)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    detail = next((d for d in state.vehicle_details[:state.vehicle_detail_count] if int(d.id) == train_id), None)
    if detail is None or int(detail.cargo_capacity_by_type[0]) != expected_passengers:
        actual_cap = None if detail is None else int(detail.cargo_capacity_by_type[0])
        raise BridgeResponseError(
            f"Train {train_id} exact passenger capacity {actual_cap}, expected {expected_passengers}"
        )
    log(f"PASS: attached coach {wagon_id} train={train_id} exact_passengers={expected_passengers}")

    # 4b. Native refit check (Passengers -> alternate cargo -> Passengers)
    client.request(REQ_LIST_REFIT_OPTIONS, expected_status=STATUS_REFIT_OPTIONS_READY, x=train_id)
    if int(state.refit_options_vehicle_id) != train_id or int(state.refit_option_count) < 2:
        raise BridgeResponseError(
            f"ListRefitOptions for train {train_id} returned count={int(state.refit_option_count)}"
        )
    alt_refit = next(
        (
            state.refit_options[i]
            for i in range(int(state.refit_option_count))
            if int(state.refit_options[i].cargo_type) != 0 and int(state.refit_options[i].capacity) > 0
        ),
        None,
    )
    if alt_refit is None:
        raise BridgeResponseError(f"Train {train_id} has no non-passenger refit option")
    alt_cargo = int(alt_refit.cargo_type)
    alt_subtype = int(alt_refit.subtype)
    client.command(REQ_REFIT_VEHICLE, "RefitTrainAlt", arg=alt_subtype, x=train_id, y=alt_cargo)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    refitted_wagon = None if wagon_id is None else next((v for v in state.vehicles[:state.vehicle_count] if int(v.id) == wagon_id), None)
    refitted_detail = next((d for d in state.vehicle_details[:state.vehicle_detail_count] if int(d.id) == train_id), None)
    if (
        (wagon_id is not None and (refitted_wagon is None or int(refitted_wagon.cargo_type) != alt_cargo))
        or refitted_detail is None
        or int(refitted_detail.cargo_capacity_by_type[0]) != 0
        or int(refitted_detail.cargo_capacity_by_type[alt_cargo]) <= 0
    ):
        raise BridgeResponseError(
            f"RefitTrainAlt to cargo {alt_cargo} did not update consist cargo/capacity"
        )
    client.command(REQ_REFIT_VEHICLE, "RefitTrainPassengers", arg=0, x=train_id, y=0)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    restored_wagon = None if wagon_id is None else next((v for v in state.vehicles[:state.vehicle_count] if int(v.id) == wagon_id), None)
    restored_detail = next((d for d in state.vehicle_details[:state.vehicle_detail_count] if int(d.id) == train_id), None)
    if (
        (wagon_id is not None and (restored_wagon is None or int(restored_wagon.cargo_type) != 0))
        or restored_detail is None
        or int(restored_detail.cargo_capacity_by_type[0]) != expected_passengers
    ):
        raise BridgeResponseError(
            f"RefitTrainPassengers did not restore exact passenger capacity {expected_passengers}"
        )
    log(f"PASS: Train {train_id} refitted 0->{alt_cargo}->0 with exact_passengers={expected_passengers}")
    for index, destination in enumerate(stops):
        client.command(REQ_INSERT_STATION_ORDER, "InsertStationOrder", arg=index, x=train_id, y=destination)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    check_station_orders(state, train_id, stops)
    log(f"PASS: Bought train {train_id}, confirmed orders {stops}")

    # 5. QuickSave -> mutate track -> QuickLoad -> verify restoration
    if private_save.exists():
        raise RailLoopSafetyError(f"Private quick save already exists: {private_save}")
    client.command(REQ_QUICK_SAVE, "QuickSave", arg=0)
    if not private_save.is_file() or private_save.is_symlink():
        raise RailLoopSafetyError(f"Fresh private quick save missing: {private_save}")
    saved_gen = int(state.map_generation)
    client.command(REQ_REMOVE_SINGLE_RAIL, "RemoveSingleRail", arg=0, x=ox + 1, y=oy)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    removed = [state.tiles[i] for i in range(int(state.tile_count))
               if (state.tiles[i].x, state.tiles[i].y) == (ox + 1, oy)]
    if len(removed) != 1 or int(removed[0].rail_track_bits) != 0:
        raise BridgeResponseError("Expected a removed rail tile before QuickLoad")
    if client.proc.poll() is not None or not private_save.is_file() or private_save.is_symlink():
        raise RailLoopSafetyError("Child exited or private quick save disappeared before QuickLoad")
    client.command(REQ_QUICK_LOAD, "QuickLoad", arg=0)
    gen_deadline = clock() + quickload_timeout_s
    while int(state.map_generation) == saved_gen and clock() < gen_deadline:
        if client.proc.poll() is not None:
            raise BridgeResponseError(
                f"OpenTTD exited during QuickLoad reload (returncode={client.proc.returncode})"
            )
        sleep(0.05)
    if int(state.map_generation) <= saved_gen:
        raise BridgeResponseError(
            f"QuickLoad did not advance map_generation: saved={saved_gen}, current={int(state.map_generation)}"
        )
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    restored = None
    for i in range(int(state.tile_count)):
        tile = state.tiles[i]
        if int(tile.x) == ox + 1 and int(tile.y) == oy:
            restored = tile
            break
    if restored is None:
        raise BridgeResponseError(
            f"Post-QuickLoad snapshot missing rail tile ({ox + 1}, {oy})"
        )
    if int(restored.rail_track_bits) == 0:
        raise BridgeResponseError(
            f"QuickLoad did not restore rail_track_bits at ({ox + 1}, {oy})"
        )
    post_joined_tile = next(
        (
            state.tiles[i]
            for i in range(int(state.tile_count))
            if int(state.tiles[i].x) == ox + 4 and int(state.tiles[i].y) == join_y
        ),
        None,
    )
    if post_joined_tile is None or int(post_joined_tile.entity_id) != stops[0]:
        raise BridgeResponseError(
            f"Post-QuickLoad joined station tile ({ox + 4}, {join_y}) lost station {stops[0]}"
        )
    log(
        f"PASS: QuickSave/QuickLoad restored rail tile ({ox + 1},{oy}) and joined station ({ox + 4},{join_y}) "
        f"across map_generation {saved_gen}->{int(state.map_generation)}"
    )

    # 6. Check orders, observe service and confirm clean exit
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    if not any(int(state.vehicles[i].vehicle_type) == 0 and int(state.vehicles[i].id) == train_id
               for i in range(int(state.vehicle_count))):
        raise BridgeResponseError("Purchased train absent after QuickLoad")
    check_station_orders(state, train_id, stops)
    if not any(
        v.id == wagon_id
        and v.consist_head_id == train_id
        and v.cargo_type == 0
        and int(v.cargo_capacity) == expected_passengers
        for v in state.vehicles[:state.vehicle_count]
    ):
        raise BridgeResponseError("Passenger coach missing or capacity drifted from restored train")
    post_load_detail = next(
        (d for d in state.vehicle_details[:state.vehicle_detail_count] if int(d.id) == train_id),
        None,
    )
    if post_load_detail is None or int(post_load_detail.cargo_capacity_by_type[0]) != expected_passengers:
        raise BridgeResponseError(
            f"Post-QuickLoad train {train_id} lost exact passenger capacity {expected_passengers}"
        )
    # Keep the train in the depot during the track-removal check.
    client.command(REQ_START_STOP_VEHICLE, "StartStopVehicle", arg=0, x=train_id, y=0)
    log(f"PASS: Restored train {train_id} with orders {stops}, then started it")
    # OpenTTD positions use 16 units per tile. Loading on the two platforms
    # proves actual stops rather than a train merely passing a station tile.
    def revenue() -> int:
        # ExpensesType::TrainRevenue is negative in yearly_expenses.
        if not 1 <= state.finance_year_count <= 3 or not state.company_valid:
            raise BridgeResponseError("Missing native finance history")
        return -sum(year.category_amounts[7] for year in state.finance_years[:state.finance_year_count])
    start = clock()
    initial = revenue()
    log(f"Initial revenue {initial}")
    visits = []
    previous = None
    client.command(REQ_FAST_FORWARD, "EnableFastForward", arg=1)
    try:
        while (len(visits) < 2 or revenue() <= initial) and clock() - start < service_timeout_s:
            client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
            train = next((v for v in state.vehicles[:state.vehicle_count] if v.id == train_id), None)
            detail = next((d for d in state.vehicle_details[:state.vehicle_detail_count] if d.id == train_id), None)
            if train is None or detail is None:
                raise BridgeResponseError("Missing train in service snapshot")
            position = (train.x // 16, train.y // 16, detail.current_order_type)
            if position != previous:
                log(f"Train {train_id}: tile={position[:2]} order_type={position[2]}")
                previous = position
            platform = ox + (4 if not visits else 10)
            if len(visits) < 2 and position[1] == oy and platform <= position[0] <= platform + 1 and position[2] == 3:
                visits.append(stops[len(visits)])
            sleep(0.01)
    finally:
        client.command(REQ_FAST_FORWARD, "DisableFastForward", arg=0)
    if len(visits) == 2 and revenue() <= initial:
        raise BridgeResponseError("No native train revenue earned")
    if tuple(visits) != stops:
        raise BridgeResponseError(f"Expected loading at {stops}, saw {visits}. Last state {previous}")
    log(f"PASS: Train {train_id} entered native loading state at both stations {visits}")

    log(f"PASS: Native train revenue increased by {revenue() - initial}")
    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    log("PASS: Rail command smoke completed and exited cleanly")


def _load_shared_state_type() -> type:
    """Lazy-load SharedState from ttd3d_bridge_smoke only when mapping live shared memory."""
    tools_dir = str(pathlib.Path(__file__).resolve().parent)
    added = False
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
        added = True
    try:
        import ttd3d_bridge_smoke as bs  # noqa: PLC0415

        return bs.SharedState
    finally:
        if added and tools_dir in sys.path:
            sys.path.remove(tools_dir)


def _build_rail_refit_grf() -> bytes:
    """Metadata-only GRF v8 enabling passenger/mail refit on stock coach ID 27 (no custom graphics)."""
    grf_info = b"\x08\x08T3RRTTD3D rail refit fixture\0Metadata-only passenger coach refit\0"
    # Action 0, Feature 0x00 (Train), 1 prop, 1 engine, ID 27 (0x1B), prop 0x1D refit_mask = 0x05 (Pass|Mail)
    coach_refit = b"\x00\x00\x01\x01\x1b\x1d" + struct.pack("<I", 0x00000005)
    data = struct.pack("<IBI", 4, 0xFF, 2)
    for payload in (grf_info, coach_refit):
        data += struct.pack("<IB", len(payload), 0xFF) + payload
    data += struct.pack("<I", 0)
    return b"\0\0GRF\x82\r\n\x1a\n" + struct.pack("<IB", len(data) + 1, 0) + data + struct.pack("<I", 0)


def run_live_rail_loop(
    exe_arg: str | pathlib.Path,
    *,
    expected_exe: pathlib.Path = FIXED_OPENTTD_EXE,
    require_exe_exists: bool = True,
    kernel32: Any | None = None,
    get_last_error: Callable[[], int] = lambda: ctypes.get_last_error(),
    set_last_error: Callable[[int], None] = lambda value: ctypes.set_last_error(value),
    popen_factory: Callable[..., Any] | None = None,
    view_to_state: Callable[[Any], Any] | None = None,
    token_factory: Callable[[], str] | None = None,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> int:
    """Run the rail loop only if executable, protocol safety, and ownership preconditions hold."""
    exe = validate_executable_path(
        exe_arg, expected_exe=expected_exe, require_exists=require_exe_exists
    )
    if popen_factory is None:
        popen_factory = subprocess.Popen
    if kernel32 is None:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _configure_kernel32(kernel32)
    token = secrets.token_hex(16) if token_factory is None else token_factory()
    mapping_name, request_mutex_name, server_mutex_name = private_names(token)
    probe_no_existing_bridge(kernel32, get_last_error=get_last_error, set_last_error=set_last_error,
                             mapping_name=mapping_name, request_mutex_name=request_mutex_name,
                             server_mutex_name=server_mutex_name)

    with tempfile.TemporaryDirectory(prefix="ttd3d_rail_loop_") as tmp:
        tmp_path = pathlib.Path(tmp).resolve()
        cfg = tmp_path / f"ttd3d-{token}.cfg"
        private_save = tmp_path / "save" / "ttd3d_quick.sav"
        refit_grf = tmp_path / "newgrf" / "ttd3d_rail_refit.grf"
        refit_grf.parent.mkdir(parents=True, exist_ok=True)
        refit_grf.write_bytes(_build_rail_refit_grf())
        cfg.write_text(
            "[difficulty]\nnumber_towns = 3\nterrain_type = 0\nquantity_sea_lakes = 0\n"
            "[game_creation]\nmap_x = 7\nmap_y = 7\n"
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
            "\n[gui]\nautosave = off\nautosave_on_exit = false\n"
            f"\n[newgrf]\n{refit_grf.name} =\n",
            encoding="utf-8",
        )
        stdout = (tmp_path / "stdout.log").open("wb")
        stderr = (tmp_path / "stderr.log").open("wb")
        proc = None
        mapping = None
        view = None
        mutex = None
        try:
            proc = popen_factory(
                [str(exe), "-d", "3", "-x", "-c", str(cfg), "-g", "-G", str(13129393)],
                cwd=str(exe.parent),
                env={**os.environ, "TTD3D_BRIDGE_INSTANCE": token},
                stdout=stdout,
                stderr=stderr,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            deadline = clock() + 30.0
            while mapping is None and clock() < deadline:
                if proc.poll() is not None:
                    raise BridgeResponseError(f"OpenTTD exited early: {proc.returncode}")
                mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, mapping_name)
                if not mapping:
                    mapping = None
                    sleep(0.1)
            if mapping is None:
                raise TimeoutError("Timed out waiting for shared memory mapping")

            mutex = kernel32.OpenMutexW(SYNCHRONIZE | 0x0001, False, request_mutex_name)  # MUTEX_MODIFY_STATE
            if not mutex:
                raise RailLoopSafetyError(f"Failed to open request mutex {request_mutex_name!r}")

            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise RailLoopSafetyError(f"Failed to map view of {mapping_name!r}")

            if view_to_state is None:
                shared_state_cls = _load_shared_state_type()
                state = ctypes.cast(view, ctypes.POINTER(shared_state_cls)).contents
            else:
                state = view_to_state(view)

            hdr_deadline = clock() + 5.0
            while (
                int(state.magic) != EXPECTED_MAGIC or int(state.version) != EXPECTED_VERSION
            ) and clock() < hdr_deadline:
                if proc.poll() is not None:
                    raise BridgeResponseError(
                        f"OpenTTD exited during header init: {proc.returncode}"
                    )
                sleep(0.01)

            epoch = validate_bridge_header(state)
            client = BridgeClient(
                state,
                kernel32,
                mutex,
                proc,
                expected_epoch=epoch,
                clock=clock,
                sleep=sleep,
            )
            execute_rail_loop(client, private_save=private_save, clock=clock, sleep=sleep, log=log)
            return 0
        finally:
            if view:
                kernel32.UnmapViewOfFile(view)
            if mutex:
                kernel32.CloseHandle(mutex)
            if mapping:
                kernel32.CloseHandle(mapping)
            if proc is not None and proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
            stdout.close()
            stderr.close()


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("Usage: test_playable_rail_loop.py <openttd_exe>", file=sys.stderr)
        return 2
    try:
        return run_live_rail_loop(args[0])
    except ProtocolOwnershipError as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    except (RailLoopError, FileNotFoundError, TimeoutError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
