"""Lane C service-acceptance regression harness for native bridge depot, purchase, refit, and order semantics.

Covers:
  1. Depot placement across all 5 modes (rail, road, tram, ship X/Y axes, aircraft hangar)
     and all 4 entrance directions (DiagDirection NE/SE/SW/NW), plus invalid-placement zero cash drift.
  2. Vehicle purchase compatibility & refit error paths (bus in tram depot, tram in road depot,
     train/ship/aircraft on non-depot tiles, invalid refit cargo, zero cash drift).
  3. Order insertion failure & recovery paths (incompatible station type rejection + valid retry,
     out-of-range order index rejection + valid retry, rapid consecutive inserts without intermediate
     FleetSnapshot, truncated order snapshot detection, and QuickSave/QuickLoad persistence).
"""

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
_DEFAULT_MAPPING_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1"
_DEFAULT_REQUEST_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1.RequestMutex"
_DEFAULT_SERVER_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1.ServerMutex"
EXPECTED_MAGIC = 0x33445454  # "TTD3"
_DEFAULT_VERSION = 170


def _load_protocol_constants() -> tuple[str, str, str, int]:
    override = os.environ.get("TTD3D_BRIDGE_PROTOCOL_HEADER")
    header = (
        pathlib.Path(override)
        if override
        else pathlib.Path(__file__).resolve().parents[1] / "src" / "ttd3d_bridge_protocol.h"
    )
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
REQ_BUILD_SINGLE_ROAD = 4
REQ_BUILD_RAIL_STATION = 10
REQ_QUICK_SAVE = 14
REQ_QUICK_LOAD = 15
REQ_INCREASE_LOAN = 20
REQ_BUILD_RAIL_DEPOT = 22
REQ_BUY_TRAIN = 23
REQ_INSERT_STATION_ORDER = 24
REQ_BUILD_ROAD_DEPOT = 28
REQ_BUY_ROAD_VEHICLE = 29
REQ_BUILD_ROAD_STOP = 30
REQ_FLEET_SNAPSHOT = 32
REQ_BUILD_SHIP_DEPOT = 41
REQ_BUY_SHIP = 42
REQ_REFIT_VEHICLE = 44
REQ_LIST_REFIT_OPTIONS = 45
REQ_LIST_ENTITIES = 46
REQ_BUILD_AIRPORT = 47
REQ_BUY_AIRCRAFT = 48
REQ_CLEAR_AREA = 55
REQ_BUILD_CANAL_LINE = 70
REQ_CONFIRMED_QUIT = 131

# Bridge Status values (src/ttd3d_bridge_protocol.h).
STATUS_READY = 1
STATUS_COMMAND_COMPLETE = 4
STATUS_FLEET_READY = 6
STATUS_REFIT_OPTIONS_READY = 8
STATUS_ENTITY_DIRECTORY_READY = 9

ROAD_STOP_DRIVE_THROUGH_BIT = 1 << 3


class RegressionError(RuntimeError):
    """Base error for service-acceptance regression failures."""


class RegressionSafetyError(RegressionError):
    """Raised when a safety precondition fails before or during bridge access."""


class ProtocolOwnershipError(RegressionSafetyError):
    """Raised when the bridge protocol cannot prove exclusive ownership."""


class BridgeResponseError(RegressionError):
    """Raised when a bridge response or semantic invariant fails."""


