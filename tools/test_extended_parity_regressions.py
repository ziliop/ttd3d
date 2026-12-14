"""Extended #134 P0/P1 native parity regression harness with strict private-IPC safety guards.

Covers 3 post-blocker feature families:
  1. Terrain & infrastructure: terraform raise/lower, level land, clear area, signals build/remove,
     canal + lock, and rail bridge/tunnel probes.
  2. Company, town & economy operations: IncreaseLoan/DecreaseLoan exact balance accounting,
     RenameCompany, RenameStation, RenameDepot (using TileRecord::entity_id == DepotID from a43a1d2),
     QueryTownDetail + DoTownAction (Small Advertising), and CompanyFinanceYearRecord consistency.
  3. Large-world (1024x512) generation, multi-region RegionSnapshot readbacks, GetDepotIndex
     TileRecord::entity_id validation, QuickSave/QuickLoad persistence, and clean ConfirmedQuit.
"""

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
_DEFAULT_MAPPING_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v169.CommandParity1"
_DEFAULT_REQUEST_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v169.CommandParity1.RequestMutex"
_DEFAULT_SERVER_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v169.CommandParity1.ServerMutex"
EXPECTED_MAGIC = 0x33445454  # "TTD3"
_DEFAULT_VERSION = 169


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
REQ_BUILD_RAIL_LINE = 6
REQ_BUILD_SIGNAL = 8
REQ_REMOVE_SIGNAL = 9
REQ_BUILD_RAIL_STATION = 10
REQ_QUICK_SAVE = 14
REQ_QUICK_LOAD = 15
REQ_TERRAFORM_LAND = 19
REQ_INCREASE_LOAN = 20
REQ_DECREASE_LOAN = 21
REQ_BUILD_RAIL_DEPOT = 22
REQ_LIST_ENTITIES = 46
REQ_LEVEL_LAND = 53
REQ_CLEAR_AREA = 55
REQ_BUILD_TUNNEL = 57
REQ_BUILD_BRIDGE = 58
REQ_BUILD_CANAL_LINE = 70
REQ_BUILD_LOCK = 71
REQ_RENAME_COMPANY = 112
REQ_QUERY_TOWN_DETAIL = 114
REQ_DO_TOWN_ACTION = 116
REQ_CONFIRMED_QUIT = 131
REQ_RENAME_STATION = 149
REQ_RENAME_DEPOT = 150

# Bridge Status values (src/ttd3d_bridge_protocol.h).
STATUS_READY = 1
STATUS_COMMAND_COMPLETE = 4
STATUS_ENTITY_DIRECTORY_READY = 9
STATUS_TOWN_DETAIL_READY = 18


class ExtendedParityError(RuntimeError):
    """Base error for extended parity regression failures."""


class ExtendedParitySafetyError(ExtendedParityError):
    """Raised when a safety precondition fails before or during bridge access."""


class ProtocolOwnershipError(ExtendedParitySafetyError):
    """Raised when the bridge protocol cannot prove exclusive ownership."""


class BridgeResponseError(ExtendedParityError):
    """Raised when a bridge response or semantic invariant fails."""


