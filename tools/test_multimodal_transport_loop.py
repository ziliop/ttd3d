"""Gate 3 multi-modal road transport loop conformance test against built openttd.exe."""

from __future__ import annotations

import ctypes
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import ttd3d_bridge_smoke as bs  # noqa: E402


def find_flat_clear_origin(tiles, count: int, width: int = 8, height: int = 3) -> tuple[int, int]:
    by_xy = {(tiles[i].x, tiles[i].y): tiles[i] for i in range(count)}
    for y in range(10, 110):
        for x in range(10, 110):
            ok = True
            h0 = None
            for dy in range(height):
                for dx in range(width):
                    t = by_xy.get((x + dx, y + dy))
                    if t is None or t.tile_type != 0 or t.slope != 0:
                        ok = False
                        break
                    if h0 is None:
                        h0 = t.corner_north_height
                    elif t.corner_north_height != h0:
                        ok = False
                        break
                if not ok:
                    break
            if ok:
                return x, y
    raise RuntimeError(f"Could not find a {width}x{height} flat clear patch in region")


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("Usage: test_multimodal_transport_loop.py <openttd_exe>", file=sys.stderr)
        return 2
    exe = pathlib.Path(args[0]).resolve()
    if not exe.is_file():
        raise FileNotFoundError(f"openttd.exe not found: {exe}")

    kernel32 = ctypes.windll.kernel32
    FILE_MAP_ALL_ACCESS = 0xF001F
    kernel32.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.OpenFileMappingW.restype = ctypes.c_void_p
    kernel32.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t]
    kernel32.MapViewOfFile.restype = ctypes.c_void_p
    kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel32.ReleaseMutex.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]

    with tempfile.TemporaryDirectory(prefix="ttd3d_road_loop_") as tmp:
        tmp_path = pathlib.Path(tmp)
        cfg = tmp_path / "openttd.cfg"
        cfg.write_text(
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
            "\n[game_creation]\nstarting_year = 1980\n",
            encoding="utf-8",
        )
        stdout = (tmp_path / "stdout.log").open("wb")
        stderr = (tmp_path / "stderr.log").open("wb")
        proc = subprocess.Popen(
            [str(exe), "-d", "3", "-x", "-c", str(cfg), "-g", "-G", str(13129393)],
            cwd=str(exe.parent),
            stdout=stdout,
            stderr=stderr,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        mapping = None
        view = None
        mutex = None
        try:
            deadline = time.monotonic() + 30.0
            while mapping is None and time.monotonic() < deadline:
                if proc.poll() is not None:
                    raise RuntimeError(f"OpenTTD exited early: {proc.returncode}")
                mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, bs.MAPPING_NAME)
                if not mapping:
                    mapping = None
                    time.sleep(0.1)
            if mapping is None:
                raise TimeoutError("Timed out waiting for shared memory mapping")
            mutex = kernel32.CreateMutexW(None, False, bs.REQUEST_MUTEX_NAME)
            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            state = ctypes.cast(view, ctypes.POINTER(bs.SharedState)).contents

            hdr_deadline = time.monotonic() + 5.0
            while (state.magic != bs.EXPECTED_MAGIC or state.version != bs.EXPECTED_VERSION) and time.monotonic() < hdr_deadline:
                time.sleep(0.01)
            assert state.magic == bs.EXPECTED_MAGIC and state.version == bs.EXPECTED_VERSION
            assert state.map_generation > 0

            seq = max(state.request_sequence, state.response_sequence)

            def req(kind: int, arg: int = 0, x: int = 0, y: int = 0, w: int = 0, h: int = 0, station_id: int = 0xFFFFFFFF):
                nonlocal seq
                r = kernel32.WaitForSingleObject(mutex, 1000)
                if r not in (0, 0x80):
                    raise TimeoutError("Mutex busy")
                try:
                    seq += 1
                    state.request_kind = kind
                    state.request_argument = arg
                    state.request_x = x
                    state.request_y = y
                    state.request_width = w
                    state.request_height = h
                    state.request_station_id = station_id
                    state.request_expected_map_generation = state.map_generation
                    state.request_sequence = seq
                    end = time.monotonic() + 10.0
                    while state.response_sequence != seq and time.monotonic() < end:
                        time.sleep(0.005)
                    if state.response_sequence != seq:
                        raise TimeoutError(f"Request kind={kind} seq={seq} timed out")
                    return state.command_result, state.command_error, state.command_cost
                finally:
                    kernel32.ReleaseMutex(mutex)

            req(1, 0, 0, 0, 128, 128)  # RegionSnapshot
            assert state.company_valid == 1
            ox, oy = find_flat_clear_origin(state.tiles, state.tile_count, width=8, height=3)

            # Build road line (ox+1..ox+3, oy+1) with axis=0 (X-axis)
            res, err, _ = req(4, 0, ox + 1, oy + 1, ox + 3, oy + 1)  # BuildSingleRoad
            assert res == 1, f"BuildSingleRoad failed: {res}/{err}"

            # Build road depot at (ox, oy+1)
            res, err, _ = req(28, 1, ox, oy + 1)  # BuildRoadDepot
            assert res == 1, f"BuildRoadDepot failed: {res}/{err}"

            # Build bus stop at (ox+4, oy+1)
            res, err, _ = req(30, (3 << 1) | 0, ox + 4, oy + 1)  # BuildRoadStop
            assert res == 1, f"BuildRoadStop failed: {res}/{err}"

            req(46, 8192, 0, 0)  # ListEntities
            st_ent = next(
                state.entities[i]
                for i in range(state.entity_count)
                if state.entities[i].tile_x == ox + 4 and state.entities[i].tile_y == oy + 1
            )
            station_id = st_ent.id
            print(f"PASS: Built road depot=({ox},{oy+1}), road tiles, bus stop station_id={station_id}")

            # Buy road vehicle (UINT32_MAX selects first buildable road vehicle), insert order, start vehicle
            res, err, _ = req(29, 0xFFFFFFFF, ox, oy + 1)  # BuyRoadVehicle
            assert res == 1, f"BuyRoadVehicle failed: {res}/{err}"
            req(32)  # FleetSnapshot
            rvs = [state.vehicles[i] for i in range(state.vehicle_count) if state.vehicles[i].vehicle_type == 1]
            assert len(rvs) >= 1
            rv_id = rvs[-1].id
            res, err, _ = req(24, 0, rv_id, station_id)  # InsertStationOrder
            assert res == 1, f"InsertStationOrder failed: {res}/{err}"
            res, err, _ = req(25, 0, rv_id, 0)  # StartStopVehicle
            assert res == 1, f"StartStopVehicle failed: {res}/{err}"
            print(f"PASS: Bought road_vehicle_id={rv_id}, inserted order for station_id={station_id}, started vehicle")

            # QuickSave -> QuickLoad -> verify vehicle persists
            res, err, _ = req(14, 0)  # QuickSave
            assert res == 1, f"QuickSave failed: {res}/{err}"
            saved_gen = state.map_generation
            res, err, _ = req(15, 0)  # QuickLoad
            assert res == 1, f"QuickLoad failed: {res}/{err}"
            gen_deadline = time.monotonic() + 10.0
            while state.map_generation == saved_gen and time.monotonic() < gen_deadline:
                time.sleep(0.05)
            assert state.map_generation > saved_gen
            req(32)  # FleetSnapshot
            assert any(state.vehicles[i].id == rv_id for i in range(state.vehicle_count))
            print(f"PASS: QuickSave/QuickLoad preserved road_vehicle_id={rv_id} across map_generation {saved_gen}->{state.map_generation}")

            req(131, 0)  # ConfirmedQuit
            proc.wait(timeout=10)
            print("PASS: Gate 3 multi-modal road loop completed and exited cleanly")
            return 0
        finally:
            if view:
                kernel32.UnmapViewOfFile(view)
            if mutex:
                kernel32.CloseHandle(mutex)
            if mapping:
                kernel32.CloseHandle(mapping)
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=5)
            stdout.close()
            stderr.close()


if __name__ == "__main__":
    sys.exit(main())