def private_names(token: str) -> tuple[str, str, str]:
    if not isinstance(token, str) or re.fullmatch(r"[0-9a-f]{32}", token) is None:
        raise RegressionSafetyError(
            "Instance token must be exactly 32 lowercase hexadecimal characters"
        )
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
        raise RegressionSafetyError("Executable path must be a non-empty path")
    raw_path = pathlib.Path(exe_arg)
    if not raw_path.is_absolute():
        raise RegressionSafetyError(
            f"Refusing relative executable path {str(exe_arg)!r}; required {expected_exe}"
        )
    if _norm_windows_path(raw_path) != _norm_windows_path(expected_exe):
        raise RegressionSafetyError(
            f"Refusing non-canonical openttd.exe path {str(exe_arg)!r}; required {expected_exe}"
        )
    if _norm_windows_path(raw_path.resolve(strict=False)) != _norm_windows_path(
        expected_exe.resolve(strict=False)
    ):
        raise RegressionSafetyError(
            f"Refusing redirected executable path {str(exe_arg)!r}; required {expected_exe}"
        )
    if require_exists:
        if raw_path.is_symlink():
            raise RegressionSafetyError(f"Refusing symlink executable: {raw_path}")
        if not raw_path.is_file():
            raise FileNotFoundError(f"openttd.exe not found: {raw_path}")
    return expected_exe


def _configure_kernel32(kernel32: Any) -> None:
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
    set_last_error(0)
    server_mutex = kernel32.CreateMutexW(None, False, server_mutex_name)
    last_err = get_last_error()
    if not server_mutex:
        raise RegressionSafetyError(f"Failed to probe server mutex {server_mutex_name!r}")
    try:
        if last_err == ERROR_ALREADY_EXISTS:
            raise RegressionSafetyError(
                f"Existing bridge server mutex {server_mutex_name!r} detected"
            )
    finally:
        kernel32.CloseHandle(server_mutex)

    set_last_error(0)
    existing_mapping = kernel32.OpenFileMappingW(FILE_MAP_READ, False, mapping_name)
    mapping_error = get_last_error()
    if existing_mapping:
        kernel32.CloseHandle(existing_mapping)
        raise RegressionSafetyError(f"Existing shared memory mapping {mapping_name!r} detected")
    if mapping_error != ERROR_FILE_NOT_FOUND:
        raise RegressionSafetyError(
            f"Cannot establish mapping absence (Win32 error {mapping_error})"
        )

    set_last_error(0)
    existing_req = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    req_error = get_last_error()
    if existing_req:
        kernel32.CloseHandle(existing_req)
        raise RegressionSafetyError(f"Existing request mutex {request_mutex_name!r} detected")
    if req_error != ERROR_FILE_NOT_FOUND:
        raise RegressionSafetyError(
            f"Cannot establish request mutex absence (Win32 error {req_error})"
        )


