#!/usr/bin/env python3
"""Fixed-path, private-IPC live verification harness for Phase A (p168) & Phase B (p169).

Verifies #148 native quotes, tram drive-through road stops, and Protocol-169 Tier 1
commands (RequestKind 145..157) live against the single fixed Shipping OpenTTD executable
without disturbing any existing production bridge session.
"""

from __future__ import annotations

import argparse
import ctypes
import os
import pathlib
import struct
import re
import secrets
import subprocess
import sys
import tempfile
import time
from typing import Any, Callable

FIXED_OPENTTD_EXE = pathlib.Path(r"D:\Projects\ttd3d\dist\Windows\OpenTTD\openttd.exe")

MAPPING_NAME_V168 = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService"
REQUEST_MUTEX_V168 = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService.RequestMutex"
SERVER_MUTEX_V168 = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService.ServerMutex"

MAPPING_NAME_V169 = r"Local\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1"
REQUEST_MUTEX_V169 = r"Local\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1.RequestMutex"
SERVER_MUTEX_V169 = r"Local\TTD3D.OpenTTD.16.0-RC2.v171.CommandParity1.ServerMutex"

EXPECTED_MAGIC = 0x33445454  # "TTD3"
VERSION_V168 = 168
VERSION_V169 = 171

REQUEST_FLAG_QUOTE_ONLY = 1 << 16
REQUEST_FLAG_JOIN_ADJACENT = 1 << 17
REQUEST_FLAG_REMOVE_ROAD = 1 << 18
REQUEST_FLAG_DIAGONAL = 1 << 19
ROAD_STOP_DRIVE_THROUGH_FLAG = 1 << 3

FILE_MAP_READ = 0x0004
FILE_MAP_ALL_ACCESS = 0xF001F
SYNCHRONIZE = 0x00100000
MUTEX_MODIFY_STATE = 0x00000001
WAIT_OBJECT_0 = 0x00000000
WAIT_ABANDONED = 0x00000080
ERROR_ALREADY_EXISTS = 183
ERROR_FILE_NOT_FOUND = 2

# Existing RequestKind values (src/ttd3d_bridge_protocol.h).
REQ_REGION_SNAPSHOT = 1
REQ_BUILD_SINGLE_RAIL = 2
REQ_REMOVE_SINGLE_RAIL = 3
REQ_BUILD_SINGLE_ROAD = 4
REQ_REMOVE_SINGLE_ROAD = 5
REQ_BUILD_RAIL_LINE = 6
REQ_REMOVE_RAIL_LINE = 7
REQ_BUILD_RAIL_STATION = 10
REQ_REMOVE_RAIL_STATION = 11
REQ_INCREASE_LOAN = 20
REQ_BUILD_RAIL_DEPOT = 22
REQ_BUY_TRAIN = 23
REQ_INSERT_STATION_ORDER = 24
REQ_START_STOP_VEHICLE = 25
REQ_BUILD_ROAD_DEPOT = 28
REQ_BUY_ROAD_VEHICLE = 29
REQ_BUILD_ROAD_STOP = 30
REQ_FLEET_SNAPSHOT = 32
REQ_LIST_ENTITIES = 46
REQ_BUILD_AIRPORT = 47
REQ_BUILD_RAIL_WAYPOINT = 79
REQ_REMOVE_RAIL_WAYPOINT = 80
REQ_CONFIRMED_QUIT = 131

# Protocol-169 Tier 1 RequestKind values (145..157).
REQ_REMOVE_ROAD_STOP = 145
REQ_BUILD_BUOY = 146
REQ_BUILD_ROAD_WAYPOINT = 147
REQ_REMOVE_ROAD_WAYPOINT = 148
REQ_RENAME_STATION = 149
REQ_RENAME_DEPOT = 150
REQ_CLONE_ORDER = 151
REQ_FORCE_TRAIN_PROCEED = 152
REQ_TURN_ROAD_VEHICLE = 153
REQ_OPEN_CLOSE_AIRPORT = 154
REQ_MASS_START_STOP = 155
REQ_DEPOT_MASS_SELL = 156
REQ_BUILD_OBJECT_AREA = 157

CLONE_MODE_SHARE = 0
CLONE_MODE_COPY = 1
CLONE_MODE_UNSHARE = 2

OBJECT_OWNED_LAND = 3
STATUS_COMMAND_COMPLETE = 4


class ParityHarnessError(RuntimeError):
    """Base error for Phase A/B parity verification failures."""


class ParitySafetyError(ParityHarnessError):
    """Raised when an executable path or private IPC safety precondition fails."""


class ParityBridgeError(ParityHarnessError):
    """Raised when a bridge header, response, or command outcome is invalid."""


def protocol_base_names(version: int) -> tuple[str, str, str]:
    if version == VERSION_V168:
        return MAPPING_NAME_V168, REQUEST_MUTEX_V168, SERVER_MUTEX_V168
    if version == VERSION_V169:
        return MAPPING_NAME_V169, REQUEST_MUTEX_V169, SERVER_MUTEX_V169
    raise ParitySafetyError(f"Unsupported bridge protocol version: {version}")


def private_names(token: str, *, version: int = VERSION_V169) -> tuple[str, str, str]:
    if not isinstance(token, str) or re.fullmatch(r"[0-9a-f]{32}", token) is None:
        raise ParitySafetyError("Instance token must be exactly 32 lowercase hexadecimal characters")
    mapping, req_mutex, srv_mutex = protocol_base_names(version)
    suffix = ".Test." + token
    return mapping + suffix, req_mutex + suffix, srv_mutex + suffix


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
        raise ParitySafetyError("Executable path must be a non-empty path")
    raw_path = pathlib.Path(exe_arg)
    if not raw_path.is_absolute():
        raise ParitySafetyError(
            f"Refusing relative executable path {str(exe_arg)!r}; required exact path {expected_exe}"
        )
    if _norm_windows_path(raw_path) != _norm_windows_path(expected_exe):
        raise ParitySafetyError(
            f"Refusing non-canonical openttd.exe path {str(exe_arg)!r}; required {expected_exe}"
        )
    resolved_expected = _norm_windows_path(expected_exe.resolve(strict=False))
    resolved_candidate = _norm_windows_path(raw_path.resolve(strict=False))
    if resolved_candidate != resolved_expected:
        raise ParitySafetyError(
            f"Refusing redirected executable path {str(exe_arg)!r} -> {resolved_candidate!r}"
        )
    if require_exists:
        if raw_path.is_symlink():
            raise ParitySafetyError(f"Refusing symlink executable: {raw_path}")
        if not raw_path.is_file():
            raise FileNotFoundError(f"openttd.exe not found: {raw_path}")
    return expected_exe


