"""Gate 3 ship & aircraft transport loop conformance harness with strict safety guards."""

from __future__ import annotations

import ctypes
import os
import pathlib
import re
import secrets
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
REQ_FAST_FORWARD = 13
REQ_QUICK_SAVE = 14
REQ_QUICK_LOAD = 15
REQ_TERRAFORM_LAND = 19
REQ_INCREASE_LOAN = 20
REQ_INSERT_STATION_ORDER = 24
REQ_START_STOP_VEHICLE = 25
REQ_FLEET_SNAPSHOT = 32
REQ_BUILD_DOCK = 40
REQ_BUILD_SHIP_DEPOT = 41
REQ_BUY_SHIP = 42
REQ_REFIT_VEHICLE = 44
REQ_LIST_REFIT_OPTIONS = 45
REQ_LIST_ENTITIES = 46
REQ_BUILD_AIRPORT = 47
REQ_BUY_AIRCRAFT = 48
REQ_BUILD_CANAL_LINE = 70
REQ_CONFIRMED_QUIT = 131

# Bridge Status values (src/ttd3d_bridge_protocol.h).
STATUS_READY = 1
STATUS_COMMAND_COMPLETE = 4
STATUS_FLEET_READY = 6
STATUS_REFIT_OPTIONS_READY = 8
STATUS_ENTITY_DIRECTORY_READY = 9

# ExpensesType indices in CompanyFinanceYearRecord::category_amounts.
EXPENSE_AIRCRAFT_REVENUE = 9
EXPENSE_SHIP_REVENUE = 10

CARGO_PASSENGERS = 0
CARGO_MAIL = 2


class ShipAirLoopError(RuntimeError):
    """Base error for Gate 3 ship & aircraft transport loop verification failures."""


class ShipAirLoopSafetyError(ShipAirLoopError):
    """Raised when a safety precondition fails before or during bridge access."""


class ProtocolOwnershipError(ShipAirLoopSafetyError):
    """Raised when the bridge protocol cannot prove exclusive ownership or private save paths."""


class BridgeResponseError(ShipAirLoopError):
    """Raised when a bridge response or process exit status is invalid."""