def validate_bridge_header(
    state: Any,
    *,
    expected_magic: int = EXPECTED_MAGIC,
    expected_version: int = EXPECTED_VERSION,
) -> int:
    if int(state.magic) != expected_magic:
        raise BridgeResponseError(f"Magic mismatch: 0x{int(state.magic):08X}")
    if int(state.version) != expected_version:
        raise BridgeResponseError(
            f"Version mismatch: got {int(state.version)}, expected {expected_version}"
        )
    epoch = int(state.server_epoch)
    if epoch <= 0 or int(state.map_generation) <= 0:
        raise BridgeResponseError(
            f"Invalid header epoch={epoch}, map_generation={int(state.map_generation)}"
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
            raise BridgeResponseError(f"{context}: bridge magic drifted")
        if int(self.state.version) != self.expected_version:
            raise BridgeResponseError(f"{context}: bridge version drifted")
        if int(self.state.server_epoch) != self.expected_epoch:
            raise ProtocolOwnershipError(f"{context}: server_epoch drifted")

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
    ) -> tuple[int, int, int]:
        if self.proc.poll() is not None:
            raise BridgeResponseError(f"OpenTTD exited before kind={kind}")
        wait_result = self.kernel32.WaitForSingleObject(self.mutex, 2000)
        if wait_result == WAIT_ABANDONED:
            self.kernel32.ReleaseMutex(self.mutex)
            raise RegressionSafetyError(f"Abandoned request mutex before kind={kind}")
        if wait_result != WAIT_OBJECT_0:
            raise TimeoutError(f"Failed to acquire request mutex for kind={kind}")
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
            deadline = self.clock() + self.timeout_s
            while int(self.state.response_sequence) != seq:
                if self.proc.poll() is not None:
                    raise BridgeResponseError(f"OpenTTD exited awaiting kind={kind} seq={seq}")
                if self.clock() >= deadline:
                    raise TimeoutError(f"Request kind={kind} seq={seq} timed out")
                self.sleep(self.poll_interval_s)
            self._check_header_invariant(f"post-response kind={kind} seq={seq}")
            if int(self.state.status) != expected_status:
                raise BridgeResponseError(
                    f"Request kind={kind} unexpected status {int(self.state.status)}, expected {expected_status}"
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
        expect_success: bool = True,
    ) -> tuple[int, int, int]:
        res, err, cost = self.request(
            kind, expected_status=STATUS_COMMAND_COMPLETE, arg=arg, x=x, y=y, w=w, h=h
        )
        if expect_success and res != 1:
            raise BridgeResponseError(f"{label} failed: result={res}, error={err}")
        if not expect_success and res != 0:
            raise BridgeResponseError(f"{label} unexpectedly succeeded: result={res}, error={err}")
        return res, err, cost

    def expect_rejected_zero_cash_drift(
        self,
        kind: int,
        label: str,
        *,
        arg: int = 0,
        x: int = 0,
        y: int = 0,
        w: int = 0,
        h: int = 0,
    ) -> int:
        self.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
        cash_before = int(self.state.company_money)
        _, err, _ = self.command(
            kind, label, arg=arg, x=x, y=y, w=w, h=h, expect_success=False
        )
        self.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
        if int(self.state.company_money) != cash_before:
            raise BridgeResponseError(
                f"{label} drifted cash on rejection: {cash_before} -> {int(self.state.company_money)}"
            )
        return err

    def confirmed_quit_and_wait(self, *, exit_timeout_s: float = 10.0) -> None:
        self.command(REQ_CONFIRMED_QUIT, "ConfirmedQuit", arg=0, expect_success=True)
        try:
            rc = self.proc.wait(timeout=exit_timeout_s)
        except subprocess.TimeoutExpired as exc:
            raise BridgeResponseError("OpenTTD did not exit after ConfirmedQuit") from exc
        if rc != 0:
            raise BridgeResponseError(f"OpenTTD exited with non-zero code {rc}")


def verify_orders_exact(state: Any, vehicle_id: int, expected_stops: tuple[int, ...]) -> None:
    """Require non-truncated order readback matching expected_stops in exact order."""
    if int(state.vehicle_orders_truncated) != 0:
        raise BridgeResponseError(
            f"Order snapshot truncated while verifying vehicle {vehicle_id} orders"
        )
    actual = sorted(
        (int(o.order_index), int(o.order_type), int(o.destination))
        for o in state.vehicle_orders[: int(state.vehicle_order_count)]
        if int(o.vehicle_id) == vehicle_id
    )
    expected = [(idx, 1, stop) for idx, stop in enumerate(expected_stops)]
    if actual != expected:
        raise BridgeResponseError(
            f"Vehicle {vehicle_id} orders {actual} != expected {expected}"
        )


def find_flat_clear_origin(tiles: Any, count: int, width: int = 12, height: int = 10) -> tuple[int, int]:
    by_xy = {(int(tiles[i].x), int(tiles[i].y)): tiles[i] for i in range(count)}
    for (x, y), t0 in sorted(by_xy.items()):
        if int(t0.tile_type) not in (0, 4) or int(t0.slope) != 0:
            continue
        h0 = int(t0.corner_north_height)
        ok = True
        for dy in range(height):
            for dx in range(width):
                t = by_xy.get((x + dx, y + dy))
                if (
                    t is None
                    or int(t.tile_type) not in (0, 4)
                    or int(t.slope) != 0
                    or int(t.corner_north_height) != h0
                ):
                    ok = False
                    break
            if not ok:
                break
        if ok:
            return x, y
    raise BridgeResponseError(f"Could not find a {width}x{height} flat clear/tree patch")