def _configure_kernel32(kernel32: Any) -> None:
    if not isinstance(kernel32, ctypes.WinDLL):
        return
    kernel32.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.OpenFileMappingW.restype = ctypes.c_void_p
    kernel32.MapViewOfFile.argtypes = [
        ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t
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
    mapping_name: str,
    server_mutex_name: str,
    request_mutex_name: str,
    get_last_error: Callable[[], int] = lambda: ctypes.get_last_error(),
    set_last_error: Callable[[int], None] = lambda value: ctypes.set_last_error(value),
) -> None:
    """Refuse to proceed if any target bridge mutex or shared memory mapping already exists."""
    set_last_error(0)
    server_mutex = kernel32.CreateMutexW(None, False, server_mutex_name)
    last_err = get_last_error()
    if not server_mutex:
        raise ParitySafetyError(
            f"Failed to probe server mutex {server_mutex_name!r} (Win32 error {last_err})"
        )
    try:
        if last_err == ERROR_ALREADY_EXISTS:
            raise ParitySafetyError(
                f"Existing bridge server mutex {server_mutex_name!r} detected; refusing to share session"
            )
    finally:
        kernel32.CloseHandle(server_mutex)

    set_last_error(0)
    existing_mapping = kernel32.OpenFileMappingW(FILE_MAP_READ, False, mapping_name)
    mapping_error = get_last_error()
    if existing_mapping:
        kernel32.CloseHandle(existing_mapping)
        raise ParitySafetyError(
            f"Existing shared memory mapping {mapping_name!r} detected; refusing to share session"
        )
    if mapping_error != ERROR_FILE_NOT_FOUND:
        raise ParitySafetyError(f"Cannot establish mapping absence (Win32 error {mapping_error})")

    set_last_error(0)
    existing_req = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    req_error = get_last_error()
    if existing_req:
        kernel32.CloseHandle(existing_req)
        raise ParitySafetyError(
            f"Existing request mutex {request_mutex_name!r} detected; refusing to share session"
        )
    if req_error != ERROR_FILE_NOT_FOUND:
        raise ParitySafetyError(f"Cannot establish request mutex absence (Win32 error {req_error})")


def validate_bridge_header(
    state: Any,
    *,
    expected_magic: int = EXPECTED_MAGIC,
    expected_version: int = VERSION_V169,
) -> int:
    if expected_version != VERSION_V169:
        raise ParityBridgeError("Only protocol 171 matches this harness layout")
    if int(state.magic) != expected_magic:
        raise ParityBridgeError(
            f"Bridge magic mismatch: got 0x{int(state.magic):08X}, expected 0x{expected_magic:08X}"
        )
    if int(state.version) != expected_version:
        raise ParityBridgeError(
            f"Bridge version mismatch: got {int(state.version)}, expected {expected_version}"
        )
    epoch = int(state.server_epoch)
    if epoch <= 0:
        raise ParityBridgeError(f"Invalid server_epoch={epoch}")
    if int(state.map_generation) <= 0:
        raise ParityBridgeError(f"Invalid map_generation={int(state.map_generation)}")
    return epoch


def pack_rail_arg(track: int, rail_type: int = 0, *, quote_only: bool = False) -> int:
    if not (0 <= track < 6) or not (0 <= rail_type < 64):
        raise ParitySafetyError(f"Invalid rail arg: track={track}, rail_type={rail_type}")
    return track | (rail_type << 8) | (REQUEST_FLAG_QUOTE_ONLY if quote_only else 0)


def pack_road_arg(axis: int, road_type: int = 0, *, quote_only: bool = False) -> int:
    if axis not in (0, 1) or not (0 <= road_type < 64):
        raise ParitySafetyError(f"Invalid road arg: axis={axis}, road_type={road_type}")
    return axis | (road_type << 8) | (REQUEST_FLAG_QUOTE_ONLY if quote_only else 0)


def pack_build_road_stop_arg(
    *, is_truck: bool = False, direction: int = 0, is_drive_through: bool = False,
    road_type: int = 0, quote_only: bool = False,
) -> int:
    if not (0 <= direction < 4) or not (0 <= road_type < 64):
        raise ParitySafetyError(f"Invalid road stop arg: direction={direction}, road_type={road_type}")
    return (
        (1 if is_truck else 0)
        | (direction << 1)
        | (ROAD_STOP_DRIVE_THROUGH_FLAG if is_drive_through else 0)
        | (road_type << 8)
        | (REQUEST_FLAG_QUOTE_ONLY if quote_only else 0)
    )


def pack_remove_road_stop_arg(
    *, is_truck: bool = False, remove_road: bool = False, quote_only: bool = False,
) -> int:
    return (
        (1 if is_truck else 0)
        | (REQUEST_FLAG_REMOVE_ROAD if remove_road else 0)
        | (REQUEST_FLAG_QUOTE_ONLY if quote_only else 0)
    )


def pack_road_waypoint_arg(axis: int, *, adjacent: bool = False, quote_only: bool = False) -> int:
    if axis not in (0, 1):
        raise ParitySafetyError(f"Invalid road waypoint axis={axis}")
    return (
        axis
        | (REQUEST_FLAG_JOIN_ADJACENT if adjacent else 0)
        | (REQUEST_FLAG_QUOTE_ONLY if quote_only else 0)
    )


def pack_clone_order_arg(source_vehicle_id: int, mode: int) -> int:
    if not (0 <= source_vehicle_id <= 0xFFFF) or mode not in (CLONE_MODE_SHARE, CLONE_MODE_COPY, CLONE_MODE_UNSHARE):
        raise ParitySafetyError(f"Invalid clone order arg: src={source_vehicle_id}, mode={mode}")
    return source_vehicle_id | (mode << 16)


