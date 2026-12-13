"""Gate 2 playable rail loop conformance harness with strict safety guards."""

from __future__ import annotations

from dataclasses import dataclass
import ctypes
import os
import pathlib
import secrets
import subprocess
import sys
import tempfile
import time
from typing import Any, Callable

FIXED_OPENTTD_EXE = pathlib.Path(r"D:\Projects\ttd3d\dist\Windows\OpenTTD\openttd.exe")

# Protocol 168 constants mirrored from src/ttd3d_bridge_protocol.h (no import-time side effects).
MAPPING_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService"
REQUEST_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService.RequestMutex"
SERVER_MUTEX_NAME = r"Local\TTD3D.OpenTTD.16.0-RC2.v168.VehicleService.ServerMutex"
EXPECTED_MAGIC = 0x33445454  # "TTD3"
EXPECTED_VERSION = 168

FILE_MAP_READ = 0x0004
FILE_MAP_ALL_ACCESS = 0xF001F
SYNCHRONIZE = 0x00100000
WAIT_OBJECT_0 = 0x00000000
WAIT_ABANDONED = 0x00000080
ERROR_ALREADY_EXISTS = 183

# Bridge RequestKind values (src/ttd3d_bridge_protocol.h).
REQ_REGION_SNAPSHOT = 1
REQ_BUILD_SINGLE_RAIL = 2
REQ_REMOVE_SINGLE_RAIL = 3
REQ_BUILD_RAIL_LINE = 6
REQ_BUILD_SIGNAL = 8
REQ_BUILD_RAIL_STATION = 10
REQ_QUICK_SAVE = 14
REQ_QUICK_LOAD = 15
REQ_INCREASE_LOAN = 20
REQ_BUILD_RAIL_DEPOT = 22
REQ_BUY_TRAIN = 23
REQ_INSERT_STATION_ORDER = 24
REQ_START_STOP_VEHICLE = 25
REQ_FLEET_SNAPSHOT = 32
REQ_LIST_ENTITIES = 46
REQ_CONFIRMED_QUIT = 131

# Bridge Status values (src/ttd3d_bridge_protocol.h).
STATUS_READY = 1
STATUS_COMMAND_COMPLETE = 4
STATUS_FLEET_READY = 6
STATUS_ENTITY_DIRECTORY_READY = 9


class RailLoopError(RuntimeError):
    """Base error for Gate 2 playable rail loop verification failures."""


class RailLoopSafetyError(RailLoopError):
    """Raised when a safety precondition fails before or during bridge access."""


class ProtocolOwnershipError(RailLoopSafetyError):
    """Raised when the bridge protocol cannot prove exclusive ownership or private save paths."""


class BridgeResponseError(RailLoopError):
    """Raised when a bridge response or process exit status is invalid."""


@dataclass(frozen=True)
class ProtocolCapabilities:
    """Safety capabilities required to prove exclusive ownership and private save isolation."""

    version: int
    supports_per_instance_mapping: bool
    exposes_server_pid: bool
    exposes_session_nonce: bool
    exposes_verified_save_root: bool
    supports_explicit_private_save_path: bool


# Audited against src/ttd3d_bridge_protocol.h (VERSION = 168) and
# tools/patches/openttd-16.0-RC2-ttd3d.patch (ttd3d_bridge.cpp):
# - Mapping and mutex names are fixed session-global constants with no per-instance namespace.
# - SharedState exposes neither server_pid nor a launch session_nonce/token (server_epoch is not PID-bound).
# - QuickSave/QuickLoad hardcode "ttd3d_quick.sav" in Subdirectory::Save without accepting a private path
#   or reporting the resolved save root in SharedState; SaveNamed rejects path separators.
PROTOCOL_168_CAPABILITIES = ProtocolCapabilities(
    version=EXPECTED_VERSION,
    supports_per_instance_mapping=False,
    exposes_server_pid=False,
    exposes_session_nonce=False,
    exposes_verified_save_root=False,
    supports_explicit_private_save_path=False,
)


