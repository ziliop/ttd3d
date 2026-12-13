"""Gate 3 ship & aircraft loop conformance test against built openttd.exe."""

from __future__ import annotations

import ctypes
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import ttd3d_bridge_smoke as bs  # noqa: E402


def find_flat_clear_origin(tiles, count: int, width: int = 6, height: int = 6) -> tuple[int, int]:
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
    raise RuntimeError(f"Could not find a {width}x{height} flat clear patch")


def find_water_pair(tiles, count: int) -> tuple[int, int]:
    by_xy = {(tiles[i].x, tiles[i].y): tiles[i] for i in range(count)}
    for y in range(1, 126):
        for x in range(1, 126):
            t1 = by_xy.get((x, y))
            t2 = by_xy.get((x + 1, y))
            if t1 and t2 and t1.tile_type == 6 and t2.tile_type == 6 and t1.slope == 0 and t2.slope == 0:
                return x, y
    raise RuntimeError("Could not find 2 adjacent flat water tiles")


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("Usage: test_ship_air_loops.py <openttd_exe>", file=sys.stderr)
        return 2
    exe = pathlib.Path(args[0]).resolve()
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

    with tempfile.TemporaryDirectory(prefix="ttd3d_ship_air_") as tmp:
        tmp_path = pathlib.Path(tmp)
        cfg = tmp_path / "openttd.cfg"
        cfg.write_text(
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n",
            encoding="utf-8",
        )
        out = (tmp_path / "stdout.log").open("wb")
        err = (tmp_path / "stderr.log").open("wb")
        preexisting = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, bs.MAPPING_NAME)
        if preexisting:
            kernel32.CloseHandle(preexisting)
            raise RuntimeError("refusing to launch: shared mapping already exists")
        proc = subprocess.Popen(
            [str(exe), "-d", "3", "-x", "-c", str(cfg), "-g", "-G", "13129393"],
            cwd=str(exe.parent),
            stdout=out,
            stderr=err,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
        mapping = view = mutex = None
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
                raise RuntimeError("shared mapping did not appear")
            # Explicit check: assert is stripped under python -O.
            mutex = kernel32.CreateMutexW(None, False, bs.REQUEST_MUTEX_NAME)
            if not mutex:
                raise RuntimeError("could not open request mutex")
            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            if not view:
                raise RuntimeError("could not map shared state")
            state = ctypes.cast(view, ctypes.POINTER(bs.SharedState)).contents

            hdr_end = time.monotonic() + 5.0
            while (state.magic != bs.EXPECTED_MAGIC or state.version != bs.EXPECTED_VERSION or state.map_generation == 0) and time.monotonic() < hdr_end:
                time.sleep(0.01)
            assert state.magic == bs.EXPECTED_MAGIC and state.version == bs.EXPECTED_VERSION

            seq = max(state.request_sequence, state.response_sequence)

            def req(kind: int, arg: int = 0, x: int = 0, y: int = 0, w: int = 0, h: int = 0):
                nonlocal seq
                # Explicit: assert is stripped under python -O, which would
                # drop the mutex wait and allow concurrent writes.
                wait = kernel32.WaitForSingleObject(mutex, 2000)
                if wait not in (0, 0x80):
                    raise RuntimeError(f"request mutex wait failed: {wait}")
                try:
                    seq += 1
                    state.request_kind = kind
                    state.request_argument = arg
                    state.request_x = x
                    state.request_y = y
                    state.request_width = w
                    state.request_height = h
                    state.request_expected_map_generation = state.map_generation
                    state.request_sequence = seq
                    end = time.monotonic() + 10.0
                    while state.response_sequence != seq and time.monotonic() < end:
                        time.sleep(0.005)
                    if state.response_sequence != seq:
                        raise RuntimeError(f"no reply for kind {kind} seq {seq}")
                    return state.command_result, state.command_error
                finally:
                    kernel32.ReleaseMutex(mutex)

            req(1, 0, 0, 0, 128, 128)
            # 1. Aircraft loop: BuildAirport(type=0 small, layout=0) + BuyAircraft + StartStopVehicle
            ax, ay = find_flat_clear_origin(state.tiles, state.tile_count, width=5, height=5)
            res, err_code = req(47, 0, ax, ay)  # BuildAirport
            assert res == 1, f"BuildAirport failed: {res}/{err_code}"
            req(46, 8192, 0, 0)  # ListEntities
            ap_ent = next(
                state.entities[i]
                for i in range(state.entity_count)
                if state.entities[i].kind == 1 and state.entities[i].tile_x == ax and state.entities[i].tile_y == ay
            )
            bought_plane = False
            for dy in range(4):
                for dx in range(4):
                    res, err_code = req(48, 0xFFFFFFFF, ax + dx, ay + dy)  # BuyAircraft on hangar tile
                    if res == 1:
                        bought_plane = True
                        break
                if bought_plane:
                    break
            assert bought_plane, f"BuyAircraft failed on all tiles of airport ({ax},{ay})"
            req(32)  # FleetSnapshot
            planes = [
                state.vehicles[i]
                for i in range(state.vehicle_count)
                if state.vehicles[i].vehicle_type == 3
            ]
            assert len(planes) >= 1
            plane_id = planes[0].id
            res, err_code = req(24, 0, plane_id, ap_ent.id)  # InsertStationOrder
            assert res == 1, f"InsertStationOrder(plane={plane_id}, ap={ap_ent.id}) failed: {res}/{err_code}"
            res, err_code = req(25, 0, plane_id, 0)  # StartStopVehicle
            assert res == 1, f"StartStopVehicle(plane={plane_id}) failed: {res}/{err_code}"
            print(f"PASS: Airport ({ax},{ay}) station_id={ap_ent.id}, aircraft_id={plane_id} ordered & started")

            # 2. Ship loop: BuildCanalLine (2 flat tiles) -> BuildShipDepot -> BuyShip -> StartStopVehicle
            req(1, 0, 0, 0, 128, 128)
            sx, sy = find_flat_clear_origin(state.tiles, state.tile_count, width=3, height=2)
            res, err_code = req(70, 0, sx, sy, sx + 1, sy)  # BuildCanalLine
            assert res == 1, f"BuildCanalLine failed: {res}/{err_code}"
            res, err_code = req(41, 0, sx, sy)  # BuildShipDepot(axis=0)
            assert res == 1, f"BuildShipDepot failed: {res}/{err_code}"
            res, err_code = req(42, 0xFFFFFFFF, sx, sy)  # BuyShip
            assert res == 1, f"BuyShip failed: {res}/{err_code}"
            req(32)
            ships = [
                state.vehicles[i]
                for i in range(state.vehicle_count)
                if state.vehicles[i].vehicle_type == 2
            ]
            assert len(ships) >= 1
            ship_id = ships[0].id
            res, err_code = req(25, 0, ship_id, 0)  # StartStopVehicle
            assert res == 1
            print(f"PASS: Ship depot ({sx},{sy}), ship_id={ship_id} bought & started")

            # 3. QuickSave -> QuickLoad preserves both ship & aircraft
            res, err_code = req(14, 0)
            assert res == 1
            gen_before = state.map_generation
            res, err_code = req(15, 0)
            assert res == 1
            end = time.monotonic() + 10.0
            while state.map_generation == gen_before and time.monotonic() < end:
                time.sleep(0.05)
            assert state.map_generation > gen_before
            req(32)
            ids = {state.vehicles[i].id for i in range(state.vehicle_count)}
            assert plane_id in ids and ship_id in ids
            print(f"PASS: QuickSave/QuickLoad preserved ship={ship_id} & aircraft={plane_id} (gen {gen_before}->{state.map_generation})")

            req(131, 0)
            code = proc.wait(timeout=10)
            if code != 0:
                raise RuntimeError(f"OpenTTD did not exit cleanly: {code}")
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
            out.close(); err.close()


if __name__ == "__main__":
    sys.exit(main())
