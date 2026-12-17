"""Networked wagon purchase checks for the disposable native multiplayer fixture.

A synchronized server, owned company, and built rail depot are required. The
fixture does not force a disconnect mid-command: doing that deterministically
requires a server-side pause or command queue hook the public bridge lacks.
"""


def verify_network_wagon_purchases(state, request, depot):
    def networked():
        if not (int(state.native_game_mode) & 0x100) or not int(state.company_valid):
            raise RuntimeError("Wagon fixture lost its networked company")

    def fleet():
        networked()
        request(32, timeout_seconds=30)
        if int(state.status) != 6 or int(state.vehicles_truncated) or int(state.engines_truncated):
            raise RuntimeError("Wagon fixture received an invalid or truncated fleet snapshot")
        return {int(v.id): (int(v.role_flags), int(v.consist_head_id))
                for v in state.vehicles[:int(state.vehicle_count)]
                if int(v.vehicle_type) == 0 and int(v.owner) == int(state.local_company)}

    def buy(engine_id, before, locomotive):
        networked()
        request(23, x=depot[0], y=depot[1], argument=engine_id, timeout_seconds=30)
        if int(state.status) != 4 or int(state.command_result) != 1:
            raise RuntimeError(f"Network purchase rejected: engine={engine_id}, error={int(state.command_error)}")
        if int(state.command_cost) <= 0:
            raise RuntimeError(f"Network purchase returned invalid authoritative cost {int(state.command_cost)}")
        after = fleet()
        added = set(after) - set(before)
        choices = {i for i in added if after[i][0] & 1} if locomotive else added
        if len(choices) != 1:
            raise RuntimeError(f"Unexpected new vehicle IDs {sorted(added)} (primary candidates {sorted(choices)})")
        return choices.pop(), after

    before = fleet()
    choices = list(state.engines[:int(state.engine_count)])
    wagons = sorted((e for e in choices if int(e.vehicle_type) == 0 and int(e.flags) & 1), key=lambda e: (int(e.purchase_cost), int(e.id)))
    engines = sorted((e for e in choices if int(e.vehicle_type) == 0 and not int(e.flags) & 1), key=lambda e: (int(e.purchase_cost), int(e.id)))
    if not engines or not wagons:
        raise RuntimeError("Network fixture requires a buildable engine and wagon")
    engine_type, wagon_type = int(engines[0].id), int(wagons[0].id)
    first, one = buy(engine_type, before, True)
    request(23, x=depot[0], y=depot[1], argument=0xFFFE, timeout_seconds=30)
    if int(state.status) != 4 or int(state.command_result) != 0:
        raise RuntimeError("Invalid network purchase unexpectedly succeeded")
    wagon, attached = buy(wagon_type, one, False)
    if attached[wagon][0] & 8 or attached[wagon][1] != first:
        raise RuntimeError(f"New wagon {wagon} did not join sole engine {first}: {attached[wagon]}")
    second, two = buy(engine_type, attached, True)
    free, final = buy(wagon_type, two, False)
    if not final[free][0] & 8 or final[wagon][1] != first:
        raise RuntimeError(f"Two-engine ambiguity moved wagon {free} or disturbed existing wagon {wagon}")
    print(f"PASS: network purchase retry and cost; wagon {wagon} attached to {first}, wagon {free} remains free with engines {first}/{second}")
    print("NOT TESTED: disconnect during an in-flight purchase or move (no deterministic bridge hook)")