def verify_wagon_purchase_consists(client: BridgeClient, depot_x: int, depot_y: int) -> None:
    """Check native vehicle identities after each wagon and engine purchase."""
    state = client.state

    def snapshot() -> dict[int, tuple[int, int, int]]:
        client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
        if int(state.vehicles_truncated):
            raise BridgeResponseError("Wagon regression fleet snapshot is truncated")
        return {
            int(v.id): (int(v.role_flags), int(v.consist_head_id), int(v.next_vehicle_id))
            for v in state.vehicles[:int(state.vehicle_count)]
            if int(v.vehicle_type) == 0 and int(v.owner) == int(state.local_company)
        }

    def buy_one(engine_id: int, label: str, before: dict[int, tuple[int, int, int]], *, locomotive: bool = False) -> tuple[int, dict[int, tuple[int, int, int]]]:
        client.command(REQ_BUY_TRAIN, label, arg=engine_id, x=depot_x, y=depot_y)
        after = snapshot()
        new_ids = set(after) - set(before)
        candidates = {vehicle_id for vehicle_id in new_ids if after[vehicle_id][0] & 0x01} if locomotive else new_ids
        if len(candidates) != 1:
            raise BridgeResponseError(f"{label}: expected one {'front engine' if locomotive else 'wagon'}, got {sorted(candidates)} (new IDs {sorted(new_ids)})")
        return candidates.pop(), after

    before = snapshot()
    wagons = sorted((e for e in state.engines[:int(state.engine_count)]
                     if int(e.vehicle_type) == 0 and int(e.flags) & 1),
                    key=lambda e: (int(e.purchase_cost), int(e.id)))
    engines = sorted((e for e in state.engines[:int(state.engine_count)]
                      if int(e.vehicle_type) == 0 and not (int(e.flags) & 1)),
                     key=lambda e: (int(e.purchase_cost), int(e.id)))
    if not wagons or not engines:
        raise BridgeResponseError("Wagon regression requires a buildable wagon and engine")
    wagon_type, engine_type = int(wagons[0].id), int(engines[0].id)
    free_id, after_free = buy_one(wagon_type, "BuyFreeWagon", before)
    if not (after_free[free_id][0] & 0x08):
        raise BridgeResponseError(f"First wagon {free_id} was not free: {after_free[free_id]}")

    engine_id, after_engine = buy_one(engine_type, "BuyEngineAfterWagon", after_free, locomotive=True)
    # Stock BuildVehicle normalizes free wagons onto a newly bought engine.
    if after_engine[free_id][1] != engine_id:
        raise BridgeResponseError(f"Preexisting wagon {free_id} not normalized onto new engine {engine_id}: {after_engine[free_id]}")
    new_wagon, after_attached = buy_one(wagon_type, "BuyWagonWithOneEngine", after_engine)
    if (after_attached[new_wagon][0] & 0x08) or after_attached[new_wagon][1] != engine_id:
        raise BridgeResponseError(f"New wagon {new_wagon} not attached to sole engine {engine_id}: {after_attached[new_wagon]}")
    if after_attached[free_id][1] != engine_id:
        raise BridgeResponseError("Previously purchased wagon moved out of its original consist")

    second_engine, after_two = buy_one(engine_type, "BuySecondEngine", after_attached, locomotive=True)
    second_wagon, after_ambiguous = buy_one(wagon_type, "BuyWagonWithTwoEngines", after_two)
    if not (after_ambiguous[second_wagon][0] & 0x08):
        raise BridgeResponseError(f"Wagon {second_wagon} attached despite engines {engine_id} and {second_engine}")
    for wagon in (free_id, new_wagon):
        if after_ambiguous[wagon][1] != engine_id:
            raise BridgeResponseError(f"Existing wagon {wagon} changed consist after later purchases")


