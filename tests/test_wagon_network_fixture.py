"""Offline tests for the disposable real-network wagon fixture."""
import importlib.util
from pathlib import Path
from types import SimpleNamespace
import unittest

path = Path(__file__).resolve().parents[1] / "tools" / "ttd3d_wagon_network_fixture.py"
spec = importlib.util.spec_from_file_location("wagon_fixture", path)
fixture = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fixture)


class NetworkWagonFixtureTests(unittest.TestCase):
    def make_client(self, *, broken=False, truncated=False, networked=True, zero_cost=False):
        state = SimpleNamespace(native_game_mode=0x100 if networked else 0, company_valid=1,
            status=6, command_result=0, command_cost=0, command_error=0, local_company=0,
            vehicles_truncated=int(truncated), engines_truncated=0, vehicle_count=0, vehicles=[],
            engine_count=2, engines=[SimpleNamespace(id=1, vehicle_type=0, flags=0, purchase_cost=100),
                                     SimpleNamespace(id=2, vehicle_type=0, flags=1, purchase_cost=50)])
        stage = 0
        calls = []
        def request(kind, **kw):
            nonlocal stage
            calls.append((kind, kw.get("argument")))
            if kind == 23:
                state.status = 4
                if kw["argument"] == 0xFFFE:
                    state.command_result = 0
                    return
                stage += 1
                state.command_result, state.command_cost = 1, 0 if zero_cost else 50
            else:
                state.status = 6
                rows = {0: [], 1: [(4, 1, 4), (5, 2, 4)],
                    2: [(4, 1, 4), (5, 2, 4), (3, 0, 5 if broken else 4)],
                    3: [(4, 1, 4), (5, 2, 4), (3, 0, 4), (6, 1, 6)],
                    4: [(4, 1, 4), (5, 2, 4), (3, 0, 4), (6, 1, 6), (7, 8, 7)]}[stage]
                state.vehicles = [SimpleNamespace(id=i, vehicle_type=0, owner=0, role_flags=r, consist_head_id=h) for i, r, h in rows]
                state.vehicle_count = len(rows)
        return state, request, calls

    def test_network_flow_checks_ids_and_retry(self):
        state, request, calls = self.make_client()
        fixture.verify_network_wagon_purchases(state, request, (1, 2))
        self.assertIn((23, 0xFFFE), calls)
        self.assertEqual(sum(kind == 23 for kind, _ in calls), 5)

    def test_bad_consist_or_truncation_or_nonnetwork_rejected(self):
        for kwargs, message in (({"broken": True}, "did not join"), ({"truncated": True}, "truncated"),
                                ({"networked": False}, "networked company"), ({"zero_cost": True}, "invalid authoritative cost")):
            state, request, _ = self.make_client(**kwargs)
            with self.assertRaisesRegex(RuntimeError, message):
                fixture.verify_network_wagon_purchases(state, request, (1, 2))

if __name__ == "__main__":
    unittest.main()
