#!/usr/bin/env python3
"""Offline safety and mock protocol tests for tools/test_parity_p169_commands.py.

Never launches OpenTTD, never touches dist/, never opens real Win32 shared memory.
Must pass identically under both `python -B` and `python -B -O`.
"""

from __future__ import annotations

import ast
import importlib.util
import pathlib
import re
import sys
import unittest

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
HARNESS_PATH = REPO_ROOT / "tools" / "test_parity_p169_commands.py"
PROTOCOL_HEADER = REPO_ROOT / "src" / "ttd3d_bridge_protocol.h"


def _load_harness():
    spec = importlib.util.spec_from_file_location("test_parity_p169_under_test", HARNESS_PATH)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"Could not load {HARNESS_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


hp = _load_harness()


class FakeKernel32:
    def __init__(self, *, server_exists=False, mapping_exists=False, req_exists=False, mapping_err=2, req_err=2):
        self.server_exists = server_exists
        self.mapping_exists = mapping_exists
        self.req_exists = req_exists
        self.mapping_err = mapping_err
        self.req_err = req_err
        self.last_error = 0
        self.closed = 0
        self.acquired = 0
        self.released = 0

    def CreateMutexW(self, _sec, _own, _name):
        self.last_error = hp.ERROR_ALREADY_EXISTS if self.server_exists else 0
        return 101

    def OpenFileMappingW(self, _access, _inherit, _name):
        if self.mapping_exists:
            self.last_error = 0
            return 202
        self.last_error = self.mapping_err
        return 0

    def OpenMutexW(self, _access, _inherit, _name):
        if self.req_exists:
            self.last_error = 0
            return 303
        self.last_error = self.req_err
        return 0

    def WaitForSingleObject(self, _handle, _timeout):
        self.acquired += 1
        return hp.WAIT_OBJECT_0

    def ReleaseMutex(self, _handle):
        self.released += 1
        return 1

    def CloseHandle(self, _handle):
        self.closed += 1
        return 1


class FakeSharedState:
    def __init__(self, *, version: int = hp.VERSION_V169, mutate_cash_on_quote: bool = False):
        self.magic = hp.EXPECTED_MAGIC
        self.version = version
        self.server_epoch = 7
        self.map_generation = 2
        self.company_money = 100000
        self._request_sequence = 0
        self.response_sequence = 0
        self.request_kind = 0
        self.request_x = 0
        self.request_y = 0
        self.request_width = 0
        self.request_height = 0
        self.request_argument = 0
        self.request_station_id = 0xFFFFFFFF
        self.request_filename = b""
        self.command_result = 0
        self.command_cost = 0
        self.command_error = 0
        self.mutate_cash_on_quote = mutate_cash_on_quote
        self.log: list[tuple[int, int, bytes]] = []

    @property
    def request_sequence(self) -> int:
        return self._request_sequence

    @request_sequence.setter
    def request_sequence(self, value: int) -> None:
        self._request_sequence = value
        quote_only = (self.request_argument & hp.REQUEST_FLAG_QUOTE_ONLY) != 0
        self.command_result = 1
        self.command_cost = 120
        if not quote_only or self.mutate_cash_on_quote:
            self.company_money -= 120
        self.log.append((self.request_kind, self.request_argument, self.request_filename))
        self.response_sequence = value