def execute_service_acceptance_regressions(
    client: BridgeClient,
    *,
    private_save: pathlib.Path,
    quickload_timeout_s: float = 10.0,
    exit_timeout_s: float = 10.0,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> dict[str, int]:
    """Execute all Lane C native depot, compatibility, refit, and order-failure regressions."""
    state = client.state
    counts = {"depot_checks": 0, "compat_rejections": 0, "order_checks": 0}

    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_valid) != 1:
        raise BridgeResponseError("Local company invalid after RegionSnapshot")
    client.command(REQ_INCREASE_LOAN, "IncreaseLoan", arg=0)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    ox, oy = find_flat_clear_origin(state.tiles, int(state.tile_count), width=12, height=10)

    # 1. Discover tram road type & engines
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    tram_rt = next(
        (
            int(rt.type)
            for rt in state.road_types[: int(state.road_type_count)]
            if (int(rt.flags) & 0x06) == 0x06
        ),
        None,
    )
    if tram_rt is None:
        raise BridgeResponseError("No available tram road type in FleetSnapshot")
    bus_engine = next(
        (
            e
            for e in state.engines[: int(state.engine_count)]
            if int(e.vehicle_type) == 1 and int(e.reserved[1]) == 0 and int(e.capacity) > 0
        ),
        None,
    )
    tram_engine = next(
        (
            e
            for e in state.engines[: int(state.engine_count)]
            if int(e.vehicle_type) == 1 and int(e.reserved[1]) == tram_rt and int(e.capacity) > 0
        ),
        None,
    )
    if bus_engine is None or tram_engine is None:
        raise BridgeResponseError("Missing buildable bus or tram engine for compatibility checks")

    # 2. Depot entrance direction coverage (all 4 DiagDirections for Rail, Road, Tram)
    for d in range(4):
        client.command(REQ_BUILD_RAIL_DEPOT, f"RailDepotDir{d}", arg=d, x=ox + d, y=oy)
        client.command(REQ_BUILD_ROAD_DEPOT, f"RoadDepotDir{d}", arg=d, x=ox + d, y=oy + 1)
        client.command(
            REQ_BUILD_ROAD_DEPOT,
            f"TramDepotDir{d}",
            arg=(tram_rt << 8) | d,
            x=ox + d,
            y=oy + 2,
        )
        counts["depot_checks"] += 3
    log("PASS: Placed Rail, Road, and Tram depots across all 4 entrance directions (NE/SE/SW/NW)")
    verify_wagon_purchase_consists(client, ox + 3, oy)
    log("PASS: Wagon purchases preserved vehicle identities and native depot coupling rules")

    # Ship depot: BOTH Axis::X (0) and Axis::Y (1) on canal tiles, plus invalid land rejection
    client.command(REQ_BUILD_CANAL_LINE, "CanalX", arg=0, x=ox + 5, y=oy, w=ox + 6, h=oy)
    client.command(REQ_BUILD_SHIP_DEPOT, "ShipDepotAxisX", arg=0, x=ox + 5, y=oy)
    client.command(REQ_BUILD_CANAL_LINE, "CanalY", arg=0, x=ox + 8, y=oy, w=ox + 8, h=oy + 1)
    client.command(REQ_BUILD_SHIP_DEPOT, "ShipDepotAxisY", arg=1, x=ox + 8, y=oy)
    counts["depot_checks"] += 2
    client.expect_rejected_zero_cash_drift(
        REQ_BUILD_SHIP_DEPOT, "RejectShipDepotOnLand", arg=0, x=ox + 5, y=oy + 2
    )
    counts["compat_rejections"] += 1

    # Aircraft airport + hangar vs non-hangar purchase rejection
    client.command(REQ_BUILD_AIRPORT, "BuildSmallAirport", arg=0, x=ox + 5, y=oy + 4)
    counts["depot_checks"] += 1
    client.expect_rejected_zero_cash_drift(
        REQ_BUY_AIRCRAFT, "RejectAircraftOutsideAirport", arg=0xFFFFFFFF, x=ox + 4, y=oy + 4
    )
    counts["compat_rejections"] += 1
    log("PASS: Ship depot X/Y axes, airport hangar, and invalid depot/purchase zero cash drift verified")

    # 3. Vehicle purchase compatibility rejections (zero cash drift)
    # Bus in Tram depot -> rejected; Tram in Road depot -> rejected; Train on clear tile -> rejected
    client.expect_rejected_zero_cash_drift(
        REQ_BUY_ROAD_VEHICLE, "RejectBusInTramDepot", arg=int(bus_engine.id), x=ox, y=oy + 2
    )
    client.expect_rejected_zero_cash_drift(
        REQ_BUY_ROAD_VEHICLE, "RejectTramInRoadDepot", arg=int(tram_engine.id), x=ox, y=oy + 1
    )
    client.expect_rejected_zero_cash_drift(
        REQ_BUY_TRAIN, "RejectTrainOutsideDepot", arg=0xFFFFFFFF, x=ox + 4, y=oy
    )
    client.expect_rejected_zero_cash_drift(
        REQ_BUY_SHIP, "RejectShipOnLand", arg=0xFFFFFFFF, x=ox + 4, y=oy + 1
    )
    counts["compat_rejections"] += 4
    log("PASS: Cross-mode purchase rejections (bus-in-tram, tram-in-road, non-depot) preserved cash")

    # 4. Build valid stations (2 rail stations + 1 bus stop) and buy a train + bus for order regressions
    client.command(REQ_BUILD_RAIL_STATION, "RailStationA", arg=2, x=ox, y=oy + 4, w=ox + 1, h=oy + 4)
    client.command(REQ_BUILD_RAIL_STATION, "RailStationB", arg=2, x=ox, y=oy + 6, w=ox + 1, h=oy + 6)
    client.command(REQ_BUILD_ROAD_STOP, "BusStopA", arg=0, x=ox, y=oy + 8)
    client.command(
        REQ_BUILD_ROAD_STOP,
        "TramDriveThroughStop",
        arg=(tram_rt << 8) | ROAD_STOP_DRIVE_THROUGH_BIT | 0,
        x=ox + 2,
        y=oy + 8,
    )
    client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)

    def _station_at(sx: int, sy: int) -> int:
        ent = next(
            (
                e
                for e in state.entities[: int(state.entity_count)]
                if int(e.kind) == 1 and int(e.tile_x) == sx and int(e.tile_y) == sy
            ),
            None,
        )
        if ent is None:
            raise BridgeResponseError(f"Expected station entity at ({sx}, {sy})")
        return int(ent.id)

    rail_st_a = _station_at(ox, oy + 4)
    rail_st_b = _station_at(ox, oy + 6)
    bus_st = _station_at(ox, oy + 8)

    client.command(REQ_BUY_TRAIN, "BuyTrain", arg=0xFFFFFFFF, x=ox, y=oy)
    client.command(REQ_BUY_ROAD_VEHICLE, "BuyBus", arg=int(bus_engine.id), x=ox, y=oy + 1)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    primary_ids = {int(d.id) for d in state.vehicle_details[: int(state.vehicle_detail_count)]}
    train = next(
        (
            v
            for v in state.vehicles[: int(state.vehicle_count)]
            if int(v.vehicle_type) == 0 and int(v.id) in primary_ids
        ),
        None,
    )
    bus = next(
        (
            v
            for v in state.vehicles[: int(state.vehicle_count)]
            if int(v.vehicle_type) == 1 and int(v.id) in primary_ids
        ),
        None,
    )
    if train is None or bus is None:
        raise BridgeResponseError("Failed to find purchased train or bus in FleetSnapshot")
    train_id, bus_id = int(train.id), int(bus.id)

    # 5. Refit error regression (invalid cargo index 63 -> rejected with zero cash drift)
    client.expect_rejected_zero_cash_drift(
        REQ_REFIT_VEHICLE, "RejectInvalidCargoRefit", arg=0, x=bus_id, y=63
    )
    counts["compat_rejections"] += 1

    # 6. Order insertion failure & recovery regressions:
    # 6a. Incompatible station type (BusStop onto Train, RailStation onto Bus) -> rejected
    client.command(
        REQ_INSERT_STATION_ORDER, "RejectBusStopOnTrain", arg=0, x=train_id, y=bus_st, expect_success=False
    )
    client.command(
        REQ_INSERT_STATION_ORDER, "RejectRailStationOnBus", arg=0, x=bus_id, y=rail_st_a, expect_success=False
    )
    # 6b. Out-of-range order index (sel_ord > num_orders) & stale vehicle/station IDs -> rejected cleanly
    client.command(
        REQ_INSERT_STATION_ORDER, "RejectOutOfRangeOrderIdx", arg=5, x=train_id, y=rail_st_a, expect_success=False
    )
    client.command(
        REQ_INSERT_STATION_ORDER, "RejectStaleVehicleId", arg=0, x=0xFFFE, y=rail_st_a, expect_success=False
    )
    client.command(
        REQ_INSERT_STATION_ORDER, "RejectStaleStationId", arg=0, x=train_id, y=0xFFFE, expect_success=False
    )
    client.expect_rejected_zero_cash_drift(
        REQ_BUY_ROAD_VEHICLE, "RejectNonBuildableRoadEngine", arg=0xFFFE, x=ox, y=oy + 1
    )
    counts["order_checks"] += 5

    # 6c. Recovery after rejections: rapid consecutive inserts using 0xFF append sentinel
    # WITHOUT intermediate FleetSnapshot (verifies resilient append-to-end semantics)
    client.command(REQ_INSERT_STATION_ORDER, "RapidAppendOrder0", arg=0xFF, x=train_id, y=rail_st_a)
    client.command(REQ_INSERT_STATION_ORDER, "RapidAppendOrder1", arg=0xFF, x=train_id, y=rail_st_b)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    verify_orders_exact(state, train_id, (rail_st_a, rail_st_b))
    counts["order_checks"] += 2
    log(
        f"PASS: Order rejections (incompatible station, out-of-range idx) + rapid consecutive retry "
        f"verified for train={train_id} stops={(rail_st_a, rail_st_b)}"
    )

    # 7. QuickSave -> QuickLoad persistence of vehicles & orders
    if private_save.exists():
        raise RegressionSafetyError(f"Private quick save already exists: {private_save}")
    client.command(REQ_QUICK_SAVE, "QuickSave", arg=0)
    if not private_save.is_file() or private_save.is_symlink():
        raise RegressionSafetyError(f"Fresh private quick save missing: {private_save}")
    saved_gen = int(state.map_generation)
    client.command(REQ_QUICK_LOAD, "QuickLoad", arg=0)
    deadline = clock() + quickload_timeout_s
    while int(state.map_generation) == saved_gen and clock() < deadline:
        if client.proc.poll() is not None:
            raise BridgeResponseError("OpenTTD exited during QuickLoad")
        sleep(0.05)
    if int(state.map_generation) <= saved_gen:
        raise BridgeResponseError("QuickLoad did not advance map_generation")
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    verify_orders_exact(state, train_id, (rail_st_a, rail_st_b))
    log(f"PASS: QuickSave/QuickLoad preserved train={train_id} orders across gen {saved_gen}->{int(state.map_generation)}")

    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    log(f"PASS: Lane C service-acceptance regressions completed cleanly ({counts})")
    return counts


