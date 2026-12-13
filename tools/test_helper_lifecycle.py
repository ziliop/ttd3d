"""Helper lifecycle, abrupt-exit recovery, and instance isolation test (#222 / I01)."""

from __future__ import annotations

import ctypes
import pathlib
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import ttd3d_bridge_smoke as bs  # noqa: E402


def spawn_helper(exe: pathlib.Path, tmp_dir: pathlib.Path):
    cfg = tmp_dir / "openttd.cfg"
    cfg.write_text(
        "[graphicsset]\nname = OpenGFX2 Classic\nshortname = 6f676678\n"
        "\n[misc]\nsoundsset = NoSound\nmusicset = NoMusic\n",
        encoding="utf-8",
    )
    out = (tmp_dir / "stdout.log").open("wb")
    err = (tmp_dir / "stderr.log").open("wb")
    proc = subprocess.Popen(
        [str(exe), "-d", "3", "-x", "-c", str(cfg), "-g", "-G", "13129393"],
        cwd=str(exe.parent),
        stdout=out,
        stderr=err,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    return proc, out, err


def connect_mapping(kernel32, proc: subprocess.Popen, timeout: float = 30.0):
    FILE_MAP_ALL_ACCESS = 0xF001F
    deadline = time.monotonic() + timeout
    mapping = None
    while mapping is None and time.monotonic() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"Helper exited during startup: {proc.returncode}")
        mapping = kernel32.OpenFileMappingW(FILE_MAP_ALL_ACCESS, False, bs.MAPPING_NAME)
        if not mapping:
            mapping = None
            time.sleep(0.1)
    if mapping is None:
        raise TimeoutError("Timed out waiting for shared memory mapping")
    view = kernel32.MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0)
    state = ctypes.cast(view, ctypes.POINTER(bs.SharedState)).contents
    hdr_end = time.monotonic() + 5.0
    while (state.magic != bs.EXPECTED_MAGIC or state.version != bs.EXPECTED_VERSION) and time.monotonic() < hdr_end:
        time.sleep(0.01)
    assert state.magic == bs.EXPECTED_MAGIC and state.version == bs.EXPECTED_VERSION
    assert state.server_epoch != 0
    return mapping, view, state


def send_confirmed_quit(kernel32, state) -> None:
    mutex = kernel32.CreateMutexW(None, False, bs.REQUEST_MUTEX_NAME)
    assert kernel32.WaitForSingleObject(mutex, 2000) in (0, 0x80)
    try:
        seq = max(state.request_sequence, state.response_sequence) + 1
        state.request_kind = 131  # ConfirmedQuit
        state.request_argument = 0
        state.request_sequence = seq
        end = time.monotonic() + 10.0
        while state.response_sequence != seq and time.monotonic() < end:
            time.sleep(0.005)
        assert state.response_sequence == seq and state.command_result == 1
    finally:
        kernel32.ReleaseMutex(mutex)
        kernel32.CloseHandle(mutex)


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("Usage: test_helper_lifecycle.py <openttd_exe>", file=sys.stderr)
        return 2
    exe = pathlib.Path(args[0]).resolve()
    kernel32 = ctypes.windll.kernel32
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

    # 1. Clean launch + ConfirmedQuit
    with tempfile.TemporaryDirectory(prefix="ttd3d_lc1_") as d1:
        p1, o1, e1 = spawn_helper(exe, pathlib.Path(d1))
        try:
            m1, v1, s1 = connect_mapping(kernel32, p1)
            epoch1 = int(s1.server_epoch)
            send_confirmed_quit(kernel32, s1)
            kernel32.UnmapViewOfFile(v1)
            kernel32.CloseHandle(m1)
            assert p1.wait(timeout=10) == 0
            print(f"PASS: Clean launch (epoch={epoch1}) and ConfirmedQuit exited 0")
        finally:
            if p1.poll() is None:
                p1.terminate()
                p1.wait(timeout=5)
            o1.close(); e1.close()

    # 2. Relaunch + abrupt termination recovery
    with tempfile.TemporaryDirectory(prefix="ttd3d_lc2_") as d2:
        p2, o2, e2 = spawn_helper(exe, pathlib.Path(d2))
        try:
            m2, v2, s2 = connect_mapping(kernel32, p2)
            kernel32.UnmapViewOfFile(v2)
            kernel32.CloseHandle(m2)
            p2.terminate()
            p2.wait(timeout=5)
            print("PASS: Simulated abrupt helper exit")
        finally:
            if p2.poll() is None:
                p2.kill()
            o2.close(); e2.close()

    # 3. Recovery launch + concurrent second-instance isolation
    with tempfile.TemporaryDirectory(prefix="ttd3d_lc3_") as d3, tempfile.TemporaryDirectory(prefix="ttd3d_lc4_") as d4:
        p3, o3, e3 = spawn_helper(exe, pathlib.Path(d3))
        p4 = None
        o4 = e4 = None
        try:
            m3, v3, s3 = connect_mapping(kernel32, p3)
            epoch3 = int(s3.server_epoch)
            p4, o4, e4 = spawn_helper(exe, pathlib.Path(d4))
            time.sleep(1.5)
            # Primary helper must remain healthy and responsive after second instance launch
            assert s3.magic == bs.EXPECTED_MAGIC and s3.version == bs.EXPECTED_VERSION and s3.server_epoch == epoch3
            send_confirmed_quit(kernel32, s3)
            kernel32.UnmapViewOfFile(v3)
            kernel32.CloseHandle(m3)
            assert p3.wait(timeout=10) == 0
            print(f"PASS: Recovery after abrupt exit (epoch={epoch3}) & concurrent-instance isolation verified")
        finally:
            if p4 is not None and p4.poll() is None:
                p4.terminate()
                p4.wait(timeout=5)
            if o4: o4.close()
            if e4: e4.close()
            if p3.poll() is None:
                p3.terminate()
                p3.wait(timeout=5)
            o3.close(); e3.close()

    return 0


if __name__ == "__main__":
    sys.exit(main())