def pack_mass_start_stop_arg(*, do_start: bool, vehicle_list_window: bool, vehicle_type: int) -> int:
    if not (0 <= vehicle_type < 4):
        raise ParitySafetyError(f"Invalid vehicle_type={vehicle_type}")
    return (1 if do_start else 0) | (2 if vehicle_list_window else 0) | (vehicle_type << 8)


def pack_object_area_arg(
    object_type: int, *, view: int = 0, diagonal: bool = False, quote_only: bool = False,
) -> int:
    if not (0 <= object_type <= 0xFFFF) or not (0 <= view < 16):
        raise ParitySafetyError(f"Invalid object arg: type={object_type}, view={view}")
    return (
        object_type
        | (view << 20)
        | (REQUEST_FLAG_DIAGONAL if diagonal else 0)
        | (REQUEST_FLAG_QUOTE_ONLY if quote_only else 0)
    )


def _load_shared_state_type() -> Any:
    tools_dir = str(pathlib.Path(__file__).resolve().parent)
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    import ttd3d_bridge_smoke as bs  # noqa: PLC0415
    return bs.SharedState


class ParityBridgeClient:
    """Minimal mutex-guarded bridge request client for offline mock and live runs."""

    def __init__(
        self,
        state: Any,
        kernel32: Any,
        mutex: Any,
        *,
        expected_epoch: int,
        proc: Any = None,
        timeout_s: float = 15.0,
        clock: Callable[[], float] = time.monotonic,
        sleep: Callable[[float], None] = time.sleep,
    ):
        self.state = state
        self.kernel32 = kernel32
        self.mutex = mutex
        self.expected_epoch = expected_epoch
        self.proc = proc
        self.timeout_s = timeout_s
        self.clock = clock
        self.sleep = sleep
        self.sequence = max(0, int(state.request_sequence))

    def send(
        self,
        kind: int,
        *,
        x: int = 0,
        y: int = 0,
        width: int = 0,
        height: int = 0,
        argument: int = 0,
        station_id: int = 0xFFFFFFFF,
        text: str | None = None,
        require_success: bool = True,
        is_query: bool = False,
    ) -> dict[str, int]:
        wait_res = self.kernel32.WaitForSingleObject(self.mutex, int(self.timeout_s * 1000))
        if wait_res not in (WAIT_OBJECT_0, WAIT_ABANDONED):
            raise ParityBridgeError(f"Failed to acquire request mutex (wait={wait_res})")
        try:
            self.sequence += 1
            seq = self.sequence
            self.state.request_kind = kind
            self.state.request_x = x
            self.state.request_y = y
            self.state.request_width = width
            self.state.request_height = height
            self.state.request_argument = argument
            if hasattr(self.state, "request_station_id"):
                self.state.request_station_id = station_id
            if text is not None and hasattr(self.state, "request_filename"):
                self.state.request_filename = text.encode("utf-8")
            self.state.request_sequence = seq
            deadline = self.clock() + self.timeout_s
            while int(self.state.response_sequence) != seq:
                if self.proc is not None and self.proc.poll() is not None:
                    raise ParityBridgeError(f"OpenTTD exited during kind={kind} seq={seq}: rc={self.proc.returncode}")
                if self.clock() > deadline:
                    raise ParityBridgeError(f"Timeout waiting for kind={kind} seq={seq}")
                self.sleep(0.005)
            if int(self.state.server_epoch) != self.expected_epoch:
                raise ParityBridgeError(
                    f"Server epoch changed during request: {int(self.state.server_epoch)} != {self.expected_epoch}"
                )
            result = int(self.state.command_result)
            cost = int(self.state.command_cost)
            cash = int(getattr(self.state, "company_money", 0))
            if not is_query and require_success and result != 1:
                raise ParityBridgeError(
                    f"Command kind={kind} failed (result={result}, cost={cost}, error={int(self.state.command_error)})"
                )
            return {"seq": seq, "kind": kind, "result": result, "cost": cost, "cash": cash}
        finally:
            self.kernel32.ReleaseMutex(self.mutex)


def find_live_sites(client: ParityBridgeClient) -> tuple[tuple[int, int], tuple[int, int]]:
    """Discover a 14x14 flat clear patch and a water tile from a live RegionSnapshot."""
    client.send(REQ_REGION_SNAPSHOT, x=0, y=0, width=128, height=128, is_query=True)
    count = int(client.state.tile_count)
    clear_flat: set[tuple[int, int]] = set()
    water_tiles: set[tuple[int, int]] = set()
    for i in range(count):
        t = client.state.tiles[i]
        tx, ty = int(t.x), int(t.y)
        tt = int(t.tile_type)
        sl = int(t.slope)
        if tt in (0, 4) and sl == 0:
            clear_flat.add((tx, ty))
        elif tt == 6 and sl == 0:
            water_tiles.add((tx, ty))

    land_origin: tuple[int, int] | None = None
    for y in range(4, 112):
        for x in range(4, 112):
            if all((x + dx, y + dy) in clear_flat for dy in range(12) for dx in range(12)):
                land_origin = (x, y)
                break
        if land_origin is not None:
            break
    if land_origin is None:
        raise ParityBridgeError("Could not find a 12x12 flat clear/tree land patch for live parity tests")

    water_site: tuple[int, int] | None = None
    for wx, wy in sorted(water_tiles):
        if 2 <= wx <= 125 and 2 <= wy <= 125 and all(
            (wx + dx, wy + dy) in water_tiles for dx in (-1, 0, 1) for dy in (-1, 0, 1)
        ):
            water_site = (wx, wy)
            break
    if water_site is None:
        if not water_tiles:
            raise ParityBridgeError("Could not find any flat water tile for BuildBuoy live test")
        water_site = next(iter(sorted(water_tiles)))
    return land_origin, water_site