class TestParityP169Safety(unittest.TestCase):
    def test_harness_has_zero_assert_statements(self):
        tree = ast.parse(HARNESS_PATH.read_text(encoding="utf-8"))
        asserts = [node.lineno for node in ast.walk(tree) if isinstance(node, ast.Assert)]
        self.assertEqual(asserts, [], f"Harness must not rely on assert statements (found lines {asserts})")

    def test_validate_executable_path_enforces_fixed_path(self):
        self.assertEqual(
            hp.validate_executable_path(hp.FIXED_OPENTTD_EXE, require_exists=False),
            hp.FIXED_OPENTTD_EXE,
        )
        for bad in ("", "openttd.exe", r"D:\Projects\ttd3d\build\openttd.exe", r"C:\Temp\openttd.exe"):
            with self.assertRaises(hp.ParitySafetyError):
                hp.validate_executable_path(bad, require_exists=False)

    def test_private_names_validation(self):
        token = "0123456789abcdef0123456789abcdef"
        m, r, s = hp.private_names(token, version=169)
        self.assertTrue(m.endswith(".Test." + token))
        self.assertTrue(r.endswith(".Test." + token))
        self.assertTrue(s.endswith(".Test." + token))
        self.assertIn("v169.CommandParity1", m)
        m8, _, _ = hp.private_names(token, version=168)
        self.assertIn("v168.VehicleService", m8)
        for bad_token in ("", "short", token.upper(), "z" * 32):
            with self.assertRaises(hp.ParitySafetyError):
                hp.private_names(bad_token)

    def test_probe_no_existing_bridge_guards(self):
        k_clean = FakeKernel32()
        hp.probe_no_existing_bridge(
            k_clean,
            mapping_name="m",
            server_mutex_name="s",
            request_mutex_name="r",
            get_last_error=lambda: k_clean.last_error,
            set_last_error=lambda v: setattr(k_clean, "last_error", v),
        )
        self.assertEqual(k_clean.closed, 1)

        for kwargs in (
            {"server_exists": True},
            {"mapping_exists": True},
            {"req_exists": True},
            {"mapping_err": 5},
            {"req_err": 5},
        ):
            k = FakeKernel32(**kwargs)
            with self.assertRaises(hp.ParitySafetyError):
                hp.probe_no_existing_bridge(
                    k,
                    mapping_name="m",
                    server_mutex_name="s",
                    request_mutex_name="r",
                    get_last_error=lambda k=k: k.last_error,
                    set_last_error=lambda v, k=k: setattr(k, "last_error", v),
                )

    def test_validate_bridge_header_checks(self):
        state = FakeSharedState(version=169)
        self.assertEqual(hp.validate_bridge_header(state, expected_version=169), 7)
        with self.assertRaises(hp.ParityBridgeError):
            hp.validate_bridge_header(state, expected_version=168)
        state.server_epoch = 0
        with self.assertRaises(hp.ParityBridgeError):
            hp.validate_bridge_header(state, expected_version=169)

    def test_constants_match_cpp_protocol_header(self):
        header = PROTOCOL_HEADER.read_text(encoding="utf-8")
        self.assertRegex(header, r"VERSION\s*=\s*169\s*;")
        expected_kinds = {
            "RemoveRoadStop": hp.REQ_REMOVE_ROAD_STOP,
            "BuildBuoy": hp.REQ_BUILD_BUOY,
            "BuildRoadWaypoint": hp.REQ_BUILD_ROAD_WAYPOINT,
            "RemoveRoadWaypoint": hp.REQ_REMOVE_ROAD_WAYPOINT,
            "RenameStation": hp.REQ_RENAME_STATION,
            "RenameDepot": hp.REQ_RENAME_DEPOT,
            "CloneOrder": hp.REQ_CLONE_ORDER,
            "ForceTrainProceed": hp.REQ_FORCE_TRAIN_PROCEED,
            "TurnRoadVehicle": hp.REQ_TURN_ROAD_VEHICLE,
            "OpenCloseAirport": hp.REQ_OPEN_CLOSE_AIRPORT,
            "MassStartStop": hp.REQ_MASS_START_STOP,
            "DepotMassSell": hp.REQ_DEPOT_MASS_SELL,
            "BuildObjectArea": hp.REQ_BUILD_OBJECT_AREA,
        }
        for name, value in expected_kinds.items():
            self.assertRegex(header, rf"\b{re.escape(name)}\s*=\s*{value}\b")

    def test_bridge_smoke_script_aligned_to_protocol_169(self):
        smoke_text = (REPO_ROOT / "tools" / "ttd3d_bridge_smoke.py").read_text(encoding="utf-8")
        self.assertIn('MAPPING_NAME = "Local\\\\TTD3D.OpenTTD.16.0-RC2.v169.CommandParity1"', smoke_text)
        self.assertIn('REQUEST_MUTEX_NAME = "Local\\\\TTD3D.OpenTTD.16.0-RC2.v169.CommandParity1.RequestMutex"', smoke_text)
        self.assertIn('SERVER_MUTEX_NAME = "Local\\\\TTD3D.OpenTTD.16.0-RC2.v169.CommandParity1.ServerMutex"', smoke_text)
        self.assertRegex(smoke_text, r"EXPECTED_VERSION\s*=\s*169\b")

    def test_mock_phase_a_and_phase_b_end_to_end(self):
        state = FakeSharedState(version=169)
        k = FakeKernel32()
        client = hp.ParityBridgeClient(state, k, 999, expected_epoch=7)
        a_recs = hp.verify_phase_a_quotes_and_tram(client)
        b_recs = hp.verify_phase_b_p169_commands(client)
        self.assertGreaterEqual(len(a_recs), 18)
        self.assertGreaterEqual(len(b_recs), 23)
        self.assertEqual(k.acquired, k.released)
        dispatched_kinds = {entry[0] for entry in state.log}
        for required_kind in range(145, 158):
            self.assertIn(required_kind, dispatched_kinds)

    def test_quote_mutating_cash_fails_immediately(self):
        state = FakeSharedState(version=169, mutate_cash_on_quote=True)
        k = FakeKernel32()
        client = hp.ParityBridgeClient(state, k, 999, expected_epoch=7)
        with self.assertRaises(hp.ParityBridgeError):
            hp.verify_phase_a_quotes_and_tram(client)


if __name__ == "__main__":
    unittest.main()