def _build_fixture_grf() -> bytes:
    """Metadata-only GRF v8 unlocking ELRL tram, a temperate passenger tram, and bus refit."""
    grf_info = b"\x08\x08T3SATTD3D service-acceptance\0Metadata-only tram and bus fixture\0"
    tram_intro = b"\x00\x13\x02\x01\x00\x08ELRL\x17" + struct.pack("<I", 0)
    bus_refit = b"\x00\x01\x02\x01\x00\x04\xff\x16" + struct.pack("<I", 0x00000005)
    tram_veh = (
        b"\x00\x01\x07\x01\x04"
        + b"\x00\x00\x00"
        + b"\x04\xff"
        + b"\x06\x0f"
        + b"\x0f\x28"
        + b"\x10\x00"
        + b"\x16"
        + struct.pack("<I", 0x00000005)
        + b"\x1c\x01"
    )
    payloads = (grf_info, tram_intro, bus_refit, tram_veh)
    data = struct.pack("<IBI", 4, 0xFF, len(payloads))
    for payload in payloads:
        data += struct.pack("<IB", len(payload), 0xFF) + payload
    data += struct.pack("<I", 0)
    return (
        b"\0\0GRF\x82\r\n\x1a\n"
        + struct.pack("<IB", len(data) + 1, 0)
        + data
        + struct.pack("<I", 0)
    )


