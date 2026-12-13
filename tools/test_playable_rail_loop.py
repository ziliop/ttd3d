"""Gate 2 playable rail loop conformance test against built openttd.exe."""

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
        print("Usage: test_playable_rail_loop.py <openttd_exe>", file=sys.stderr)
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

    with tempfile.TemporaryDirectory(prefix="ttd3d_rail_loop_") as tmp:
        tmp_path = pathlib.Path(tmp)
        cfg = tmp_path / "openttd.cfg"
        cfg.write_text(
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n",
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

            # 1. Snapshot & borrow
            req(1, 0, 0, 0, 128, 128)  # RegionSnapshot
            assert state.company_valid == 1
            cash0, loan0 = state.company_money, state.company_loan
            res, err, _ = req(20, 0)  # IncreaseLoan
            assert res == 1, f"IncreaseLoan failed: {res}/{err}"
            req(1, 0, 0, 0, 128, 128)
            assert state.company_loan > loan0 and state.company_money > cash0
            print(f"PASS: IncreaseLoan loan {loan0}->{state.company_loan}, cash {cash0}->{state.company_money}")

            # 2. Find flat clear patch & build depot, track, signal, station
            ox, oy = find_flat_clear_origin(state.tiles, state.tile_count, width=8, height=3)
            # Track along y = oy + 1 from ox+1 to ox+3 (track_dir=0 X-axis)
            res, err, cost = req(6, 0, ox + 1, oy + 1, ox + 3, oy + 1)  # BuildRailLine
            assert res == 1, f"BuildRailLine failed: {res}/{err}"
            # Depot at (ox, oy+1) facing +X (dir=0)
            res, err, _ = req(22, 0, ox, oy + 1)  # BuildRailDepot
            assert res == 1, f"BuildRailDepot failed: {res}/{err}"
            # Signal at (ox+2, oy+1)
            res, err, _ = req(8, 0, ox + 2, oy + 1)  # BuildSignal
            assert res == 1, f"BuildSignal failed: {res}/{err}"
            # Station from (ox+4, oy+1) to (ox+5, oy+1), axis=0 (X-axis), tracks=1 -> arg = (1 << 1) | 0 = 2
            res, err, _ = req(10, 2, ox + 4, oy + 1, ox + 5, oy + 1)  # BuildRailStation
            assert res == 1, f"BuildRailStation failed: {res}/{err}"
            req(46, 8192, 0, 0)  # ListEntities(limit=8192)
            st_ent = next(
                state.entities[i]
                for i in range(state.entity_count)
                if state.entities[i].tile_x == ox + 4 and state.entities[i].tile_y == oy + 1
            )
            station_id = st_ent.id
            print(f"PASS: Built rail depot=({ox},{oy+1}), line, signal=({ox+2},{oy+1}), station_id={station_id}")

            # 3. Rejected build preserves cash
            req(1, 0, 0, 0, 128, 128)
            cash_before_fail = state.company_money
            res, err, _ = req(2, 0, ox + 4, oy + 1)  # BuildSingleRail on station tile -> must fail
            assert res == 0 and err != 0
            req(1, 0, 0, 0, 128, 128)
            assert state.company_money == cash_before_fail
            print(f"PASS: Rejected invalid rail build (err={err}) with zero cash drift")

            # 4. Buy train, insert station order, start train
            res, err, _ = req(23, 0, ox, oy + 1)  # BuyTrain
            assert res == 1, f"BuyTrain failed: {res}/{err}"
            req(32)  # FleetSnapshot
            trains = [state.vehicles[i] for i in range(state.vehicle_count) if state.vehicles[i].vehicle_type == 0]
            assert len(trains) >= 1
            train_id = trains[-1].id
            res, err, _ = req(24, 0, train_id, station_id)  # InsertStationOrder(x=vehicle_id, y=station_id, arg=order_idx)
            assert res == 1, f"InsertStationOrder failed: {res}/{err}"
            res, err, _ = req(25, 0, train_id, 0)  # StartStopVehicle
            assert res == 1, f"StartStopVehicle failed: {res}/{err}"
            print(f"PASS: Bought train_id={train_id}, inserted order for station_id={station_id}, started train")

            # 5. QuickSave -> mutate track -> QuickLoad -> verify restoration
            res, err, _ = req(14, 0)  # QuickSave
            assert res == 1, f"QuickSave failed: {res}/{err}"
            saved_gen = state.map_generation
            res, err, _ = req(3, 0, ox + 1, oy + 1)  # RemoveSingleRail
            assert res == 1, f"RemoveSingleRail failed: {res}/{err}"
            res, err, _ = req(15, 0)  # QuickLoad
            assert res == 1, f"QuickLoad failed: {res}/{err}"
            gen_deadline = time.monotonic() + 10.0
            while state.map_generation == saved_gen and time.monotonic() < gen_deadline:
                time.sleep(0.05)
            assert state.map_generation > saved_gen
            req(1, 0, 0, 0, 128, 128)
            restored = next(state.tiles[i] for i in range(state.tile_count) if state.tiles[i].x == ox + 1 and state.tiles[i].y == oy + 1)
            assert restored.rail_track_bits != 0
            print(f"PASS: QuickSave/QuickLoad restored rail tile ({ox+1},{oy+1}) across map_generation {saved_gen}->{state.map_generation}")

            # 6. ConfirmedQuit
            req(131, 0)
            proc.wait(timeout=10)
            print("PASS: Gate 2 playable rail loop completed and exited cleanly")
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