def require_provable_live_mutation_protocol(
    capabilities: ProtocolCapabilities = PROTOCOL_168_CAPABILITIES,
) -> None:
    """Refuse live mutation when the bridge protocol cannot prove ownership and private save paths."""
    missing: list[str] = []
    can_prove_ownership = capabilities.supports_per_instance_mapping or (
        capabilities.exposes_server_pid and capabilities.exposes_session_nonce
    )
    if not can_prove_ownership:
        missing.append(
            "exclusive ownership proof (requires per-instance bridge mapping namespace or "
            "SharedState.server_pid + SharedState.session_nonce verified against the spawned child)"
        )
    can_prove_private_save = (
        capabilities.exposes_verified_save_root or capabilities.supports_explicit_private_save_path
    )
    if not can_prove_private_save:
        missing.append(
            "private save path proof (requires SharedState.save_root bound to the private temp dir "
            "or QuickSave/SaveNamed accepting and echoing an explicit private save path)"
        )
    if missing:
        raise ProtocolOwnershipError(
            f"Refusing live mutation on native bridge protocol v{capabilities.version}: "
            f"unprovable safety invariants. Missing bridge/protocol dependency: {'; '.join(missing)}. "
            "Protocol 168 hardcodes session-global mapping/mutex names, omits server_pid/session_nonce "
            "from SharedState, and hardcodes QuickSave to Subdirectory::Save/ttd3d_quick.sav."
        )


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
    mapping_name: str = MAPPING_NAME,
    server_mutex_name: str = SERVER_MUTEX_NAME,
    request_mutex_name: str = REQUEST_MUTEX_NAME,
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

    existing_mapping = kernel32.OpenFileMappingW(FILE_MAP_READ, False, mapping_name)
    if existing_mapping:
        kernel32.CloseHandle(existing_mapping)
        raise RailLoopSafetyError(
            f"Existing shared memory mapping {mapping_name!r} detected; "
            "refusing to write into an existing or unowned mapping"
        )

    existing_req_mutex = kernel32.OpenMutexW(SYNCHRONIZE, False, request_mutex_name)
    if existing_req_mutex:
        kernel32.CloseHandle(existing_req_mutex)
        raise RailLoopSafetyError(
            f"Existing request mutex {request_mutex_name!r} detected; "
            "refusing to share an existing or unowned bridge session"
        )


def _decode_c_text(value: Any) -> str:
    if isinstance(value, str):
        return value.split("\x00", 1)[0]
    if isinstance(value, (bytes, bytearray)):
        return bytes(value).split(b"\x00", 1)[0].decode("utf-8", errors="strict")
    try:
        return bytes(value).split(b"\x00", 1)[0].decode("utf-8", errors="strict")
    except (TypeError, ValueError) as exc:
        raise ProtocolOwnershipError(f"Bridge text field could not be decoded: {exc}") from exc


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


def validate_exclusive_ownership_and_save_path(
    state: Any,
    *,
    expected_pid: int,
    expected_nonce: str,
    private_root: pathlib.Path,
) -> None:
    """Verify server PID, launch session nonce, and private save root before any mutation."""
    if not hasattr(state, "server_pid"):
        raise ProtocolOwnershipError("Bridge state does not expose server_pid for ownership proof")
    actual_pid = int(state.server_pid)
    if actual_pid != expected_pid:
        raise ProtocolOwnershipError(
            f"Bridge mapping is owned by unexpected PID {actual_pid}, expected child PID {expected_pid}"
        )

    if not hasattr(state, "session_nonce"):
        raise ProtocolOwnershipError(
            "Bridge state does not expose session_nonce for ownership proof"
        )
    actual_nonce = _decode_c_text(state.session_nonce)
    if not actual_nonce or actual_nonce != expected_nonce:
        raise ProtocolOwnershipError(
            "Bridge mapping session_nonce does not match launched test instance"
        )

    if not hasattr(state, "save_root"):
        raise ProtocolOwnershipError(
            "Bridge state does not expose save_root to prove private save path isolation"
        )
    raw_save_root = _decode_c_text(state.save_root).strip()
    if not raw_save_root:
        raise ProtocolOwnershipError("Bridge reported empty save_root")

    save_path = pathlib.Path(raw_save_root)
    if not save_path.is_absolute():
        raise ProtocolOwnershipError(f"Bridge save_root must be absolute, got {raw_save_root!r}")

    resolved_root = private_root.resolve(strict=False)
    resolved_save = save_path.resolve(strict=False)
    try:
        resolved_save.relative_to(resolved_root)
    except ValueError as exc:
        raise ProtocolOwnershipError(
            f"Bridge save_root {str(resolved_save)!r} escapes private temp root {str(resolved_root)!r}"
        ) from exc