def _load_shared_state_type() -> type:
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


def run_live_regressions(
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
    probe_no_existing_bridge(
        kernel32,
        get_last_error=get_last_error,
        set_last_error=set_last_error,
        mapping_name=mapping_name,
        request_mutex_name=request_mutex_name,
        server_mutex_name=server_mutex_name,
    )

    with tempfile.TemporaryDirectory(prefix="ttd3d_service_regressions_") as tmp:
        tmp_path = pathlib.Path(tmp).resolve()
        cfg = tmp_path / f"ttd3d-{token}.cfg"
        private_save = tmp_path / "save" / "ttd3d_quick.sav"
        fixture_grf = tmp_path / "newgrf" / "ttd3d_service_acceptance.grf"
        fixture_grf.parent.mkdir(parents=True, exist_ok=True)
        fixture_grf.write_bytes(_build_fixture_grf())
        cfg.write_text(
            "[difficulty]\nnumber_towns = 3\nterrain_type = 0\nquantity_sea_lakes = 0\n"
            "[game_creation]\nmap_x = 7\nmap_y = 7\nstarting_year = 1980\n"
            "[station]\nnever_expire_airports = true\n"
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
            "\n[gui]\nautosave = off\nautosave_on_exit = false\n"
            f"\n[newgrf]\n{fixture_grf.name} =\n",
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
            mutex = kernel32.OpenMutexW(SYNCHRONIZE | 0x0001, False, request_mutex_name)
            if not mutex:
                raise RegressionSafetyError(f"Failed to open request mutex {request_mutex_name!r}")
            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise RegressionSafetyError(f"Failed to map view of {mapping_name!r}")
            state = (
                ctypes.cast(view, ctypes.POINTER(_load_shared_state_type())).contents
                if view_to_state is None
                else view_to_state(view)
            )
            hdr_deadline = clock() + 5.0
            while (
                int(state.magic) != EXPECTED_MAGIC or int(state.version) != EXPECTED_VERSION
            ) and clock() < hdr_deadline:
                if proc.poll() is not None:
                    raise BridgeResponseError(f"OpenTTD exited during header init: {proc.returncode}")
                sleep(0.01)
            epoch = validate_bridge_header(state)
            client = BridgeClient(
                state, kernel32, mutex, proc, expected_epoch=epoch, clock=clock, sleep=sleep
            )
            execute_service_acceptance_regressions(
                client, private_save=private_save, clock=clock, sleep=sleep, log=log
            )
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
        print("Usage: test_service_acceptance_regressions.py <openttd_exe>", file=sys.stderr)
        return 2
    try:
        return run_live_regressions(args[0])
    except ProtocolOwnershipError as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    except (RegressionError, FileNotFoundError, TimeoutError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
