"""Scale, rectangular/minimal map, and region-streaming latency benchmark (#224 / #221)."""

from __future__ import annotations

import ctypes
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import ttd3d_bridge_smoke as bs  # noqa: E402


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("Usage: test_scale_and_streaming.py <openttd_exe>", file=sys.stderr)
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

    with tempfile.TemporaryDirectory(prefix="ttd3d_scale_") as tmp:
        tmp_path = pathlib.Path(tmp)
        cfg = tmp_path / "openttd.cfg"
        # 2^10 = 1024, 2^9 = 512 rectangular world
        cfg.write_text(
            "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
            "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n"
            "\n[game_creation]\nmap_x = 10\nmap_y = 9\n",
            encoding="utf-8",
        )
        out = (tmp_path / "stdout.log").open("wb")
        err = (tmp_path / "stderr.log").open("wb")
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
            assert mapping is not None
            mutex = kernel32.CreateMutexW(None, False, bs.REQUEST_MUTEX_NAME)
            view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
            state = ctypes.cast(view, ctypes.POINTER(bs.SharedState)).contents

            hdr_end = time.monotonic() + 5.0
            while (state.magic != bs.EXPECTED_MAGIC or state.version != bs.EXPECTED_VERSION or state.map_generation == 0) and time.monotonic() < hdr_end:
                time.sleep(0.01)
            assert state.magic == bs.EXPECTED_MAGIC and state.version == bs.EXPECTED_VERSION
            assert state.map_generation > 0

            seq = max(state.request_sequence, state.response_sequence)

            def req(kind: int, arg: int = 0, x: int = 0, y: int = 0, w: int = 0, h: int = 0):
                nonlocal seq
                assert kernel32.WaitForSingleObject(mutex, 2000) in (0, 0x80)
                t0 = time.monotonic()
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
                    end = t0 + 15.0
                    while state.response_sequence != seq and time.monotonic() < end:
                        time.sleep(0.002)
                    assert state.response_sequence == seq, f"Timeout on kind={kind}"
                    return state.command_result, (time.monotonic() - t0)
                finally:
                    kernel32.ReleaseMutex(mutex)

            # Sweep 9 regions across 1024x512
            coords = [(0, 0), (128, 0), (256, 0), (384, 128), (512, 128), (640, 256), (768, 256), (896, 384), (0, 384)]
            latencies = []
            for rx, ry in coords:
                _, dt = req(1, 0, rx, ry, 128, 128)
                assert state.map_width == 1024 and state.map_height == 512, (
                    f"Expected 1024x512, got {state.map_width}x{state.map_height}"
                )
                assert state.tile_count == 128 * 128
                latencies.append(dt)

            total_9 = sum(latencies)
            max_1 = max(latencies)
            _, overview_dt = req(39, 0)  # MapOverview
            _, fleet_dt = req(32, 0)  # FleetSnapshot
            steady_max = max(latencies[1:])
            print(
                f"PASS: 1024x512 9-region sweep total={total_9:.3f}s first={latencies[0]:.3f}s "
                f"steady_max={steady_max:.3f}s overview={overview_dt:.3f}s fleet={fleet_dt:.3f}s"
            )
            assert total_9 < 5.0 and latencies[0] < 4.5 and steady_max < 0.5

            # Map swap to minimal 64x64 world via StartNewGame
            ngs = state.new_game_settings
            ngs.landscape = 0
            ngs.land_generator = 1
            ngs.tgen_smoothness = 0
            ngs.variety = 0
            ngs.number_towns = 1
            ngs.industry_density = 2
            ngs.average_height = 1
            ngs.amount_of_rivers = 1
            ngs.terrain_type = 1
            ngs.sea_lakes = 1
            ngs.custom_town_number = 1
            ngs.custom_industry_number = 1
            ngs.custom_terrain_type = 10
            ngs.custom_sea_level = 10
            ngs.starting_year = 1950
            ngs.snow_coverage = 40
            ngs.desert_coverage = 40
            ngs.water_borders = 15
            ngs.water_border_preset = 1  # Manual (accepts water_borders=15 with freeform_edges=1)
            ngs.freeform_edges = 1
            gen_before = state.map_generation
            res_swap, _ = req(56, 0, 6, 6, 0, 0)
            assert res_swap == 1, f"StartNewGame failed: err={state.command_error}"
            gen_end = time.monotonic() + 15.0
            while state.map_generation == gen_before and time.monotonic() < gen_end:
                time.sleep(0.05)
            assert state.map_generation > gen_before
            _, dt_swap = req(1, 0, 0, 0, 64, 64)
            print(
                f"PASS: Map swap generation {gen_before}->{state.map_generation} "
                f"({state.map_width}x{state.map_height}) snapshot={dt_swap:.3f}s"
            )

            req(131, 0)
            assert proc.wait(timeout=10) == 0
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
