"""Gate 3 multi-modal road & tram transport loop conformance harness with strict safety guards."""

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
REQ_BUILD_SINGLE_ROAD = 4
REQ_REMOVE_SINGLE_ROAD = 5
REQ_FAST_FORWARD = 13
REQ_QUICK_SAVE = 14
REQ_QUICK_LOAD = 15
REQ_INCREASE_LOAN = 20
REQ_INSERT_STATION_ORDER = 24
REQ_START_STOP_VEHICLE = 25
REQ_BUILD_ROAD_DEPOT = 28
REQ_BUY_ROAD_VEHICLE = 29
REQ_BUILD_ROAD_STOP = 30
REQ_FLEET_SNAPSHOT = 32
REQ_REFIT_VEHICLE = 44
REQ_LIST_REFIT_OPTIONS = 45
REQ_LIST_ENTITIES = 46
REQ_CONFIRMED_QUIT = 131

# Bridge Status values (src/ttd3d_bridge_protocol.h).
STATUS_READY = 1
STATUS_COMMAND_COMPLETE = 4
STATUS_FLEET_READY = 6
STATUS_REFIT_OPTIONS_READY = 8
STATUS_ENTITY_DIRECTORY_READY = 9

# ExpensesType::RoadVehRevenue index in CompanyFinanceYearRecord::category_amounts.
EXPENSE_ROAD_REVENUE = 8

# RoadStop packed argument bit requesting drive-through placement (required for trams).
ROAD_STOP_DRIVE_THROUGH_BIT = 1 << 3


class MultimodalLoopError(RuntimeError):
    """Base error for Gate 3 multi-modal transport loop verification failures."""


class MultimodalLoopSafetyError(MultimodalLoopError):
    """Raised when a safety precondition fails before or during bridge access."""


class ProtocolOwnershipError(MultimodalLoopSafetyError):
    """Raised when the bridge protocol cannot prove exclusive ownership or private save paths."""


class BridgeResponseError(MultimodalLoopError):
    """Raised when a bridge response or process exit status is invalid."""


