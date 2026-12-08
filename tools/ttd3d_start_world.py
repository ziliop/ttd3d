"""Start a disposable native world in an already-running TTD3D bridge session."""
from __future__ import annotations

import ctypes
import runpy
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ABI = runpy.run_path(str(ROOT / "tools" / "ttd3d_bridge_smoke.py"))
SharedState = ABI["SharedState"]
MAPPING_NAME = ABI["MAPPING_NAME"]
REQUEST_MUTEX_NAME = ABI["REQUEST_MUTEX_NAME"]
EXPECTED_MAGIC = ABI["EXPECTED_MAGIC"]
EXPECTED_VERSION = ABI["EXPECTED_VERSION"]
FILE_MAP_ALL_ACCESS = ABI["FILE_MAP_ALL_ACCESS"]
WAIT_OBJECT_0 = 0
WAIT_ABANDONED = 0x80
WAIT_TIMEOUT = 0x102


def main() -> int:
    map_x = int(sys.argv[1]) if len(sys.argv) > 1 else 8
    map_y = int(sys.argv[2]) if len(sys.argv) > 2 else 8
    if not 6 <= map_x <= 12 or not 6 <= map_y <= 12:
        raise SystemExit("map exponents must be between 6 and 12")

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.OpenFileMappingW.restype = ctypes.c_void_p
    kernel32.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t]
    kernel32.MapViewOfFile.restype = ctypes.c_void_p
    kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel32.WaitForSingleObject.restype = ctypes.c_uint32
    kernel32.ReleaseMutex.argtypes = [ctypes.c_void_p]
    kernel32.FlushProcessWriteBuffers.argtypes = []

    mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, MAPPING_NAME)
    if not mapping:
        raise ctypes.WinError(ctypes.get_last_error())
    mutex = kernel32.CreateMutexW(None, False, REQUEST_MUTEX_NAME)
    if not mutex:
        kernel32.CloseHandle(mapping)
        raise ctypes.WinError(ctypes.get_last_error())
    view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
    if not view:
        kernel32.CloseHandle(mutex)
        kernel32.CloseHandle(mapping)
        raise ctypes.WinError(ctypes.get_last_error())

    state = ctypes.cast(view, ctypes.POINTER(SharedState)).contents
    sequence = None
    try:
        if state.magic != EXPECTED_MAGIC or state.version != EXPECTED_VERSION:
            raise RuntimeError(f"bridge ABI mismatch: magic=0x{state.magic:08X}, version={state.version}")
        if state.native_game_mode != 0 or state.map_width != 0 or state.map_height != 0:
            raise RuntimeError("refusing to replace a running map; OpenTTD must be at the native menu")

        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            lock = kernel32.WaitForSingleObject(mutex, 500)
            if lock not in (WAIT_OBJECT_0, WAIT_ABANDONED):
                continue
            try:
                if state.request_sequence == state.response_sequence:
                    sequence = (state.request_sequence + 1) & 0x7FFFFFFF
                    if sequence == 0:
                        sequence = 1
                    state.request_x = map_x
                    state.request_y = map_y
                    state.request_width = 0
                    state.request_height = 0
                    state.request_argument = 0
                    state.new_game_settings = ABI["NewGameSettingsRecord"](
                        15, 25, 1, 1, 2, 0, 2, 4, 0, 2, 1, 2, 30, 1,
                        0xFFFFFFFF, 1950, 50, 50, 16, 0, 1,
                    )
                    state.request_kind = 56  # RequestKind::StartNewGame
                    kernel32.FlushProcessWriteBuffers()
                    state.request_sequence = sequence
                    break
            finally:
                kernel32.ReleaseMutex(mutex)
            time.sleep(0.05)
        if sequence is None:
            raise TimeoutError("could not claim the bridge request slot")

        deadline = time.monotonic() + 300
        while state.response_sequence != sequence and time.monotonic() < deadline:
            time.sleep(0.05)
        if state.response_sequence != sequence:
            raise TimeoutError("OpenTTD did not finish the new-world request")
        if state.status != 4 or state.command_result != 1:
            raise RuntimeError(f"OpenTTD rejected new world: status={state.status}, result={state.command_result}, error=0x{state.command_error:08X}")

        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            if state.native_game_mode == 1 and state.map_width > 0 and state.map_height > 0:
                print(f"PASS: OpenTTD entered game mode with native map {state.map_width}x{state.map_height}, generation={state.map_generation}, epoch={state.server_epoch}.")
                return 0
            time.sleep(0.25)
        raise TimeoutError(f"native runtime did not publish game/map state: mode={state.native_game_mode}, map={state.map_width}x{state.map_height}")
    finally:
        kernel32.UnmapViewOfFile(view)
        kernel32.CloseHandle(mutex)
        kernel32.CloseHandle(mapping)


if __name__ == "__main__":
    raise SystemExit(main())