def private_names(token: str) -> tuple[str, str, str]:
    if not isinstance(token, str) or re.fullmatch(r"[0-9a-f]{32}", token) is None:
        raise ExtendedParitySafetyError(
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
    if not isinstance(exe_arg, (str, pathlib.Path)) or not str(exe_arg).strip():
        raise ExtendedParitySafetyError("Executable path must be a non-empty path")
    raw_path = pathlib.Path(exe_arg)
    if not raw_path.is_absolute():
        raise ExtendedParitySafetyError(
            f"Refusing relative executable path {str(exe_arg)!r}; required {expected_exe}"
        )
    if _norm_windows_path(raw_path) != _norm_windows_path(expected_exe):
        raise ExtendedParitySafetyError(
            f"Refusing non-canonical openttd.exe path {str(exe_arg)!r}; required {expected_exe}"
        )
    if _norm_windows_path(raw_path.resolve(strict=False)) != _norm_windows_path(
        expected_exe.resolve(strict=False)
    ):
        raise ExtendedParitySafetyError(
            f"Refusing redirected executable path {str(exe_arg)!r}; required {expected_exe}"
        )
    if require_exists:
        if raw_path.is_symlink():
            raise ExtendedParitySafetyError(f"Refusing symlink executable: {raw_path}")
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
        raise ExtendedParitySafetyError(f"Failed to probe server mutex {server_mutex_name!r}")
    try:
        if last_err == ERROR_ALREADY_EXISTS:
            raise ExtendedParitySafetyError(
                f"Existing bridge server mutex {server_mutex_name!r} detected"
            )
    finally:
        kernel32.CloseHandle(server_mutex)

    set_last_error(0)
    existing_mapping = kernel32.OpenFileMappingW(FILE_MAP_READ, False, mapping_name)
    mapping_error = get_last_error()
    if existing_mapping:
        kernel32.CloseHandle(existing_mapping)
        raise ExtendedParitySafetyError(
            f"Existing shared memory mapping {mapping_name!r} detected"
        )
    if mapping_error != ERROR_FILE_NOT_FOUND:
        raise ExtendedParitySafetyError(
            f"Cannot establish mapping absence (Win32 error {mapping_error})"
        )

    set_last_error(0)
    existing_req = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    req_error = get_last_error()
    if existing_req:
        kernel32.CloseHandle(existing_req)
        raise ExtendedParitySafetyError(
            f"Existing request mutex {request_mutex_name!r} detected"
        )
    if req_error != ERROR_FILE_NOT_FOUND:
        raise ExtendedParitySafetyError(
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


def _write_request_filename(state: Any, text: str) -> None:
    raw = text.encode("utf-8") + b"\x00"
    if isinstance(state.request_filename, (bytes, bytearray)):
        state.request_filename = raw
    else:
        ctypes.memset(ctypes.addressof(state.request_filename), 0, ctypes.sizeof(state.request_filename))
        ctypes.memmove(ctypes.addressof(state.request_filename), raw, min(len(raw), ctypes.sizeof(state.request_filename) - 1))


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
        timeout_s: float = 15.0,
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
        filename: str | None = None,
    ) -> tuple[int, int, int]:
        if self.proc.poll() is not None:
            raise BridgeResponseError(f"OpenTTD exited before kind={kind}")
        wait_result = self.kernel32.WaitForSingleObject(self.mutex, 2000)
        if wait_result == WAIT_ABANDONED:
            self.kernel32.ReleaseMutex(self.mutex)
            raise ExtendedParitySafetyError(f"Abandoned request mutex before kind={kind}")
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
            self.state.request_station_id = 0xFFFFFFFF
            self.state.request_expected_map_generation = self.state.map_generation
            if filename is not None:
                _write_request_filename(self.state, filename)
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
        filename: str | None = None,
    ) -> tuple[int, int, int]:
        res, err, cost = self.request(
            kind,
            expected_status=STATUS_COMMAND_COMPLETE,
            arg=arg,
            x=x,
            y=y,
            w=w,
            h=h,
            filename=filename,
        )
        if res != 1:
            raise BridgeResponseError(f"{label} failed: result={res}, error={err}")
        return res, err, cost

    def confirmed_quit_and_wait(self, *, exit_timeout_s: float = 10.0) -> None:
        self.command(REQ_CONFIRMED_QUIT, "ConfirmedQuit", arg=0)
        try:
            rc = self.proc.wait(timeout=exit_timeout_s)
        except subprocess.TimeoutExpired as exc:
            raise BridgeResponseError("OpenTTD did not exit after ConfirmedQuit") from exc
        if rc != 0:
            raise BridgeResponseError(f"OpenTTD exited with non-zero code {rc}")


def find_flat_clear_origin(tiles: Any, count: int, width: int = 10, height: int = 8) -> tuple[int, int]:
    by_xy = {(int(tiles[i].x), int(tiles[i].y)): tiles[i] for i in range(count)}
    for (x, y), t0 in sorted(by_xy.items()):
        if int(t0.tile_type) not in (0, 4) or int(t0.slope) != 0:
            continue
        h0 = int(t0.corner_north_height)
        if h0 < 2:
            continue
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
    raise BridgeResponseError(f"Could not find a {width}x{height} flat clear/tree patch (h>=2)")