def private_names(token: str) -> tuple[str, str, str]:
    if not isinstance(token, str) or re.fullmatch(r"[0-9a-f]{32}", token) is None:
        raise ShipAirLoopSafetyError(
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
        raise ShipAirLoopSafetyError("Executable path must be a non-empty path")
    raw_path = pathlib.Path(exe_arg)
    if not raw_path.is_absolute():
        raise ShipAirLoopSafetyError(
            f"Refusing relative executable path {str(exe_arg)!r}; required exact path {expected_exe}"
        )

    expected_norm = _norm_windows_path(expected_exe)
    candidate_norm = _norm_windows_path(raw_path)
    if candidate_norm != expected_norm:
        raise ShipAirLoopSafetyError(
            f"Refusing non-canonical openttd.exe path {str(exe_arg)!r}; required {expected_exe}"
        )

    resolved_expected = _norm_windows_path(expected_exe.resolve(strict=False))
    resolved_candidate = _norm_windows_path(raw_path.resolve(strict=False))
    if resolved_candidate != resolved_expected:
        raise ShipAirLoopSafetyError(
            f"Refusing redirected executable path {str(exe_arg)!r} -> {resolved_candidate!r}; "
            f"required {expected_exe}"
        )

    if require_exists:
        if raw_path.is_symlink():
            raise ShipAirLoopSafetyError(f"Refusing symlink executable: {raw_path}")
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
        raise ShipAirLoopSafetyError(
            f"Failed to probe server mutex {server_mutex_name!r} (Win32 error {last_err})"
        )
    try:
        if last_err == ERROR_ALREADY_EXISTS:
            raise ShipAirLoopSafetyError(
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
        raise ShipAirLoopSafetyError(
            f"Existing shared memory mapping {mapping_name!r} detected; "
            "refusing to write into an existing or unowned mapping"
        )
    if mapping_error != ERROR_FILE_NOT_FOUND:
        raise ShipAirLoopSafetyError(
            f"Cannot establish mapping absence (Win32 error {mapping_error})"
        )

    set_last_error(0)
    existing_req_mutex = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    request_error = get_last_error()
    if existing_req_mutex:
        kernel32.CloseHandle(existing_req_mutex)
        raise ShipAirLoopSafetyError(
            f"Existing request mutex {request_mutex_name!r} detected; "
            "refusing to share an existing or unowned bridge session"
        )
    if request_error != ERROR_FILE_NOT_FOUND:
        raise ShipAirLoopSafetyError(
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

        wait_result = self.kernel32.WaitForSingleObject(self.mutex, 2000)
        if wait_result == WAIT_ABANDONED:
            self.kernel32.ReleaseMutex(self.mutex)
            raise ShipAirLoopSafetyError(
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


def find_flat_clear_sites(
    tiles: Any,
    count: int,
    *,
    width: int,
    height: int,
    min_separation: int = 12,
    prefer_near_houses: bool = True,
) -> list[tuple[int, int]]:
    """Find non-overlapping flat clear rectangular patches, preferring sites bordering houses."""
    by_xy = {(int(tiles[i].x), int(tiles[i].y)): tiles[i] for i in range(count)}
    houses = [xy for xy, t in by_xy.items() if int(t.tile_type) == 3]

    scored: list[tuple[int, int, int]] = []
    for (x, y), t0 in by_xy.items():
        if int(t0.tile_type) != 0 or int(t0.slope) != 0:
            continue
        h0 = int(t0.corner_north_height)
        ok = True
        for dy in range(height):
            for dx in range(width):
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
        nearby = 0
        if prefer_near_houses and houses:
            for hx, hy in houses:
                if x - 4 <= hx <= x + width + 3 and y - 4 <= hy <= y + height + 3:
                    nearby += 1
        scored.append((-nearby, y, x))

    scored.sort()
    chosen: list[tuple[int, int]] = []
    for _, y, x in scored:
        if all(abs(x - cx) + abs(y - cy) >= min_separation for cx, cy in chosen):
            chosen.append((x, y))
            if len(chosen) >= 32:
                break
    return chosen


def find_coast_dock_candidates(tiles: Any, count: int) -> tuple[list[tuple[int, int]], tuple[int, int] | None]:
    """Find sloped coast tiles facing 2+ connected flat water tiles, plus a 2-tile water depot site."""
    by_xy = {(int(tiles[i].x), int(tiles[i].y)): tiles[i] for i in range(count)}
    houses = [xy for xy, t in by_xy.items() if int(t.tile_type) == 3]
    all_water = {xy for xy, t in by_xy.items() if int(t.tile_type) == 6 and int(t.slope) == 0}

    # Pick the largest connected water component so depot and both docks are mutually reachable.
    visited: set[tuple[int, int]] = set()
    best_water: set[tuple[int, int]] = set()
    for start in sorted(all_water):
        if start in visited:
            continue
        comp: set[tuple[int, int]] = set()
        stack = [start]
        while stack:
            cur = stack.pop()
            if cur in comp:
                continue
            comp.add(cur)
            cx, cy = cur
            for nxt in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                if nxt in all_water and nxt not in comp:
                    stack.append(nxt)
        visited |= comp
        if len(comp) > len(best_water):
            best_water = comp

    coast_offsets = ((1, 0), (-1, 0), (0, 1), (0, -1))
    valid_dock_slopes = (3, 6, 9, 12)  # SLOPE_SE, SLOPE_NE, SLOPE_SW, SLOPE_NW
    scored: list[tuple[int, int, int]] = []
    for (x, y), t in by_xy.items():
        if int(t.tile_type) not in (0, 6) or int(t.slope) not in valid_dock_slopes:
            continue
        if any(
            (x + dx, y + dy) in best_water and (x + 2 * dx, y + 2 * dy) in best_water
            for dx, dy in coast_offsets
        ):
            nearby = sum(1 for hx, hy in houses if abs(hx - x) <= 5 and abs(hy - y) <= 5)
            if houses and nearby == 0:
                continue
            scored.append((-nearby, y, x))
    scored.sort()
    candidates = [(x, y) for _, y, x in scored]
    if candidates and best_water:
        cx, cy = candidates[0]
        depot = min(
            ((x, y) for (x, y) in best_water if (x + 1, y) in best_water),
            key=lambda p: abs(p[0] - cx) + abs(p[1] - cy),
            default=None,
        )
    else:
        depot = next(((x, y) for (x, y) in sorted(best_water) if (x + 1, y) in best_water), None)
    return candidates, depot


def _verify_refit(
    client: BridgeClient,
    *,
    vehicle_id: int,
    target_cargo: int,
    label: str,
) -> tuple[int, int]:
    """Verify ListRefitOptions + RefitVehicle changes cargo to a distinct option, then target_cargo."""
    state = client.state
    client.request(REQ_LIST_REFIT_OPTIONS, expected_status=STATUS_REFIT_OPTIONS_READY, x=vehicle_id)
    if int(state.refit_options_vehicle_id) != vehicle_id or int(state.refit_option_count) < 2:
        raise BridgeResponseError(
            f"{label}: ListRefitOptions returned count={int(state.refit_option_count)}"
        )
    options = [state.refit_options[i] for i in range(int(state.refit_option_count))]
    target_opt = next((o for o in options if int(o.cargo_type) == target_cargo), None)
    alt_opt = next((o for o in options if int(o.cargo_type) != target_cargo), None)
    if target_opt is None or alt_opt is None:
        raise BridgeResponseError(
            f"{label}: refit options missing target cargo {target_cargo} or distinct alternate"
        )

    alt_cargo = int(alt_opt.cargo_type)
    client.command(
        REQ_REFIT_VEHICLE,
        f"{label}RefitAlt",
        arg=int(alt_opt.subtype),
        x=vehicle_id,
        y=alt_cargo,
    )
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    veh = next((v for v in state.vehicles[: state.vehicle_count] if int(v.id) == vehicle_id), None)
    if veh is None or int(veh.cargo_type) != alt_cargo:
        raise BridgeResponseError(f"{label}: refit to cargo {alt_cargo} did not take effect")

    client.command(
        REQ_REFIT_VEHICLE,
        f"{label}RefitTarget",
        arg=int(target_opt.subtype),
        x=vehicle_id,
        y=target_cargo,
    )
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    veh2 = next((v for v in state.vehicles[: state.vehicle_count] if int(v.id) == vehicle_id), None)
    if veh2 is None or int(veh2.cargo_type) != target_cargo:
        raise BridgeResponseError(f"{label}: refit to target cargo {target_cargo} did not take effect")
    return alt_cargo, target_cargo


def _observe_service_and_revenue(
    client: BridgeClient,
    *,
    vehicle_id: int,
    stops: tuple[int, int],
    revenue_category: int,
    label: str,
    service_timeout_s: float,
    clock: Callable[[], float],
    sleep: Callable[[float], None],
    log: Callable[[str], None],
) -> int:
    """Start vehicle, fast-forward until it loads at both station IDs and earns native revenue."""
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
            detail = next(
                (
                    d
                    for d in state.vehicle_details[: state.vehicle_detail_count]
                    if int(d.id) == vehicle_id
                ),
                None,
            )
            if detail is None:
                raise BridgeResponseError(f"Missing {label} {vehicle_id} in service snapshot")
            cur = (
                int(detail.order_destination),
                int(detail.current_order_type),
                int(detail.current_order_index),
            )
            if cur != previous:
                log(f"{label} {vehicle_id}: dest={cur[0]} order_type={cur[1]} order_idx={cur[2]}")
                previous = cur
            if len(visits) < 2 and cur[1] == 3:
                expected_idx = len(visits)
                if cur[0] == stops[expected_idx] or cur[2] == expected_idx:
                    visits.append(stops[expected_idx])
            sleep(0.01)
    finally:
        client.command(REQ_FAST_FORWARD, f"DisableFastForward{label}", arg=0)

    delta = native_revenue(state, revenue_category) - initial_rev
    if tuple(visits) != stops:
        raise BridgeResponseError(
            f"{label}: expected loading at {stops}, saw {visits}. Last state {previous}"
        )
    if delta <= 0:
        raise BridgeResponseError(f"{label}: no native revenue earned (delta={delta})")
    client.command(REQ_START_STOP_VEHICLE, f"Stop{label}", arg=0, x=vehicle_id, y=0)
    log(f"PASS: {label} {vehicle_id} loaded at {visits} and earned native revenue +{delta}")
    return delta


def execute_ship_air_loop(
    client: BridgeClient,
    *,
    private_save: pathlib.Path,
    quickload_timeout_s: float = 10.0,
    service_timeout_s: float = 90.0,
    exit_timeout_s: float = 10.0,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> None:
    """Execute Gate 3 two-airport aircraft + two-dock ship delivery, refit, revenue, and QuickLoad."""
    state = client.state

    # 1. Snapshot & borrow
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_valid) != 1:
        raise BridgeResponseError("Expected valid local company after RegionSnapshot")
    cash0, loan0 = int(state.company_money), int(state.company_loan)
    client.command(REQ_INCREASE_LOAN, "IncreaseLoan", arg=0)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_loan) <= loan0 or int(state.company_money) <= cash0:
        raise BridgeResponseError("IncreaseLoan did not increase loan/cash")
    log(f"PASS: IncreaseLoan loan {loan0}->{int(state.company_loan)}, cash {cash0}->{int(state.company_money)}")

    # 2. Aircraft: build two passenger-accepting small airports (4x3)
    airport_candidates = find_flat_clear_sites(state.tiles, int(state.tile_count), width=4, height=3)
    built_airports: list[tuple[int, int, int]] = []  # (ax, ay, station_id)
    for ax, ay in airport_candidates:
        res, _, _ = client.request(
            REQ_BUILD_AIRPORT, expected_status=STATUS_COMMAND_COMPLETE, arg=0, x=ax, y=ay
        )
        if res != 1:
            continue
        client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)
        ap = next(
            (
                e
                for e in state.entities[: state.entity_count]
                if int(e.kind) == 1
                and (int(e.cargo_acceptance_mask) & (1 << CARGO_PASSENGERS))
                and int(e.tile_x) == ax
                and int(e.tile_y) == ay
            ),
            None,
        )
        if ap is not None and all(int(ap.id) != sid for _, _, sid in built_airports):
            built_airports.append((ax, ay, int(ap.id)))
            if len(built_airports) == 2:
                break
    if len(built_airports) != 2:
        raise BridgeResponseError(
            f"Could not build two passenger-accepting airports (built={built_airports})"
        )
    ap_stops = (built_airports[0][2], built_airports[1][2])
    ax0, ay0 = built_airports[0][0], built_airports[0][1]

    # Buy aircraft on Airport A hangar tile
    bought_plane = False
    for dy in range(3):
        for dx in range(4):
            res, _, _ = client.request(
                REQ_BUY_AIRCRAFT,
                expected_status=STATUS_COMMAND_COMPLETE,
                arg=0xFFFFFFFF,
                x=ax0 + dx,
                y=ay0 + dy,
            )
            if res == 1:
                bought_plane = True
                break
        if bought_plane:
            break
    if not bought_plane:
        raise BridgeResponseError(f"BuyAircraft failed on all tiles of airport ({ax0},{ay0})")

    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    primary_ids = {int(d.id) for d in state.vehicle_details[: state.vehicle_detail_count]}
    planes = [
        v
        for v in state.vehicles[: state.vehicle_count]
        if int(v.vehicle_type) == 3 and int(v.id) in primary_ids
    ]
    if not planes:
        raise BridgeResponseError("BuyAircraft succeeded but FleetSnapshot reported zero aircraft")
    plane_id = int(planes[-1].id)
    alt_air, _ = _verify_refit(client, vehicle_id=plane_id, target_cargo=CARGO_PASSENGERS, label="Aircraft")
    for idx, sid in enumerate(ap_stops):
        client.command(REQ_INSERT_STATION_ORDER, "InsertAircraftOrder", arg=idx, x=plane_id, y=sid)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    check_station_orders(state, plane_id, ap_stops)
    log(f"PASS: Aircraft {plane_id} refitted {alt_air}->{CARGO_PASSENGERS}, ordered airports {ap_stops}")

    # 3. Ship: build two docks + ship depot, buy refittable ship, refit to Mail (cargo 2)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    dock_candidates, depot_xy = find_coast_dock_candidates(state.tiles, int(state.tile_count))
    log(f"Ship search: dock_candidates={len(dock_candidates)}, depot={depot_xy}")
    if depot_xy is None:
        raise BridgeResponseError("No two adjacent flat water tiles available for ShipDepot")
    client.command(REQ_BUILD_SHIP_DEPOT, "BuildShipDepot", arg=0, x=depot_xy[0], y=depot_xy[1])

    built_docks: list[int] = []
    built_dock_xy: list[tuple[int, int]] = []
    for dx, dy in dock_candidates:
        if any(abs(dx - bx) + abs(dy - by) < 3 for bx, by in built_dock_xy):
            continue
        res, _, _ = client.request(
            REQ_BUILD_DOCK, expected_status=STATUS_COMMAND_COMPLETE, arg=0, x=dx, y=dy
        )
        if res != 1:
            continue
        client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
        dock_tile = next(
            (
                state.tiles[i]
                for i in range(int(state.tile_count))
                if int(state.tiles[i].x) == dx and int(state.tiles[i].y) == dy
            ),
            None,
        )
        if dock_tile is None:
            continue
        dock_id = int(dock_tile.entity_id)
        client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)
        dock = next(
            (
                e
                for e in state.entities[: state.entity_count]
                if int(e.kind) == 1
                and int(e.id) == dock_id
                and (int(e.cargo_acceptance_mask) & (1 << CARGO_PASSENGERS))
            ),
            None,
        )
        if dock is not None and dock_id not in built_docks:
            built_docks.append(dock_id)
            built_dock_xy.append((dx, dy))
            if len(built_docks) == 2:
                break
    if len(built_docks) != 2:
        raise BridgeResponseError(f"Could not build two passenger-accepting docks (built={built_docks})")
    dock_stops = (built_docks[0], built_docks[1])

    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    ferry_engine = next(
        (
            e
            for e in state.engines[: state.engine_count]
            if int(e.vehicle_type) == 2 and int(e.cargo_type) == CARGO_PASSENGERS and int(e.capacity) > 0
        ),
        None,
    )
    if ferry_engine is None:
        raise BridgeResponseError("No passenger ferry engine available for two-dock ship delivery")
    refit_ship_engine = next(
        (
            e
            for e in state.engines[: state.engine_count]
            if int(e.vehicle_type) == 2 and (int(e.refit_mask) & (1 << CARGO_MAIL))
        ),
        None,
    )
    if refit_ship_engine is None:
        raise BridgeResponseError("No refittable cargo ship engine available")

    client.command(REQ_BUY_SHIP, "BuyPassengerFerry", arg=int(ferry_engine.id), x=depot_xy[0], y=depot_xy[1])
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    ships = [v for v in state.vehicles[: state.vehicle_count] if int(v.vehicle_type) == 2]
    if not ships:
        raise BridgeResponseError("BuyPassengerFerry succeeded but FleetSnapshot reported zero ships")
    ship_id = int(ships[-1].id)
    for idx, sid in enumerate(dock_stops):
        client.command(REQ_INSERT_STATION_ORDER, "InsertShipOrder", arg=idx, x=ship_id, y=sid)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    check_station_orders(state, ship_id, dock_stops)

    before_refit_ids = {int(v.id) for v in state.vehicles[: state.vehicle_count] if int(v.vehicle_type) == 2}
    client.command(REQ_BUY_SHIP, "BuyRefitShip", arg=int(refit_ship_engine.id), x=depot_xy[0], y=depot_xy[1])
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    new_ships = [
        v
        for v in state.vehicles[: state.vehicle_count]
        if int(v.vehicle_type) == 2 and int(v.id) not in before_refit_ids
    ]
    if not new_ships:
        raise BridgeResponseError("BuyRefitShip succeeded but new ship missing from FleetSnapshot")
    refit_ship_id = int(new_ships[-1].id)
    alt_ship, _ = _verify_refit(client, vehicle_id=refit_ship_id, target_cargo=CARGO_MAIL, label="Ship")
    log(
        f"PASS: Ferry {ship_id} ordered docks {dock_stops}; CargoShip {refit_ship_id} refitted {alt_ship}->{CARGO_MAIL}"
    )

    # 4. QuickSave -> QuickLoad -> verify both aircraft and ship persist with orders & cargo
    if private_save.exists():
        raise ShipAirLoopSafetyError(f"Private quick save already exists: {private_save}")
    client.command(REQ_QUICK_SAVE, "QuickSave", arg=0)
    if not private_save.is_file() or private_save.is_symlink():
        raise ShipAirLoopSafetyError(f"Fresh private quick save missing: {private_save}")
    saved_gen = int(state.map_generation)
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
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    by_id = {int(v.id): v for v in state.vehicles[: state.vehicle_count]}
    if plane_id not in by_id or int(by_id[plane_id].cargo_type) != CARGO_PASSENGERS:
        raise BridgeResponseError(f"QuickLoad lost aircraft {plane_id} or passenger cargo")
    if ship_id not in by_id or int(by_id[ship_id].cargo_type) != CARGO_PASSENGERS:
        raise BridgeResponseError(f"QuickLoad lost ferry {ship_id} or passenger cargo")
    if refit_ship_id not in by_id or int(by_id[refit_ship_id].cargo_type) != CARGO_MAIL:
        raise BridgeResponseError(f"QuickLoad lost refitted cargo ship {refit_ship_id} or Mail cargo")
    check_station_orders(state, plane_id, ap_stops)
    check_station_orders(state, ship_id, dock_stops)
    log(
        f"PASS: QuickSave/QuickLoad preserved aircraft={plane_id} & ship={ship_id} "
        f"across map_generation {saved_gen}->{int(state.map_generation)}"
    )

    # 5. Live two-station service & native revenue for aircraft, then ship
    _observe_service_and_revenue(
        client,
        vehicle_id=plane_id,
        stops=ap_stops,
        revenue_category=EXPENSE_AIRCRAFT_REVENUE,
        label="Aircraft",
        service_timeout_s=service_timeout_s,
        clock=clock,
        sleep=sleep,
        log=log,
    )
    _observe_service_and_revenue(
        client,
        vehicle_id=ship_id,
        stops=dock_stops,
        revenue_category=EXPENSE_SHIP_REVENUE,
        label="Ship",
        service_timeout_s=service_timeout_s,
        clock=clock,
        sleep=sleep,
        log=log,
    )

    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    log("PASS: Gate 3 ship & aircraft loop completed and exited cleanly")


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


def run_live_ship_air_loop(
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
    """Run the Gate 3 ship & aircraft loop with strict executable, IPC, and ownership isolation."""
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

    with tempfile.TemporaryDirectory(prefix="ttd3d_ship_air_") as tmp:
        tmp_path = pathlib.Path(tmp).resolve()
        cfg = tmp_path / f"ttd3d-{token}.cfg"
        private_save = tmp_path / "save" / "ttd3d_quick.sav"
        cfg.write_text(
            "[difficulty]\nnumber_towns = 4\nterrain_type = 0\nquantity_sea_lakes = 3\n"
            "[game_creation]\nmap_x = 7\nmap_y = 7\nstarting_year = 1950\n"
            "[station]\nnever_expire_airports = true\n"
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
            "\n[gui]\nautosave = off\nautosave_on_exit = false\n",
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
                raise ShipAirLoopSafetyError(f"Failed to open request mutex {request_mutex_name!r}")

            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise ShipAirLoopSafetyError(f"Failed to map view of {mapping_name!r}")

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
            execute_ship_air_loop(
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
        print("Usage: test_ship_air_loops.py <openttd_exe>", file=sys.stderr)
        return 2
    try:
        return run_live_ship_air_loop(args[0])
    except ProtocolOwnershipError as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    except (ShipAirLoopError, FileNotFoundError, TimeoutError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
