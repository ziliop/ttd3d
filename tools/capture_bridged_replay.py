"""Capture deterministic bridged replay trace from built openttd.exe (#138 / A04)."""

from __future__ import annotations

import argparse
import ctypes
import json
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
    raise RuntimeError(f"Could not find a {width}x{height} flat clear patch")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Capture deterministic bridged replay JSON.")
    parser.add_argument("openttd_exe", type=pathlib.Path)
    parser.add_argument("output_json", type=pathlib.Path)
    parser.add_argument("--seed", type=int, default=13129393)
    args = parser.parse_args(argv)

    exe = args.openttd_exe.resolve()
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

    with tempfile.TemporaryDirectory(prefix="ttd3d_capture_") as tmp:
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
            [str(exe), "-d", "3", "-x", "-c", str(cfg), "-g", "-G", str(args.seed)],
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
                    err_text = bytes(state.command_error_text).split(b"\x00", 1)[0].decode("utf-8", errors="replace")
                    return state.command_result, state.command_error, state.command_cost, err_text
                finally:
                    kernel32.ReleaseMutex(mutex)

            # Run loan before pausing (OpenTTD rejects loan changes while paused), then pause for deterministic dates
            req(1, 0, 0, 0, 128, 128)
            ox, oy = find_flat_clear_origin(state.tiles, state.tile_count, width=8, height=3)

            steps: list[dict] = []

            def record_step(action_id: str, kind: int, arg: int = 0, x: int = 0, y: int = 0, w: int = 0, h: int = 0, station_id: int = 0xFFFFFFFF):
                req(1, 0, 0, 0, 128, 128)
                before_cash = int(state.company_money)
                res, err, cost, err_text = req(kind, arg, x, y, w, h, station_id)
                req(1, 0, 0, 0, 128, 128)
                req(32)
                steps.append({
                    "action_id": action_id,
                    "tick": 0,
                    "date": f"{state.calendar_year:04d}-{state.calendar_month:02d}-{state.calendar_day:02d}",
                    "before_cash": before_cash,
                    "after_cash": int(state.company_money),
                    "loan": int(state.company_loan),
                    "command_cost": int(cost),
                    "error_code": 0 if res == 1 else int(err),
                    "ui_feedback": err_text,
                    "entity_snapshot": {"vehicles": int(state.vehicle_count)},
                })
                return res

            assert record_step("act-001-increase-loan", 20, 0) == 1
            req(12, 1)  # SetPaused(1)
            assert record_step("act-002-reject-paused-loan", 20, 0) == 0
            req(12, 0)  # SetPaused(0)
            assert record_step("act-002-build-rail-line", 6, 0, ox + 1, oy + 1, ox + 3, oy + 1) == 1
            assert record_step("act-003-build-rail-depot", 22, 0, ox, oy + 1) == 1
            assert record_step("act-004-build-signal", 8, 0, ox + 2, oy + 1) == 1
            assert record_step("act-005-build-station", 10, 2, ox + 4, oy + 1, ox + 5, oy + 1) == 1
            assert record_step("act-006-reject-rail-on-station", 2, 0, ox + 4, oy + 1) == 0

            req(46, 8192, 0, 0)
            st_ent = next(
                state.entities[i]
                for i in range(state.entity_count)
                if state.entities[i].tile_x == ox + 4 and state.entities[i].tile_y == oy + 1
            )
            assert record_step("act-007-buy-train", 23, 0, ox, oy + 1) == 1
            req(32)
            train_id = [state.vehicles[i].id for i in range(state.vehicle_count) if state.vehicles[i].vehicle_type == 0][-1]
            assert record_step("act-008-insert-order", 24, 0, train_id, st_ent.id) == 1
            assert record_step("act-009-start-train", 25, 0, train_id, 0) == 1

            trace = {
                "metadata": {
                    "fixture_sha256": "seeded_new_game",
                    "seed": args.seed,
                    "map_width": int(state.map_width),
                    "map_height": int(state.map_height),
                    "start_date": "1950-01-01",
                    "company_id": 0 if int(state.company_valid) == 1 else 255,
                },
                "steps": steps,
            }
            args.output_json.parent.mkdir(parents=True, exist_ok=True)
            args.output_json.write_text(json.dumps(trace, indent=2), encoding="utf-8")

            req(131, 0)
            proc.wait(timeout=10)
            print(f"OK: captured {len(steps)} deterministic steps to {args.output_json}")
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