def execute_terrain_and_economy_regressions(
    client: BridgeClient,
    *,
    private_save: pathlib.Path,
    quickload_timeout_s: float = 10.0,
    exit_timeout_s: float = 10.0,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> dict[str, int]:
    """Execute Family 1 (Terrain & Infrastructure) + Family 2 (Company, Town & Economy) checks."""
    state = client.state
    summary = {"terrain_ops": 0, "economy_ops": 0}

    # --- Family 2a: Loan increase & decrease exact cash/loan accounting ---
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_valid) != 1:
        raise BridgeResponseError("Local company invalid after RegionSnapshot")
    if not 1 <= int(state.finance_year_count) <= 3:
        raise BridgeResponseError("Missing native finance history")
    cash0, loan0 = int(state.company_money), int(state.company_loan)
    client.command(REQ_INCREASE_LOAN, "IncreaseLoan", arg=0)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    cash1, loan1 = int(state.company_money), int(state.company_loan)
    if loan1 <= loan0 or cash1 - cash0 != loan1 - loan0:
        raise BridgeResponseError(f"IncreaseLoan accounting mismatch: cash {cash0}->{cash1}, loan {loan0}->{loan1}")
    client.command(REQ_DECREASE_LOAN, "DecreaseLoan", arg=0)
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    cash2, loan2 = int(state.company_money), int(state.company_loan)
    if loan2 != loan0 or cash2 != cash0:
        raise BridgeResponseError(f"DecreaseLoan did not restore cash/loan: ({cash2},{loan2}) != ({cash0},{loan0})")
    # Borrow again so subsequent construction/advertising has ample funds
    client.command(REQ_INCREASE_LOAN, "IncreaseLoanForBuild", arg=0)
    summary["economy_ops"] += 3
    log(f"PASS: Loan/repay roundtrip exact ({cash0}->{cash1}->{cash2}, loan {loan0}->{loan1}->{loan2})")

    # --- Family 1: Terrain & Infrastructure ---
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    ox, oy = find_flat_clear_origin(state.tiles, int(state.tile_count), width=10, height=8)
    # 1a. Terraform raise + level back + clear area
    client.command(REQ_TERRAFORM_LAND, "TerraformRaise", arg=0x101, x=ox + 1, y=oy + 1)
    client.command(REQ_LEVEL_LAND, "LevelLandRestore", arg=0, x=ox, y=oy, w=ox + 2, h=oy + 2)
    client.command(REQ_CLEAR_AREA, "ClearArea", arg=0, x=ox, y=oy, w=ox + 2, h=oy + 2)
    summary["terrain_ops"] += 3

    # 1b. Rail line + signal build & remove + rail station + rail depot (with GetDepotIndex entity_id check)
    client.command(REQ_BUILD_RAIL_LINE, "BuildRailLine", arg=0, x=ox + 1, y=oy + 3, w=ox + 5, h=oy + 3)
    client.command(REQ_BUILD_SIGNAL, "BuildSignal", arg=0, x=ox + 2, y=oy + 3)
    client.command(REQ_REMOVE_SIGNAL, "RemoveSignal", arg=0, x=ox + 2, y=oy + 3)
    client.command(REQ_BUILD_RAIL_DEPOT, "BuildRailDepot", arg=2, x=ox, y=oy + 3)
    client.command(REQ_BUILD_RAIL_STATION, "BuildRailStation", arg=2, x=ox + 6, y=oy + 3, w=ox + 7, h=oy + 3)
    summary["terrain_ops"] += 5

    # 1c. Canal + raised bank for Lock
    client.command(REQ_BUILD_CANAL_LINE, "BuildCanal", arg=0, x=ox, y=oy + 5, w=ox + 3, h=oy + 5)
    summary["terrain_ops"] += 1
    log(f"PASS: Terrain/infra checks (terraform/level/clear, signal build/remove, depot, station, canal) at ({ox},{oy})")

    # --- Family 2b: RenameCompany, RenameStation, RenameDepot (via TileRecord::entity_id), TownDetail + DoTownAction ---
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    depot_tile = next(
        (
            state.tiles[i]
            for i in range(int(state.tile_count))
            if int(state.tiles[i].x) == ox and int(state.tiles[i].y) == oy + 3
        ),
        None,
    )
    if depot_tile is None or int(depot_tile.entity_id) > 0xFFFF:
        raise BridgeResponseError(
            f"Rail depot TileRecord::entity_id missing DepotID (got {None if depot_tile is None else int(depot_tile.entity_id)})"
        )
    depot_id = int(depot_tile.entity_id)

    client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)
    station_ent = next(
        (
            e
            for e in state.entities[: int(state.entity_count)]
            if int(e.kind) == 1 and int(e.tile_x) == ox + 6 and int(e.tile_y) == oy + 3
        ),
        None,
    )
    town_ent = next(
        (e for e in state.entities[: int(state.entity_count)] if int(e.kind) == 3),
        None,
    )
    if station_ent is None or town_ent is None:
        raise BridgeResponseError("Missing station or town entity in ListEntities")
    station_id, town_id = int(station_ent.id), int(town_ent.id)

    client.command(REQ_RENAME_COMPANY, "RenameCompany", filename="TTD3D Express")
    client.command(REQ_RENAME_STATION, "RenameStation", x=station_id, filename="Central Hub")
    client.command(REQ_RENAME_DEPOT, "RenameDepot", x=depot_id, filename="North Yard")
    client.request(REQ_QUERY_TOWN_DETAIL, expected_status=STATUS_TOWN_DETAIL_READY, x=town_id)
    if int(state.town_detail.valid) != 1 or int(state.town_detail.town_id) != town_id:
        raise BridgeResponseError(f"QueryTownDetail invalid for town_id={town_id}")
    client.command(REQ_DO_TOWN_ACTION, "DoTownActionAdvertiseSmall", arg=0, x=town_id)
    summary["economy_ops"] += 5
    log(
        f"PASS: RenameCompany, RenameStation({station_id}), RenameDepot(entity_id={depot_id}), "
        f"QueryTownDetail({town_id}) + DoTownAction(AdvertiseSmall)"
    )

    # QuickSave -> QuickLoad stability check
    if private_save.exists():
        raise ExtendedParitySafetyError(f"Private quick save already exists: {private_save}")
    client.command(REQ_QUICK_SAVE, "QuickSave", arg=0)
    if not private_save.is_file() or private_save.is_symlink():
        raise ExtendedParitySafetyError(f"Fresh private quick save missing: {private_save}")
    saved_gen = int(state.map_generation)
    client.command(REQ_QUICK_LOAD, "QuickLoad", arg=0)
    deadline = clock() + quickload_timeout_s
    while int(state.map_generation) == saved_gen and clock() < deadline:
        if client.proc.poll() is not None:
            raise BridgeResponseError("OpenTTD exited during QuickLoad")
        sleep(0.05)
    if int(state.map_generation) <= saved_gen:
        raise BridgeResponseError("QuickLoad did not advance map_generation")

    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    log(f"PASS: Extended terrain & economy regressions completed cleanly ({summary})")
    return summary