def verify_aircraft_and_ship_depots(client: ParityBridgeClient, *, x: int, y: int) -> list[dict[str, int]]:
    client.send(12, argument=1)
    client.send(REQ_REGION_SNAPSHOT, x=0, y=0, width=128, height=128, is_query=True)
    water = {(int(t.x), int(t.y)) for t in client.state.tiles[:client.state.tile_count] if t.tile_type == 6 and t.slope == 0}
    used = set()
    for axis in (0, 1):
        dx, dy = (1, 0) if axis == 0 else (0, 1)
        pair = next(((a,b) for a,b in sorted(water) if (a+dx,b+dy) in water and not ({(a,b),(a+dx,b+dy)} & used)), None)
        if pair is None:
            raise ParityBridgeError(f"No water pair for depot axis {axis}")
        client.send(41, x=pair[0], y=pair[1], argument=axis)
        client.send(REQ_REGION_SNAPSHOT, x=0, y=0, width=128, height=128, is_query=True)
        by_xy = {(int(t.x),int(t.y)): t for t in client.state.tiles[:client.state.tile_count]}
        a, b = by_xy[pair], by_xy[(pair[0]+dx,pair[1]+dy)]
        if a.tile_type != 6 or b.tile_type != 6 or (a.reserved & 7) != 3 or (b.reserved & 7) != 3 or a.entity_id != b.entity_id or any(((t.reserved >> 5) & 1) != axis for t in (a,b)):
            raise ParityBridgeError(f"Ship depot axis {axis} metadata mismatch: {[(t.x,t.y,t.reserved,t.entity_id) for t in (a,b)]}")
        used.update(((pair[0],pair[1]),(pair[0]+dx,pair[1]+dy)))
        print(f"PASS: ship depot axis={axis} halves={(pair,(pair[0]+dx,pair[1]+dy))} id={a.entity_id} reserved={(a.reserved,b.reserved)}", flush=True)
    client.send(47, x=x, y=y, argument=0)
    client.send(REQ_REGION_SNAPSHOT, x=x, y=y, width=8, height=8, is_query=True)
    airport_tiles = [(int(t.x), int(t.y)) for t in client.state.tiles[:client.state.tile_count] if t.tile_type == 5 and t.station_type == 1]
    client.send(REQ_FLEET_SNAPSHOT, is_query=True)
    engines = [(int(e.id), bytes(e.name).decode("utf-8", "replace")) for e in client.state.engines[:client.state.engine_count] if e.vehicle_type == 3]
    if not engines or not airport_tiles:
        raise ParityBridgeError("Airport/aircraft catalog unavailable")
    for kind in ("plane", "helicopter"):
        candidates = [(eid,name) for eid,name in engines if ("helicopter" in name.lower()) == (kind == "helicopter")]
        if not candidates:
            if kind == "helicopter":
                print(f"SKIP: no helicopter identified in available native catalog: {engines}", flush=True)
                continue
            raise ParityBridgeError("No regular aircraft catalog entry")
        bought = False
        before = {int(v.id) for v in client.state.vehicles[:client.state.vehicle_count] if v.vehicle_type == 3}
        for eid,name in candidates:
            for tx,ty in airport_tiles:
                result = client.send(48, x=tx, y=ty, argument=eid, require_success=False)
                if result["result"] == 1:
                    bought = True
                    break
            if bought:
                break
        if not bought:
            if kind == "helicopter":
                print("SKIP: available helicopter could not use this airport", flush=True)
                continue
            raise ParityBridgeError("Unable to purchase regular aircraft")
        client.send(REQ_FLEET_SNAPSHOT, is_query=True)
        aircraft = [v for v in client.state.vehicles[:client.state.vehicle_count] if v.vehicle_type == 3]
        new = [v for v in aircraft if int(v.id) not in before]
        primary = {int(d.id) for d in client.state.vehicle_details[:client.state.vehicle_detail_count]}
        if len(new) != 1 or int(new[0].id) not in primary or any(int(v.id) not in primary for v in aircraft):
            raise ParityBridgeError(f"{kind} fleet includes unexpected aircraft parts: new={[v.id for v in new]}, fleet={[v.id for v in aircraft]}, primary={primary}")
        print(f"PASS: {kind} {name} published exactly one primary aircraft id={new[0].id}", flush=True)
    return [{"kind": 1}]


def verify_dock_quote_metadata(client: ParityBridgeClient, *, x: int, y: int, large: bool = False) -> list[dict[str, int]]:
    if large:
        client.send(REQ_REGION_SNAPSHOT, x=2048, y=0, width=128, height=64, is_query=True)
        if (int(client.state.map_width), int(client.state.map_height)) != (4096, 64):
            raise ParityBridgeError(f"Expected 4096x64 map, got {(client.state.map_width, client.state.map_height)}")
    client.send(12, argument=1)  # Freeze the disposable world for exact no-mutation checks.
    region_x, region_y, region_width, region_height = (x, 0, 128, 64) if large else (0, 0, 128, 128)
    def snapshot():
        client.send(REQ_REGION_SNAPSHOT, x=region_x, y=region_y, width=region_width, height=region_height, is_query=True)
        return (int(client.state.company_money), tuple((t.x,t.y,t.tile_type,t.slope,t.owner,t.corner_north_height,t.corner_east_height,t.corner_south_height,t.corner_west_height,t.road_bits,t.station_type,t.entity_id) for t in client.state.tiles[:client.state.tile_count]))
    selected = None
    for region_x in (range(2048, 3969, 128) if large else (0,)):
        before = snapshot()
        tiles = {(int(t.x), int(t.y)): (int(t.tile_type), int(t.slope)) for t in client.state.tiles[:client.state.tile_count]}
        candidates = [(a,b) for (a,b),(kind,slope) in tiles.items() if kind == 0 and slope != 0 and region_x + 1 < a < region_x + region_width - 2 and 1 < b < region_height - 2 and any(tiles.get((a+dx,b+dy),(-1,))[0] == 6 and tiles.get((a+2*dx,b+2*dy),(-1,))[0] == 6 for dx,dy in ((-1,0),(0,1),(1,0),(0,-1)))]
        for shore in candidates:
            result = client.send(40, x=shore[0], y=shore[1], argument=REQUEST_FLAG_QUOTE_ONLY, require_success=False)
            payload = int(client.state.command_sign_id)
            if snapshot() != before:
                raise ParityBridgeError("dock quote mutated cash or map")
            if result["result"] == 1 and payload & (1 << 30) and payload & 4095 == shore[0] and (payload >> 12) & 4095 == shore[1]:
                selected = shore, payload, result["cost"]
                break
        if selected is not None:
            break
    if selected is None:
        raise ParityBridgeError(f"no valid direct shore quote in region {region_x}")
    shore, payload, cost = selected
    if large and shore[0] <= 2047:
        raise ParityBridgeError(f"Large-map shore does not exceed 11-bit range: {shore}")
    direction = (payload >> 24) & 3
    dx, dy = ((-1,0),(0,1),(1,0),(0,-1))[direction]
    water = (shore[0]+dx, shore[1]+dy)
    if tiles.get(water, (-1,))[0] != 6:
        raise ParityBridgeError(f"quoted water direction points away from water: {shore} -> {water}")
    before = snapshot()
    snapped = client.send(40, x=water[0], y=water[1], argument=REQUEST_FLAG_QUOTE_ONLY, require_success=False)
    snap_payload = int(client.state.command_sign_id)
    if snapshot() != before or snapped["result"] != 1 or snap_payload != payload or snapped["cost"] != cost:
        raise ParityBridgeError(f"snapped quote mismatch: direct={payload:#x}/{cost}, snapped={snap_payload:#x}/{snapped}")
    invalid = client.send(40, x=-1, y=-1, argument=REQUEST_FLAG_QUOTE_ONLY, require_success=False)
    if invalid["result"] != 0 or int(client.state.command_sign_id) != 0xFFFFFFFF or snapshot() != before:
        raise ParityBridgeError("invalid quote did not reset payload without mutation")
    built = client.send(40, x=water[0], y=water[1])
    if built["cost"] != cost:
        raise ParityBridgeError(f"dock execution cost {built['cost']} differs from quote {cost}")
    client.send(REQ_REGION_SNAPSHOT, x=region_x, y=region_y, width=region_width, height=region_height, is_query=True)
    result = {(int(t.x), int(t.y)): t for t in client.state.tiles[:client.state.tile_count]}
    a, b = result[shore], result[water]
    if a.tile_type != 5 or a.station_type != 5 or a.reserved != direction or b.tile_type != 5 or b.station_type != 5 or a.entity_id != b.entity_id:
        raise ParityBridgeError(f"built dock does not match quote: shore={shore}, water={water}, direction={direction}")
    print(f"PASS: direct and snapped dock quotes shore={shore}, water={water}, direction={direction}, station={a.entity_id}, cost={cost}; invalid resets", flush=True)
    return [{"kind":40}]