def private_names(token: str) -> tuple[str, str, str]:
    if not isinstance(token, str) or re.fullmatch(r"[0-9a-f]{32}", token) is None:
        raise MultimodalLoopSafetyError(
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
        raise MultimodalLoopSafetyError("Executable path must be a non-empty path")
    raw_path = pathlib.Path(exe_arg)
    if not raw_path.is_absolute():
        raise MultimodalLoopSafetyError(
            f"Refusing relative executable path {str(exe_arg)!r}; required exact path {expected_exe}"
        )

    expected_norm = _norm_windows_path(expected_exe)
    candidate_norm = _norm_windows_path(raw_path)
    if candidate_norm != expected_norm:
        raise MultimodalLoopSafetyError(
            f"Refusing non-canonical openttd.exe path {str(exe_arg)!r}; required {expected_exe}"
        )

    resolved_expected = _norm_windows_path(expected_exe.resolve(strict=False))
    resolved_candidate = _norm_windows_path(raw_path.resolve(strict=False))
    if resolved_candidate != resolved_expected:
        raise MultimodalLoopSafetyError(
            f"Refusing redirected executable path {str(exe_arg)!r} -> {resolved_candidate!r}; "
            f"required {expected_exe}"
        )

    if require_exists:
        if raw_path.is_symlink():
            raise MultimodalLoopSafetyError(f"Refusing symlink executable: {raw_path}")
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
        raise MultimodalLoopSafetyError(
            f"Failed to probe server mutex {server_mutex_name!r} (Win32 error {last_err})"
        )
    try:
        if last_err == ERROR_ALREADY_EXISTS:
            raise MultimodalLoopSafetyError(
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
        raise MultimodalLoopSafetyError(
            f"Existing shared memory mapping {mapping_name!r} detected; "
            "refusing to write into an existing or unowned mapping"
        )
    if mapping_error != ERROR_FILE_NOT_FOUND:
        raise MultimodalLoopSafetyError(
            f"Cannot establish mapping absence (Win32 error {mapping_error})"
        )

    set_last_error(0)
    existing_req_mutex = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    request_error = get_last_error()
    if existing_req_mutex:
        kernel32.CloseHandle(existing_req_mutex)
        raise MultimodalLoopSafetyError(
            f"Existing request mutex {request_mutex_name!r} detected; "
            "refusing to share an existing or unowned bridge session"
        )
    if request_error != ERROR_FILE_NOT_FOUND:
        raise MultimodalLoopSafetyError(
            f"Cannot establish request mutex absence (Win32 error {request_error})"
        )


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
            raise MultimodalLoopSafetyError(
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


def check_station_orders(state: Any, vehicle_id: int, stops: tuple[int, int]) -> None:
    """Require both station destinations in order, without relying on fleet row order."""
    if state.vehicle_orders_truncated or stops[0] == stops[1]:
        raise BridgeResponseError("Incomplete orders or duplicate station IDs")
    actual = sorted(
        (int(o.order_index), int(o.order_type), int(o.destination))
        for o in state.vehicle_orders[: state.vehicle_order_count]
        if int(o.vehicle_id) == vehicle_id
    )
    expected = [(i, 1, stop) for i, stop in enumerate(stops)]  # OT_GOTO_STATION
    if actual != expected:
        raise BridgeResponseError(
            f"Vehicle {vehicle_id} station orders {actual}, expected {expected}"
        )


def native_revenue(state: Any, category_index: int) -> int:
    """Return positive native revenue from yearly_expenses (negative in OpenTTD)."""
    if not 1 <= int(state.finance_year_count) <= 3 or not int(state.company_valid):
        raise BridgeResponseError("Missing native finance history")
    return -sum(
        int(year.category_amounts[category_index])
        for year in state.finance_years[: int(state.finance_year_count)]
    )


def _verify_refit_roundtrip(
    client: BridgeClient,
    vehicle_id: int,
    expected_cargo: int,
    expected_capacity: int,
    label: str,
) -> int:
    """Query native refit options, refit to an alternate cargo, verify, and restore."""
    state = client.state
    client.request(REQ_LIST_REFIT_OPTIONS, expected_status=STATUS_REFIT_OPTIONS_READY, x=vehicle_id)
    if int(state.refit_options_vehicle_id) != vehicle_id or int(state.refit_option_count) < 2:
        raise BridgeResponseError(
            f"{label}: ListRefitOptions returned count={int(state.refit_option_count)}"
        )
    alt = next(
        (
            state.refit_options[i]
            for i in range(int(state.refit_option_count))
            if int(state.refit_options[i].cargo_type) != expected_cargo
            and int(state.refit_options[i].capacity) > 0
        ),
        None,
    )
    if alt is None:
        raise BridgeResponseError(f"{label}: no alternate refit option found")
    alt_cargo = int(alt.cargo_type)
    alt_subtype = int(alt.subtype)
    client.command(REQ_REFIT_VEHICLE, f"{label}RefitAlt", arg=alt_subtype, x=vehicle_id, y=alt_cargo)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    veh = next((v for v in state.vehicles[: state.vehicle_count] if int(v.id) == vehicle_id), None)
    if veh is None or int(veh.cargo_type) != alt_cargo:
        raise BridgeResponseError(f"{label}: refit to cargo {alt_cargo} did not take effect")

    client.command(REQ_REFIT_VEHICLE, f"{label}RefitRestore", arg=0, x=vehicle_id, y=expected_cargo)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    restored = next(
        (v for v in state.vehicles[: state.vehicle_count] if int(v.id) == vehicle_id), None
    )
    if (
        restored is None
        or int(restored.cargo_type) != expected_cargo
        or int(restored.cargo_capacity) != expected_capacity
    ):
        raise BridgeResponseError(
            f"{label}: refit restore to cargo {expected_cargo} capacity {expected_capacity} failed"
        )
    return alt_cargo


def _observe_two_station_service(
    client: BridgeClient,
    *,
    vehicle_id: int,
    stops: tuple[int, int],
    stop_tiles: tuple[tuple[int, int], tuple[int, int]],
    revenue_category: int,
    label: str,
    service_timeout_s: float,
    clock: Callable[[], float],
    sleep: Callable[[float], None],
    log: Callable[[str], None],
) -> int:
    """Start a vehicle, fast-forward until it loads at both stations and earns native revenue."""
    state = client.state
    initial_rev = native_revenue(state, revenue_category)
    client.command(REQ_START_STOP_VEHICLE, f"Start{label}", arg=0, x=vehicle_id, y=0)
    start = clock()
    visits: list[int] = []
    previous = None
    client.command(REQ_FAST_FORWARD, f"EnableFastForward{label}", arg=1)
    try:
        while (
            len(visits) < 2 or native_revenue(state, revenue_category) <= initial_rev
        ) and clock() - start < service_timeout_s:
            client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
            veh = next(
                (v for v in state.vehicles[: state.vehicle_count] if int(v.id) == vehicle_id),
                None,
            )
            detail = next(
                (
                    d
                    for d in state.vehicle_details[: state.vehicle_detail_count]
                    if int(d.id) == vehicle_id
                ),
                None,
            )
            if veh is None or detail is None:
                raise BridgeResponseError(f"Missing {label} {vehicle_id} in service snapshot")
            position = (int(veh.x) // 16, int(veh.y) // 16, int(detail.current_order_type))
            if position != previous:
                log(f"{label} {vehicle_id}: tile={position[:2]} order_type={position[2]}")
                previous = position
            if len(visits) < 2 and position[:2] == stop_tiles[len(visits)] and position[2] == 3:
                visits.append(stops[len(visits)])
            sleep(0.01)
    finally:
        client.command(REQ_FAST_FORWARD, f"DisableFastForward{label}", arg=0)

    delta = native_revenue(state, revenue_category) - initial_rev
    if tuple(visits) != stops:
        raise BridgeResponseError(
            f"{label}: expected loading at {stops}, saw {visits}. Last state {previous}"
        )
    if delta <= 0:
        raise BridgeResponseError(f"{label}: no native road revenue earned (delta={delta})")
    # Stop vehicle once verified so subsequent modal revenue checks remain isolated.
    client.command(REQ_START_STOP_VEHICLE, f"Stop{label}", arg=0, x=vehicle_id, y=0)
    log(f"PASS: {label} {vehicle_id} loaded at {visits} and earned native RoadVehRevenue +{delta}")
    return delta


def find_town_road_corridor(
    tiles: Any,
    count: int,
    *,
    default_origin: tuple[int, int] = (91, 107),
) -> tuple[int, int]:
    """Find a flat clear 11x3 corridor whose bus/tram stop columns border town houses (CA_BUS=3)."""
    by_xy = {(int(tiles[i].x), int(tiles[i].y)): tiles[i] for i in range(count)}
    houses = [xy for xy, t in by_xy.items() if int(t.tile_type) == 3]
    if not houses:
        return default_origin

    best: tuple[int, int, int] | None = None
    for (x, y), t0 in by_xy.items():
        if int(t0.tile_type) != 0 or int(t0.slope) != 0:
            continue
        h0 = int(t0.corner_north_height)
        ok = True
        for dy in (-1, 0, 1):
            for dx in range(11):
                t = by_xy.get((x + dx, y + dy))
                if (
                    t is None
                    or int(t.tile_type) != 0
                    or int(t.slope) != 0
                    or int(t.corner_north_height) != h0
                ):
                    ok = False
                    break
            if not ok:
                break
        if not ok:
            continue
        h_a = sum(1 for hx, hy in houses if abs(hx - (x + 4)) <= 3 and abs(hy - (y - 1)) <= 3)
        h_b = sum(1 for hx, hy in houses if abs(hx - (x + 10)) <= 3 and abs(hy - y) <= 3)
        h_ta = sum(1 for hx, hy in houses if abs(hx - (x + 4)) <= 3 and abs(hy - (y + 1)) <= 3)
        h_tb = sum(1 for hx, hy in houses if abs(hx - (x + 8)) <= 3 and abs(hy - (y + 1)) <= 3)
        score = min(h_a, h_b) * 100 + min(h_ta, h_tb) * 10 + h_a + h_b
        if score > 0 and (best is None or score > best[0]):
            best = (score, x, y)
    return (best[1], best[2]) if best is not None else default_origin


def execute_multimodal_loop(
    client: BridgeClient,
    *,
    private_save: pathlib.Path,
    include_tram: bool = True,
    quickload_timeout_s: float = 10.0,
    service_timeout_s: float = 60.0,
    exit_timeout_s: float = 10.0,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> None:
    """Execute Gate 3 road bus + tram two-station delivery, refit, revenue, and QuickLoad loop."""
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
    log(f"PASS: IncreaseLoan loan {loan0}->{int(state.company_loan)}, cash {cash0}->{int(state.company_money)}")

    ox, oy = find_town_road_corridor(state.tiles, int(state.tile_count))

    # 2. Road bus corridor: depot=(ox,oy) -> road=(ox+1..ox+10,oy) -> BusStop A & BusStop B
    # Extending the road to (ox+10,oy) gives (ox+9,oy) ROAD_SW and (ox+10,oy) ROAD_NE for BusStop B;
    # the 1-tile build on (ox+1,oy) adds ROAD_NE to connect to the depot at (ox,oy);
    # the 2-tile spur (ox+4,oy-1)..(ox+4,oy) gives (ox+4,oy) ROAD_NW and (ox+4,oy-1) ROAD_SE for BusStop A.
    client.command(REQ_BUILD_SINGLE_ROAD, "BuildRoadLine", arg=0, x=ox + 1, y=oy, w=ox + 10, h=oy)
    client.command(REQ_BUILD_SINGLE_ROAD, "BuildRoadDepotLink", arg=0, x=ox + 1, y=oy, w=ox + 1, h=oy)
    client.command(REQ_BUILD_ROAD_DEPOT, "BuildRoadDepot", arg=2, x=ox, y=oy)
    client.command(REQ_BUILD_SINGLE_ROAD, "BuildBusStopSpur", arg=1, x=ox + 4, y=oy - 1, w=ox + 4, h=oy)
    bus_stop_a_xy = (ox + 4, oy - 1)
    bus_stop_b_xy = (ox + 10, oy)
    client.command(
        REQ_BUILD_ROAD_STOP,
        "BuildBusStopA",
        arg=(1 << 1) | 0,
        x=bus_stop_a_xy[0],
        y=bus_stop_a_xy[1],
    )
    client.command(
        REQ_BUILD_ROAD_STOP,
        "BuildBusStopB",
        arg=(0 << 1) | 0,
        x=bus_stop_b_xy[0],
        y=bus_stop_b_xy[1],
    )

    client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)

    def passenger_station_at(xy: tuple[int, int]) -> int:
        matches = [
            int(e.id)
            for e in state.entities[: state.entity_count]
            if int(e.kind) == 1
            and (int(e.cargo_acceptance_mask) & 1)
            and (int(e.tile_x), int(e.tile_y)) == xy
        ]
        if len(matches) != 1:
            raise BridgeResponseError(
                f"Expected one passenger-accepting station at {xy}, found {matches}"
            )
        return matches[0]

    bus_stops = (passenger_station_at(bus_stop_a_xy), passenger_station_at(bus_stop_b_xy))
    if bus_stops[0] == bus_stops[1]:
        raise BridgeResponseError("Two distinct road bus station IDs required")
    log(f"PASS: Road bus corridor depot=({ox},{oy}), stops={bus_stops}")

    # 3. Discover tram road type & engines via FleetSnapshot
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    tram_rt = None
    tram_engine = None
    if include_tram:
        tram_rt = next(
            (
                int(rt.type)
                for rt in state.road_types[: state.road_type_count]
                if (int(rt.flags) & 0x06) == 0x06  # available + tram
            ),
            None,
        )
        if tram_rt is None:
            raise BridgeResponseError("No available tram road type published in FleetSnapshot")

    bus_engine = next(
        (
            e
            for e in state.engines[: state.engine_count]
            if int(e.vehicle_type) == 1
            and int(e.cargo_type) == 0
            and int(e.capacity) > 0
            and int(e.reserved[1]) == 0
        ),
        None,
    )
    if bus_engine is None:
        raise BridgeResponseError("No buildable passenger road bus engine available")

    if include_tram:
        tram_engine = next(
            (
                e
                for e in state.engines[: state.engine_count]
                if int(e.vehicle_type) == 1
                and int(e.cargo_type) == 0
                and int(e.capacity) > 0
                and int(e.reserved[1]) == tram_rt
            ),
            None,
        )
        if tram_engine is None:
            raise BridgeResponseError(f"No buildable passenger tram engine for road_type={tram_rt}")

    # 4. Buy road bus, refit roundtrip, insert two-station orders
    client.command(REQ_BUY_ROAD_VEHICLE, "BuyRoadBus", arg=int(bus_engine.id), x=ox, y=oy)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    buses = [
        v
        for v in state.vehicles[: state.vehicle_count]
        if int(v.vehicle_type) == 1 and int(v.engine_id) == int(bus_engine.id)
    ]
    if not buses:
        raise BridgeResponseError("BuyRoadBus succeeded but FleetSnapshot reported zero buses")
    bus_id = int(buses[-1].id)
    bus_cap = int(bus_engine.capacity)
    alt_cargo = _verify_refit_roundtrip(client, bus_id, 0, bus_cap, "RoadBus")
    for idx, stop_id in enumerate(bus_stops):
        client.command(REQ_INSERT_STATION_ORDER, "InsertBusOrder", arg=idx, x=bus_id, y=stop_id)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    check_station_orders(state, bus_id, bus_stops)
    log(f"PASS: Road bus {bus_id} refitted 0->{alt_cargo}->0 and ordered {bus_stops}")

    # 5. Tram corridor on parallel row (oy + 1): tram depot + tram line + 2 drive-through stops
    # Place TramStop B at (ox+8, tram_y) so it never auto-joins BusStop B at (ox+10, oy).
    tram_id: int | None = None
    tram_stops: tuple[int, int] | None = None
    tram_y = oy + 1
    tram_stop_a_xy = (ox + 4, tram_y)
    tram_stop_b_xy = (ox + 8, tram_y)
    if include_tram:
        client.command(
            REQ_BUILD_SINGLE_ROAD,
            "BuildTramLine",
            arg=(tram_rt << 8) | 0,
            x=ox + 1,
            y=tram_y,
            w=ox + 9,
            h=tram_y,
        )
        client.command(
            REQ_BUILD_SINGLE_ROAD,
            "BuildTramDepotLink",
            arg=(tram_rt << 8) | 0,
            x=ox + 1,
            y=tram_y,
            w=ox + 1,
            h=tram_y,
        )
        client.command(
            REQ_BUILD_ROAD_DEPOT,
            "BuildTramDepot",
            arg=(tram_rt << 8) | 2,
            x=ox,
            y=tram_y,
        )
        client.command(
            REQ_BUILD_ROAD_STOP,
            "BuildTramStopA",
            arg=(tram_rt << 8) | ROAD_STOP_DRIVE_THROUGH_BIT | (0 << 1) | 0,
            x=tram_stop_a_xy[0],
            y=tram_stop_a_xy[1],
        )
        client.command(
            REQ_BUILD_ROAD_STOP,
            "BuildTramStopB",
            arg=(tram_rt << 8) | ROAD_STOP_DRIVE_THROUGH_BIT | (0 << 1) | 0,
            x=tram_stop_b_xy[0],
            y=tram_stop_b_xy[1],
        )
        client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)
        tram_stops = (passenger_station_at(tram_stop_a_xy), passenger_station_at(tram_stop_b_xy))
        if tram_stops[0] == tram_stops[1]:
            raise BridgeResponseError("Two distinct tram station IDs required")

        client.command(REQ_BUY_ROAD_VEHICLE, "BuyTram", arg=int(tram_engine.id), x=ox, y=tram_y)
        client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
        trams = [
            v
            for v in state.vehicles[: state.vehicle_count]
            if int(v.vehicle_type) == 1 and int(v.engine_id) == int(tram_engine.id)
        ]
        if not trams:
            raise BridgeResponseError("BuyTram succeeded but FleetSnapshot reported zero trams")
        tram_id = int(trams[-1].id)
        for idx, stop_id in enumerate(tram_stops):
            client.command(REQ_INSERT_STATION_ORDER, "InsertTramOrder", arg=idx, x=tram_id, y=stop_id)
        client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
        check_station_orders(state, tram_id, tram_stops)
        log(f"PASS: Tram {tram_id} (road_type={tram_rt}) built & ordered {tram_stops}")

    # 6. QuickSave -> remove road tile -> QuickLoad -> verify road & both vehicles persist
    if private_save.exists():
        raise MultimodalLoopSafetyError(f"Private quick save already exists: {private_save}")
    client.command(REQ_QUICK_SAVE, "QuickSave", arg=0)
    if not private_save.is_file() or private_save.is_symlink():
        raise MultimodalLoopSafetyError(f"Fresh private quick save missing: {private_save}")
    saved_gen = int(state.map_generation)
    client.command(REQ_REMOVE_SINGLE_ROAD, "RemoveSingleRoad", arg=0, x=ox + 1, y=oy, w=ox + 1, h=oy)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    removed = [
        state.tiles[i]
        for i in range(int(state.tile_count))
        if (int(state.tiles[i].x), int(state.tiles[i].y)) == (ox + 1, oy)
    ]
    if len(removed) != 1 or int(removed[0].road_bits) != 0:
        raise BridgeResponseError("Expected removed road tile before QuickLoad")
    if client.proc.poll() is not None or not private_save.is_file() or private_save.is_symlink():
        raise MultimodalLoopSafetyError(
            "Child exited or private quick save disappeared before QuickLoad"
        )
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
    restored_tile = next(
        (
            state.tiles[i]
            for i in range(int(state.tile_count))
            if (int(state.tiles[i].x), int(state.tiles[i].y)) == (ox + 1, oy)
        ),
        None,
    )
    if restored_tile is None or int(restored_tile.road_bits) == 0:
        raise BridgeResponseError(f"QuickLoad did not restore road_bits at ({ox + 1}, {oy})")
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    present_ids = {int(v.id) for v in state.vehicles[: state.vehicle_count]}
    if bus_id not in present_ids or (tram_id is not None and tram_id not in present_ids):
        raise BridgeResponseError(
            f"QuickLoad lost road/tram vehicles: bus={bus_id}, tram={tram_id}, present={present_ids}"
        )
    check_station_orders(state, bus_id, bus_stops)
    if tram_id is not None and tram_stops is not None:
        check_station_orders(state, tram_id, tram_stops)
    log(
        f"PASS: QuickSave/QuickLoad restored road tile ({ox + 1},{oy}), bus={bus_id}, tram={tram_id} "
        f"across map_generation {saved_gen}->{int(state.map_generation)}"
    )

    # 7. Independent two-station delivery & native RoadVehRevenue for bus, then tram
    _observe_two_station_service(
        client,
        vehicle_id=bus_id,
        stops=bus_stops,
        stop_tiles=(bus_stop_a_xy, bus_stop_b_xy),
        revenue_category=EXPENSE_ROAD_REVENUE,
        label="RoadBus",
        service_timeout_s=service_timeout_s,
        clock=clock,
        sleep=sleep,
        log=log,
    )
    if tram_id is not None and tram_stops is not None:
        _observe_two_station_service(
            client,
            vehicle_id=tram_id,
            stops=tram_stops,
            stop_tiles=(tram_stop_a_xy, tram_stop_b_xy),
            revenue_category=EXPENSE_ROAD_REVENUE,
            label="Tram",
            service_timeout_s=service_timeout_s,
            clock=clock,
            sleep=sleep,
            log=log,
        )

    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    log("PASS: Gate 3 road & tram multi-modal loop completed and exited cleanly")


def _build_multimodal_grf() -> bytes:
    """Metadata-only GRF v8 unlocking ELRL tram, a temperate passenger tram, and bus refit."""
    grf_info = b"\x08\x08T3MMTTD3D multimodal fixture\0Metadata-only tram and bus refit\0"
    # 1. Unlock ELRL tramway introduction date = 0
    tram_intro = b"\x00\x13\x02\x01\x00\x08ELRL\x17" + struct.pack("<I", 0)
    # 2. Enable Passengers|Mail refit (0x05) + infinite model life on stock Temperate Bus (Feature 0x01, ID 0)
    bus_refit = b"\x00\x01\x02\x01\x00\x04\xff\x16" + struct.pack("<I", 0x00000005)
    # 3. Convert unused Toyland slot 4 into a Temperate Passenger Tram (misc_flags=0x01, infinite model life)
    tram_veh = (
        b"\x00\x01\x07\x01\x04"
        + b"\x00\x00\x00"  # prop 0x00 intro date = 1920
        + b"\x04\xff"  # prop 0x04 model_life = never expires
        + b"\x06\x0f"  # prop 0x06 climates = all 4
        + b"\x0f\x28"  # prop 0x0F capacity = 40
        + b"\x10\x00"  # prop 0x10 cargo = Passengers (0)
        + b"\x16"
        + struct.pack("<I", 0x00000005)  # prop 0x16 refit_mask = Pass|Mail
        + b"\x1c\x01"  # prop 0x1C misc_flags = RoadIsTram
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


def run_live_multimodal_loop(
    exe_arg: str | pathlib.Path,
    *,
    include_tram: bool = True,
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
    """Run the Gate 3 road & tram loop with strict executable, IPC, and ownership isolation."""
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

    with tempfile.TemporaryDirectory(prefix="ttd3d_multimodal_loop_") as tmp:
        tmp_path = pathlib.Path(tmp).resolve()
        cfg = tmp_path / f"ttd3d-{token}.cfg"
        private_save = tmp_path / "save" / "ttd3d_quick.sav"
        fixture_grf = tmp_path / "newgrf" / "ttd3d_multimodal_fixture.grf"
        fixture_grf.parent.mkdir(parents=True, exist_ok=True)
        fixture_grf.write_bytes(_build_multimodal_grf())
        cfg.write_text(
            "[difficulty]\nnumber_towns = 3\nterrain_type = 0\nquantity_sea_lakes = 0\n"
            "[game_creation]\nmap_x = 7\nmap_y = 7\nstarting_year = 1980\n"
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
                raise MultimodalLoopSafetyError(
                    f"Failed to open request mutex {request_mutex_name!r}"
                )

            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise MultimodalLoopSafetyError(f"Failed to map view of {mapping_name!r}")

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
            execute_multimodal_loop(
                client,
                private_save=private_save,
                include_tram=include_tram,
                clock=clock,
                sleep=sleep,
                log=log,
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
    args = list(sys.argv[1:] if argv is None else argv)
    include_tram = True
    if "--road-only" in args:
        args.remove("--road-only")
        include_tram = False
    if len(args) != 1:
        print("Usage: test_multimodal_transport_loop.py [--road-only] <openttd_exe>", file=sys.stderr)
        return 2
    try:
        return run_live_multimodal_loop(args[0], include_tram=include_tram)
    except ProtocolOwnershipError as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    except (MultimodalLoopError, FileNotFoundError, TimeoutError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