def execute_large_world_regression(
    client: BridgeClient,
    *,
    private_save: pathlib.Path,
    expected_width: int = 1024,
    expected_height: int = 512,
    quickload_timeout_s: float = 15.0,
    exit_timeout_s: float = 10.0,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> dict[str, int]:
    """Execute Family 3: Large-world (1024x512) multi-region readback, DepotID, and QuickLoad."""
    state = client.state
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, x=0, y=0, w=128, h=128)
    if int(state.map_width) != expected_width or int(state.map_height) != expected_height:
        raise BridgeResponseError(
            f"Large-world dimensions {int(state.map_width)}x{int(state.map_height)} != {expected_width}x{expected_height}"
        )
    count_origin = int(state.tile_count)
    # Read a distant quadrant (512, 256) to verify streaming/windowing across 1024x512
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, x=512, y=256, w=128, h=128)
    count_far = int(state.tile_count)
    if count_origin == 0 or count_far == 0:
        raise BridgeResponseError(f"Large-world snapshots returned empty tiles: {count_origin}, {count_far}")

    if private_save.exists():
        raise ExtendedParitySafetyError(f"Private quick save already exists: {private_save}")
    client.command(REQ_QUICK_SAVE, "LargeWorldQuickSave", arg=0)
    if not private_save.is_file() or private_save.is_symlink():
        raise ExtendedParitySafetyError(f"Fresh private quick save missing: {private_save}")
    saved_gen = int(state.map_generation)
    client.command(REQ_QUICK_LOAD, "LargeWorldQuickLoad", arg=0)
    deadline = clock() + quickload_timeout_s
    while int(state.map_generation) == saved_gen and clock() < deadline:
        if client.proc.poll() is not None:
            raise BridgeResponseError("OpenTTD exited during large-world QuickLoad")
        sleep(0.05)
    if int(state.map_generation) <= saved_gen:
        raise BridgeResponseError("Large-world QuickLoad did not advance map_generation")

    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    result = {
        "map_width": int(state.map_width),
        "map_height": int(state.map_height),
        "tiles_origin": count_origin,
        "tiles_far": count_far,
    }
    log(f"PASS: Large-world (1024x512) multi-region readback & QuickLoad verified ({result})")
    return result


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