def verify_stop_metadata(client: ParityBridgeClient, *, x: int, y: int) -> list[dict[str, int]]:
    cases = [(False, d) for d in range(4)] + [(True, 0), (True, 1)]
    rows = []
    for i, (drive, direction) in enumerate(cases):
        px, py = x + (i % 3) * 3, y + (i // 3) * 3
        client.send(REQ_BUILD_ROAD_STOP, x=px, y=py, argument=pack_build_road_stop_arg(direction=direction, is_drive_through=drive))
        client.send(REQ_REGION_SNAPSHOT, x=px, y=py, width=1, height=1, is_query=True)
        tile = client.state.tiles[0]
        expected_dir = (2 if direction % 2 == 0 else 1) if drive else direction
        expected_bits = (10 if direction % 2 == 0 else 5) if drive else (1 << (3 ^ direction))
        actual = (int(tile.x), int(tile.y), int(tile.reserved), int(tile.road_bits), int(tile.signal_reserved) & 15)
        expected = (px, py, expected_dir | (4 if drive else 0), expected_bits, 0)
        if actual != expected:
            raise ParityBridgeError(f"road stop metadata: expected={expected}, actual={actual}")
        print(f"PASS: {'drive' if drive else 'bay'} direction={direction} metadata={actual}", flush=True)
        rows.append({"direction": direction})
    client.send(REQ_FLEET_SNAPSHOT, is_query=True)
    tram = next((int(rt.type) for rt in client.state.road_types[:client.state.road_type_count] if int(rt.flags) & 6 == 6), None)
    if tram is None:
        print("SKIP: no available tram road type", flush=True)
        return rows
    for i, mixed in enumerate((False, True)):
        px, py = x + 9, y + i * 3
        if mixed:
            client.send(REQ_BUILD_SINGLE_ROAD, x=px, y=py, width=px, height=py, argument=0)
        client.send(REQ_BUILD_ROAD_STOP, x=px, y=py, argument=pack_build_road_stop_arg(direction=0, is_drive_through=True, road_type=tram))
        client.send(REQ_REGION_SNAPSHOT, x=px, y=py, width=1, height=1, is_query=True)
        tile = client.state.tiles[0]
        actual = (int(tile.reserved), int(tile.road_bits), int(tile.signal_reserved) & 15, int(tile.road_type), int(tile.feature_flags) & 2)
        expected = (6, 10, 10, 0 if mixed else 63, 2)
        if actual != expected:
            raise ParityBridgeError(f"tram/mixed metadata: expected={expected}, actual={actual}")
        print(f"PASS: {'mixed' if mixed else 'tram'} metadata={actual}", flush=True)
        rows.append({"tram": tram})
    return rows


def verify_phase_a_quotes_and_tram(client: ParityBridgeClient, *, x: int = 32, y: int = 32) -> list[dict[str, int]]:
    """Verify #148 native quotes (cash unchanged on quote) and tram drive-through stop."""
    records: list[dict[str, int]] = []

    def check_quote_no_spend(kind: int, **kwargs: Any) -> dict[str, int]:
        cash_before = int(getattr(client.state, "company_money", 0))
        res = client.send(kind, **kwargs)
        if res["cash"] != cash_before:
            raise ParityBridgeError(
                f"Quote-only kind={kind} mutated cash ({cash_before} -> {res['cash']})"
            )
        records.append(res)
        return res

    # Single rail build + remove quotes & executions.
    check_quote_no_spend(REQ_BUILD_SINGLE_RAIL, x=x, y=y, argument=pack_rail_arg(0, 0, quote_only=True))
    records.append(client.send(REQ_BUILD_SINGLE_RAIL, x=x, y=y, argument=pack_rail_arg(0, 0, quote_only=False)))
    check_quote_no_spend(REQ_REMOVE_SINGLE_RAIL, x=x, y=y, argument=pack_rail_arg(0, 0, quote_only=True))
    records.append(client.send(REQ_REMOVE_SINGLE_RAIL, x=x, y=y, argument=pack_rail_arg(0, 0, quote_only=False)))

    # Long rail build + remove quotes & executions.
    check_quote_no_spend(
        REQ_BUILD_RAIL_LINE, x=x, y=y, width=x + 3, height=y, argument=pack_rail_arg(0, 0, quote_only=True)
    )
    records.append(
        client.send(REQ_BUILD_RAIL_LINE, x=x, y=y, width=x + 3, height=y, argument=pack_rail_arg(0, 0, quote_only=False))
    )
    check_quote_no_spend(
        REQ_REMOVE_RAIL_LINE, x=x, y=y, width=x + 3, height=y, argument=pack_rail_arg(0, 0, quote_only=True)
    )
    records.append(
        client.send(REQ_REMOVE_RAIL_LINE, x=x, y=y, width=x + 3, height=y, argument=pack_rail_arg(0, 0, quote_only=False))
    )

    # Rail station & rail waypoint remove quotes.
    records.append(client.send(REQ_BUILD_RAIL_STATION, x=x, y=y + 2, width=x + 1, height=y + 2, argument=(1 << 1) | 0))
    check_quote_no_spend(
        REQ_REMOVE_RAIL_STATION, x=x, y=y + 2, width=x + 1, height=y + 2,
        argument=((1 << 1) | 0 | REQUEST_FLAG_QUOTE_ONLY),
    )
    records.append(client.send(REQ_REMOVE_RAIL_STATION, x=x, y=y + 2, width=x + 1, height=y + 2, argument=(1 << 1) | 0))

    records.append(client.send(REQ_BUILD_SINGLE_RAIL, x=x, y=y + 4, argument=pack_rail_arg(0, 0, quote_only=False)))
    records.append(client.send(REQ_BUILD_RAIL_WAYPOINT, x=x, y=y + 4, argument=0))
    check_quote_no_spend(REQ_REMOVE_RAIL_WAYPOINT, x=x, y=y + 4, argument=REQUEST_FLAG_QUOTE_ONLY)
    records.append(client.send(REQ_REMOVE_RAIL_WAYPOINT, x=x, y=y + 4, argument=0))

    # Road remove quote & execution + drive-through road/tram stop (bit 3).
    records.append(
        client.send(REQ_BUILD_SINGLE_ROAD, x=x, y=y + 6, width=x + 3, height=y + 6, argument=pack_road_arg(0, 0))
    )
    check_quote_no_spend(
        REQ_REMOVE_SINGLE_ROAD, x=x + 3, y=y + 6, width=x + 3, height=y + 6,
        argument=pack_road_arg(0, 0, quote_only=True),
    )
    records.append(
        client.send(
            REQ_REMOVE_SINGLE_ROAD, x=x + 3, y=y + 6, width=x + 3, height=y + 6,
            argument=pack_road_arg(0, 0, quote_only=False),
        )
    )
    records.append(
        client.send(
            REQ_BUILD_ROAD_STOP, x=x, y=y + 6,
            argument=pack_build_road_stop_arg(is_truck=False, direction=0, is_drive_through=True, road_type=0),
        )
    )
    return records


def verify_phase_b_p169_commands(
    client: ParityBridgeClient,
    *,
    x: int = 32,
    y: int = 32,
    water_x: int = 10,
    water_y: int = 10,
    station_id: int = 0,
    depot_id: int = 0,
    train1_id: int = 1,
    train2_id: int = 2,
    road_veh_id: int = 3,
    airport_station_id: int = 0,
    depot_x: int | None = None,
    depot_y: int | None = None,
) -> list[dict[str, int]]:
    """Verify all 13 Protocol-169 Tier 1 commands (RequestKind 145..157)."""
    records: list[dict[str, int]] = []
    dx = x if depot_x is None else depot_x
    dy = y + 8 if depot_y is None else depot_y

    def check_quote_no_spend(kind: int, **kwargs: Any) -> dict[str, int]:
        cash_before = int(getattr(client.state, "company_money", 0))
        res = client.send(kind, **kwargs)
        if res["cash"] != cash_before:
            raise ParityBridgeError(f"Quote-only kind={kind} mutated cash ({cash_before} -> {res['cash']})")
        records.append(res)
        return res

    # 145: RemoveRoadStop (quote + execute)
    check_quote_no_spend(
        REQ_REMOVE_ROAD_STOP, x=x, y=y + 6, width=1, height=1,
        argument=pack_remove_road_stop_arg(is_truck=False, remove_road=False, quote_only=True),
    )
    records.append(
        client.send(
            REQ_REMOVE_ROAD_STOP, x=x, y=y + 6, width=1, height=1,
            argument=pack_remove_road_stop_arg(is_truck=False, remove_road=False, quote_only=False),
        )
    )

    # 146: BuildBuoy (quote + execute)
    check_quote_no_spend(REQ_BUILD_BUOY, x=water_x, y=water_y, argument=REQUEST_FLAG_QUOTE_ONLY)
    records.append(client.send(REQ_BUILD_BUOY, x=water_x, y=water_y, argument=0))

    # 147 & 148: BuildRoadWaypoint + RemoveRoadWaypoint (quote + execute)
    check_quote_no_spend(
        REQ_BUILD_ROAD_WAYPOINT, x=x + 1, y=y + 6, width=1, height=1,
        argument=pack_road_waypoint_arg(0, adjacent=False, quote_only=True),
    )
    records.append(
        client.send(
            REQ_BUILD_ROAD_WAYPOINT, x=x + 1, y=y + 6, width=1, height=1,
            argument=pack_road_waypoint_arg(0, adjacent=False, quote_only=False),
        )
    )
    check_quote_no_spend(
        REQ_REMOVE_ROAD_WAYPOINT, x=x + 1, y=y + 6, width=x + 1, height=y + 6, argument=REQUEST_FLAG_QUOTE_ONLY
    )
    records.append(
        client.send(REQ_REMOVE_ROAD_WAYPOINT, x=x + 1, y=y + 6, width=x + 1, height=y + 6, argument=0)
    )

    # 149 & 150: RenameStation & RenameDepot
    records.append(client.send(REQ_RENAME_STATION, x=station_id, text="TTD3D Parity Central"))
    records.append(client.send(REQ_RENAME_DEPOT, x=depot_id, text="TTD3D Parity Depot"))

    # 151: CloneOrder (Copy, Share, Unshare)
    records.append(client.send(REQ_CLONE_ORDER, x=train2_id, argument=pack_clone_order_arg(train1_id, CLONE_MODE_COPY)))
    records.append(client.send(REQ_CLONE_ORDER, x=train2_id, argument=pack_clone_order_arg(train1_id, CLONE_MODE_SHARE)))
    records.append(client.send(REQ_CLONE_ORDER, x=train2_id, argument=pack_clone_order_arg(0, CLONE_MODE_UNSHARE)))

    # 152 & 153: ForceTrainProceed & TurnRoadVehicle
    records.append(client.send(REQ_FORCE_TRAIN_PROCEED, x=train1_id))
    records.append(client.send(REQ_TURN_ROAD_VEHICLE, x=road_veh_id))

    # 154: OpenCloseAirport
    records.append(client.send(REQ_OPEN_CLOSE_AIRPORT, x=airport_station_id))
    records.append(client.send(REQ_OPEN_CLOSE_AIRPORT, x=airport_station_id))

    # 155 & 156: MassStartStop & DepotMassSell
    records.append(
        client.send(
            REQ_MASS_START_STOP, x=dx, y=dy,
            argument=pack_mass_start_stop_arg(do_start=True, vehicle_list_window=False, vehicle_type=0),
        )
    )
    records.append(
        client.send(
            REQ_MASS_START_STOP, x=dx, y=dy,
            argument=pack_mass_start_stop_arg(do_start=False, vehicle_list_window=False, vehicle_type=0),
        )
    )
    records.append(client.send(REQ_DEPOT_MASS_SELL, x=dx, y=dy, argument=0))

    # 157: BuildObjectArea (single-tile quote+build + 2x1 area quote+build)
    check_quote_no_spend(
        REQ_BUILD_OBJECT_AREA, x=x + 5, y=y, width=x + 5, height=y,
        argument=pack_object_area_arg(OBJECT_OWNED_LAND, view=0, diagonal=False, quote_only=True),
    )
    records.append(
        client.send(
            REQ_BUILD_OBJECT_AREA, x=x + 5, y=y, width=x + 5, height=y,
            argument=pack_object_area_arg(OBJECT_OWNED_LAND, view=0, diagonal=False, quote_only=False),
        )
    )
    check_quote_no_spend(
        REQ_BUILD_OBJECT_AREA, x=x + 6, y=y, width=x + 7, height=y,
        argument=pack_object_area_arg(OBJECT_OWNED_LAND, view=0, diagonal=False, quote_only=True),
    )
    records.append(
        client.send(
            REQ_BUILD_OBJECT_AREA, x=x + 6, y=y, width=x + 7, height=y,
            argument=pack_object_area_arg(OBJECT_OWNED_LAND, view=0, diagonal=False, quote_only=False),
        )
    )
    return records


def _list_station_ids(client: ParityBridgeClient) -> list[int]:
    client.send(REQ_LIST_ENTITIES, argument=8192, is_query=True)
    ids: list[int] = []
    for i in range(int(client.state.entity_count)):
        ent = client.state.entities[i]
        if int(ent.kind) == 1:
            ids.append(int(ent.id))
    return ids


def _list_vehicle_ids(client: ParityBridgeClient, vehicle_type: int) -> list[int]:
    client.send(REQ_FLEET_SNAPSHOT, is_query=True)
    ids: list[int] = []
    for i in range(int(client.state.vehicle_count)):
        veh = client.state.vehicles[i]
        if int(veh.vehicle_type) == vehicle_type and (int(veh.role_flags) & 1) != 0:
            ids.append(int(veh.id))
    return ids


def run_live_session(
    *,
    exe_arg: str | pathlib.Path = FIXED_OPENTTD_EXE,
    mode: str = "all",
    kernel32: Any = None,
    popen_factory: Any = None,
    view_to_state: Any = None,
    get_last_error: Callable[[], int] = lambda: ctypes.get_last_error(),
    set_last_error: Callable[[int], None] = lambda value: ctypes.set_last_error(value),
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
) -> dict[str, int]:
    """Launch OpenTTD in private IPC isolation and execute Phase A (+ Phase B in 'all' mode)."""
    exe = validate_executable_path(exe_arg, require_exists=(popen_factory is None))
    version = VERSION_V168 if mode == "phase-a" else VERSION_V169
    token = secrets.token_hex(16)
    mapping_name, req_mutex_name, srv_mutex_name = private_names(token, version=version)

    if kernel32 is None:
        if sys.platform != "win32":
            raise ParitySafetyError("Live bridge verification requires Windows")
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _configure_kernel32(kernel32)
    probe_no_existing_bridge(
        kernel32,
        mapping_name=mapping_name,
        server_mutex_name=srv_mutex_name,
        request_mutex_name=req_mutex_name,
        get_last_error=get_last_error,
        set_last_error=set_last_error,
    )
    if popen_factory is None:
        popen_factory = subprocess.Popen

    with tempfile.TemporaryDirectory(prefix="ttd3d_parity_p169_") as tmp:
        tmp_path = pathlib.Path(tmp).resolve()
        cfg = tmp_path / f"ttd3d-{token}.cfg"
        cfg.write_text(
            "[difficulty]\nnumber_towns = 3\nterrain_type = 0\nquantity_sea_lakes = 1\n" +
            ( "[game_creation]\nmap_x = 12\nmap_y = 6\nstarting_year = 1955\n" if mode == "dock-large" else ("[game_creation]\nmap_x = 7\nmap_y = 7\nstarting_year = 1970\n" if mode == "air-ship" else "[game_creation]\nmap_x = 7\nmap_y = 7\nstarting_year = 1955\n") ) +
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
            "[gui]\nautosave = off\nautosave_on_exit = false\n",
            encoding="utf-8",
        )
        if mode in ("dock", "dock-large", "air-ship"):
            with cfg.open("a", encoding="utf-8") as file:
                file.write("\n[construction]\ncommand_pause_level = 3\n" + ("\n[station]\nnever_expire_airports = true\n" if mode == "air-ship" else ""))
        if mode == "stops":
            grf = tmp_path / "newgrf" / "ttd3d_stop_tram_intro.grf"
            grf.parent.mkdir(parents=True, exist_ok=True)
            info = b"\x08\x08T3CWTTD3D tram fixture\0metadata\0"
            prop = b"\x00\x13\x02\x01\x00\x08ELRL\x17" + struct.pack("<I", 0)
            data = struct.pack("<IBI", 4, 0xFF, 2)
            for payload in (info, prop):
                data += struct.pack("<IB", len(payload), 0xFF) + payload
            data += struct.pack("<I", 0)
            grf.write_bytes(b"\0\0GRF\x82\r\n\x1a\n" + struct.pack("<IB", len(data) + 1, 0) + data)
            with cfg.open("a", encoding="utf-8") as file:
                file.write("\n[newgrf]\nttd3d_stop_tram_intro.grf =\n")
        stdout = (tmp_path / "stdout.log").open("wb")
        stderr = (tmp_path / "stderr.log").open("wb")
        proc = None
        mapping = None
        view = None
        mutex = None
        try:
            proc = popen_factory(
                [str(exe), "-d", "3", "-x", "-c", str(cfg), "-g", "-G", "13129393"],
                cwd=str(exe.parent),
                env={**os.environ, "TTD3D_BRIDGE_INSTANCE": token},
                stdout=stdout,
                stderr=stderr,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            deadline = clock() + 30.0
            while mapping is None and clock() < deadline:
                if proc.poll() is not None:
                    raise ParityBridgeError(f"OpenTTD exited early: rc={proc.returncode}")
                mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, mapping_name)
                if not mapping:
                    mapping = None
                    sleep(0.1)
            if mapping is None:
                raise ParityBridgeError("Timed out waiting for shared memory mapping")

            mutex = kernel32.OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, False, req_mutex_name)
            if not mutex:
                raise ParitySafetyError(f"Failed to open request mutex {req_mutex_name!r}")

            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise ParitySafetyError(f"Failed to map view of {mapping_name!r}")

            state = (
                view_to_state(view)
                if view_to_state is not None
                else ctypes.cast(view, ctypes.POINTER(_load_shared_state_type())).contents
            )
            hdr_deadline = clock() + 5.0
            while (int(state.magic) != EXPECTED_MAGIC or int(state.version) != version) and clock() < hdr_deadline:
                if proc.poll() is not None:
                    raise ParityBridgeError(f"OpenTTD exited during header init: rc={proc.returncode}")
                sleep(0.01)

            epoch = validate_bridge_header(state, expected_version=version)
            client = ParityBridgeClient(
                state, kernel32, mutex, expected_epoch=epoch, proc=proc, clock=clock, sleep=sleep
            )
            client.send(REQ_INCREASE_LOAN, argument=1)
            (lx, ly), (wx, wy) = ((2048, 0), (0, 0)) if mode == "dock-large" else find_live_sites(client)
            phase_a = (verify_aircraft_and_ship_depots(client, x=lx, y=ly) if mode == "air-ship" else verify_dock_quote_metadata(client, x=lx, y=ly, large=(mode == "dock-large")) if mode in ("dock", "dock-large") else verify_stop_metadata(client, x=lx, y=ly) if mode == "stops" else verify_phase_a_quotes_and_tram(client, x=lx, y=ly))
            phase_b: list[dict[str, int]] = []

            if mode == "all":
                # Setup live entities for Phase B commands: station, rail depot + 2 trains, road depot + bus, airport.
                before_stations = set(_list_station_ids(client))
                client.send(REQ_BUILD_RAIL_STATION, x=lx, y=ly + 2, width=lx, height=ly + 2, argument=(1 << 1) | 0)
                station_ids = sorted(set(_list_station_ids(client)) - before_stations)
                if not station_ids:
                    raise ParityBridgeError("Could not locate newly built rail station ID")
                station_id = station_ids[0]

                client.send(REQ_BUILD_RAIL_DEPOT, x=lx, y=ly + 8, argument=1)
                client.send(REQ_BUILD_SINGLE_RAIL, x=lx + 1, y=ly + 8, argument=pack_rail_arg(0, 0))
                client.send(REQ_BUY_TRAIN, x=lx, y=ly + 8, argument=0xFFFFFFFF)
                client.send(REQ_BUY_TRAIN, x=lx, y=ly + 8, argument=0xFFFFFFFF)
                trains = _list_vehicle_ids(client, 0)
                if len(trains) < 2:
                    raise ParityBridgeError(f"Expected 2 bought trains, found {trains}")
                client.send(REQ_INSERT_STATION_ORDER, x=trains[0], y=station_id, argument=0)

                client.send(REQ_BUILD_ROAD_DEPOT, x=lx + 2, y=ly + 7, argument=0)
                client.send(REQ_BUY_ROAD_VEHICLE, x=lx + 2, y=ly + 7, argument=0xFFFFFFFF)
                road_vehs = _list_vehicle_ids(client, 1)
                if not road_vehs:
                    raise ParityBridgeError("Expected 1 bought road vehicle, found none")
                client.send(REQ_START_STOP_VEHICLE, x=road_vehs[0])

                before_air = set(_list_station_ids(client))
                client.send(REQ_BUILD_AIRPORT, x=lx + 8, y=ly + 8, argument=0)
                air_ids = sorted(set(_list_station_ids(client)) - before_air)
                airport_station_id = air_ids[0] if air_ids else station_id

                phase_b = verify_phase_b_p169_commands(
                    client,
                    x=lx,
                    y=ly,
                    water_x=wx,
                    water_y=wy,
                    station_id=station_id,
                    depot_id=0,
                    train1_id=trains[0],
                    train2_id=trains[1],
                    road_veh_id=road_vehs[0],
                    airport_station_id=airport_station_id,
                    depot_x=lx,
                    depot_y=ly + 8,
                )

            client.send(REQ_CONFIRMED_QUIT, require_success=False)
            rc = proc.wait(timeout=15.0)
            if rc != 0:
                raise ParityBridgeError(f"OpenTTD exited with non-zero code {rc}")
            return {"phase_a": len(phase_a), "phase_b": len(phase_b), "version": version}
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
                    proc.wait(timeout=5.0)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5.0)
            stdout.close()
            stderr.close()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--openttd-exe", default=str(FIXED_OPENTTD_EXE))
    parser.add_argument("--mode", choices=("phase-a", "all", "stops", "dock", "dock-large", "air-ship"), default="all")
    args = parser.parse_args(argv)

    summary = run_live_session(exe_arg=args.openttd_exe, mode=args.mode)
    print(
        f"PASS: protocol={summary['version']} mode={args.mode} "
        f"phase_a_ops={summary['phase_a']} phase_b_ops={summary['phase_b']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