def find_flat_clear_origin(tiles: Any, count: int, width: int = 8, height: int = 3) -> tuple[int, int]:
    """Find a flat clear rectangular patch in the 128x128 snapshot region."""
    if count <= 0:
        raise BridgeResponseError(f"Region snapshot returned no tiles (tile_count={count})")
    by_xy = {(tiles[i].x, tiles[i].y): tiles[i] for i in range(count)}
    for y in range(10, 110):
        for x in range(10, 110):
            ok = True
            h0 = None
            for dy in range(height):
                for dx in range(width):
                    tile = by_xy.get((x + dx, y + dy))
                    if tile is None or tile.tile_type != 0 or tile.slope != 0:
                        ok = False
                        break
                    if h0 is None:
                        h0 = tile.corner_north_height
                    elif tile.corner_north_height != h0:
                        ok = False
                        break
                if not ok:
                    break
            if ok:
                return x, y
    raise RailLoopError(f"Could not find a {width}x{height} flat clear patch in region")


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


def execute_rail_loop(
    client: BridgeClient,
    *,
    quickload_timeout_s: float = 10.0,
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

    # 2. Find flat clear patch & build depot, track, signal, station
    ox, oy = find_flat_clear_origin(state.tiles, int(state.tile_count), width=8, height=3)
    client.command(REQ_BUILD_RAIL_LINE, "BuildRailLine", arg=0, x=ox + 1, y=oy + 1, w=ox + 3, h=oy + 1)
    client.command(REQ_BUILD_RAIL_DEPOT, "BuildRailDepot", arg=0, x=ox, y=oy + 1)
    client.command(REQ_BUILD_SIGNAL, "BuildSignal", arg=0, x=ox + 2, y=oy + 1)
    # Station from (ox+4, oy+1) to (ox+5, oy+1), axis=0 (X-axis), tracks=1 -> arg = (1 << 1) | 0 = 2
    client.command(
        REQ_BUILD_RAIL_STATION,
        "BuildRailStation",
        arg=2,
        x=ox + 4,
        y=oy + 1,
        w=ox + 5,
        h=oy + 1,
    )
    client.request(REQ_LIST_ENTITIES, expected_status=STATUS_ENTITY_DIRECTORY_READY, arg=8192)
    station_entity = None
    for i in range(int(state.entity_count)):
        ent = state.entities[i]
        if int(ent.tile_x) == ox + 4 and int(ent.tile_y) == oy + 1:
            station_entity = ent
            break
    if station_entity is None:
        raise BridgeResponseError(
            f"Built station not found in ListEntities at ({ox + 4}, {oy + 1})"
        )
    station_id = int(station_entity.id)
    log(
        f"PASS: Built rail depot=({ox},{oy + 1}), line, signal=({ox + 2},{oy + 1}), "
        f"station_id={station_id}"
    )

    # 3. Rejected build preserves cash
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    cash_before_fail = int(state.company_money)
    _, err, _ = client.command(
        REQ_BUILD_SINGLE_RAIL,
        "RejectedBuildSingleRail",
        arg=0,
        x=ox + 4,
        y=oy + 1,
        expect_success=False,
    )
    client.request(REQ_REGION_SNAPSHOT, expected_status=STATUS_READY, w=128, h=128)
    if int(state.company_money) != cash_before_fail:
        raise BridgeResponseError(
            f"Rejected rail build drifted cash: {cash_before_fail} -> {int(state.company_money)}"
        )
    log(f"PASS: Rejected invalid rail build (err={err}) with zero cash drift")

    # 4. Buy train, insert station order, start train
    client.command(REQ_BUY_TRAIN, "BuyTrain", arg=0, x=ox, y=oy + 1)
    client.request(REQ_FLEET_SNAPSHOT, expected_status=STATUS_FLEET_READY)
    trains = [
        state.vehicles[i]
        for i in range(int(state.vehicle_count))
        if int(state.vehicles[i].vehicle_type) == 0
    ]
    if not trains:
        raise BridgeResponseError("BuyTrain succeeded but FleetSnapshot reported zero trains")
    train_id = int(trains[-1].id)
    client.command(REQ_INSERT_STATION_ORDER, "InsertStationOrder", arg=0, x=train_id, y=station_id)
    client.command(REQ_START_STOP_VEHICLE, "StartStopVehicle", arg=0, x=train_id, y=0)
    log(f"PASS: Bought train_id={train_id}, inserted order for station_id={station_id}, started train")

    # 5. QuickSave -> mutate track -> QuickLoad -> verify restoration
    client.command(REQ_QUICK_SAVE, "QuickSave", arg=0)
    saved_gen = int(state.map_generation)
    client.command(REQ_REMOVE_SINGLE_RAIL, "RemoveSingleRail", arg=0, x=ox + 1, y=oy + 1)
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
        if int(tile.x) == ox + 1 and int(tile.y) == oy + 1:
            restored = tile
            break
    if restored is None:
        raise BridgeResponseError(
            f"Post-QuickLoad snapshot missing rail tile ({ox + 1}, {oy + 1})"
        )
    if int(restored.rail_track_bits) == 0:
        raise BridgeResponseError(
            f"QuickLoad did not restore rail_track_bits at ({ox + 1}, {oy + 1})"
        )
    log(
        f"PASS: QuickSave/QuickLoad restored rail tile ({ox + 1},{oy + 1}) "
        f"across map_generation {saved_gen}->{int(state.map_generation)}"
    )

    # 6. ConfirmedQuit and clean exit validation
    client.confirmed_quit_and_wait(exit_timeout_s=exit_timeout_s)
    log("PASS: Gate 2 playable rail loop completed and exited cleanly")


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


def run_live_rail_loop(
    exe_arg: str | pathlib.Path,
    *,
    expected_exe: pathlib.Path = FIXED_OPENTTD_EXE,
    require_exe_exists: bool = True,
    capabilities: ProtocolCapabilities = PROTOCOL_168_CAPABILITIES,
    kernel32: Any | None = None,
    get_last_error: Callable[[], int] = lambda: ctypes.get_last_error(),
    set_last_error: Callable[[int], None] = lambda value: ctypes.set_last_error(value),
    popen_factory: Callable[..., Any] | None = None,
    view_to_state: Callable[[Any], Any] | None = None,
    session_nonce_factory: Callable[[], str] | None = None,
    clock: Callable[[], float] = time.monotonic,
    sleep: Callable[[float], None] = time.sleep,
    log: Callable[[str], None] = print,
) -> int:
    """Run the rail loop only if executable, protocol safety, and ownership preconditions hold."""
    exe = validate_executable_path(
        exe_arg, expected_exe=expected_exe, require_exists=require_exe_exists
    )
    # The injected protocol models a future handshake in offline tests only.
    # A real launch must always satisfy the actual compiled protocol contract.
    if popen_factory is None:
        require_provable_live_mutation_protocol(PROTOCOL_168_CAPABILITIES)
        popen_factory = subprocess.Popen
    require_provable_live_mutation_protocol(capabilities)

    if kernel32 is None:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _configure_kernel32(kernel32)

    probe_no_existing_bridge(
        kernel32,
        get_last_error=get_last_error,
        set_last_error=set_last_error,
    )

    session_nonce = (
        secrets.token_hex(16) if session_nonce_factory is None else session_nonce_factory()
    )
    with tempfile.TemporaryDirectory(prefix="ttd3d_rail_loop_") as tmp:
        tmp_path = pathlib.Path(tmp)
        cfg = tmp_path / "openttd.cfg"
        cfg.write_text(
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
                stdout=stdout,
                stderr=stderr,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            deadline = clock() + 30.0
            while mapping is None and clock() < deadline:
                if proc.poll() is not None:
                    raise BridgeResponseError(f"OpenTTD exited early: {proc.returncode}")
                mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, MAPPING_NAME)
                if not mapping:
                    mapping = None
                    sleep(0.1)
            if mapping is None:
                raise TimeoutError("Timed out waiting for shared memory mapping")

            mutex = kernel32.CreateMutexW(None, False, REQUEST_MUTEX_NAME)
            if not mutex:
                raise RailLoopSafetyError(f"Failed to open request mutex {REQUEST_MUTEX_NAME!r}")

            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise RailLoopSafetyError(f"Failed to map view of {MAPPING_NAME!r}")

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
            validate_exclusive_ownership_and_save_path(
                state,
                expected_pid=int(proc.pid),
                expected_nonce=session_nonce,
                private_root=tmp_path,
            )

            client = BridgeClient(
                state,
                kernel32,
                mutex,
                proc,
                expected_epoch=epoch,
                clock=clock,
                sleep=sleep,
            )
            execute_rail_loop(client, clock=clock, sleep=sleep, log=log)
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