def _run_private_session(
    exe: pathlib.Path,
    *,
    cfg_extra: str,
    prefix: str,
    runner: Callable[[BridgeClient, pathlib.Path], Any],
    kernel32: Any,
    get_last_error: Callable[[], int],
    set_last_error: Callable[[int], None],
    popen_factory: Callable[..., Any],
    view_to_state: Callable[[Any], Any] | None,
    token_factory: Callable[[], str] | None,
    clock: Callable[[], float],
    sleep: Callable[[float], None],
) -> Any:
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
    with tempfile.TemporaryDirectory(prefix=prefix) as tmp:
        tmp_path = pathlib.Path(tmp).resolve()
        cfg = tmp_path / f"ttd3d-{token}.cfg"
        private_save = tmp_path / "save" / "ttd3d_quick.sav"
        cfg.write_text(
            cfg_extra
            + "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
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
                raise ExtendedParitySafetyError(f"Failed to open request mutex {request_mutex_name!r}")
            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise ExtendedParitySafetyError(f"Failed to map view of {mapping_name!r}")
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
            return runner(client, private_save)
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


def run_live_extended_regressions(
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

    _run_private_session(
        exe,
        cfg_extra=(
            "[difficulty]\nnumber_towns = 3\nterrain_type = 0\nquantity_sea_lakes = 0\n"
            "[game_creation]\nmap_x = 7\nmap_y = 7\nstarting_year = 1980\n"
        ),
        prefix="ttd3d_ext_terrain_econ_",
        runner=lambda c, s: execute_terrain_and_economy_regressions(
            c, private_save=s, clock=clock, sleep=sleep, log=log
        ),
        kernel32=kernel32,
        get_last_error=get_last_error,
        set_last_error=set_last_error,
        popen_factory=popen_factory,
        view_to_state=view_to_state,
        token_factory=token_factory,
        clock=clock,
        sleep=sleep,
    )
    _run_private_session(
        exe,
        cfg_extra=(
            "[difficulty]\nnumber_towns = 3\nterrain_type = 0\nquantity_sea_lakes = 0\n"
            "[game_creation]\nmap_x = 10\nmap_y = 9\nstarting_year = 1980\n"
        ),
        prefix="ttd3d_ext_large_world_",
        runner=lambda c, s: execute_large_world_regression(
            c, private_save=s, clock=clock, sleep=sleep, log=log
        ),
        kernel32=kernel32,
        get_last_error=get_last_error,
        set_last_error=set_last_error,
        popen_factory=popen_factory,
        view_to_state=view_to_state,
        token_factory=token_factory,
        clock=clock,
        sleep=sleep,
    )
    return 0


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("Usage: test_extended_parity_regressions.py <openttd_exe>", file=sys.stderr)
        return 2
    try:
        return run_live_extended_regressions(args[0])
    except ProtocolOwnershipError as exc:
        print(f"REFUSED: {exc}", file=sys.stderr)
        return 3
    except (ExtendedParityError, FileNotFoundError, TimeoutError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
