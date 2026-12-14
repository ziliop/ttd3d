#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeOrderInsertGuard.hpp"

using ttd3d::presentation::NativeOrderInsertGuard;

TEST_CASE("NativeOrderInsertGuard correlates acks and supports rapid consecutive clicks without waiting for refresh", "[presentation_3d][orders]") {
    NativeOrderInsertGuard guard;

    const auto d1 = guard.TryBeginInsert(1, 5, 42, 10, 0, 100, false);
    REQUIRE(d1.allowed);
    CHECK(d1.order_index == 0);
    CHECK(d1.request_id > 0);
    CHECK(guard.HasInFlight(42));

    // Second click while first is still unacknowledged is blocked.
    const auto d_dup = guard.TryBeginInsert(1, 5, 42, 11, 0, 100, false);
    CHECK_FALSE(d_dup.allowed);
    CHECK(d_dup.blocked_in_flight);

    // Unrelated request ID does not clear vehicle 42.
    CHECK_FALSE(guard.OnCommandResult(d1.request_id + 999, true, 100));
    CHECK(guard.HasInFlight(42));

    // Authoritative ack unblocks immediately and advances confirmed floor even before fleet snapshot refreshes.
    REQUIRE(guard.OnCommandResult(d1.request_id, true, 100));
    CHECK_FALSE(guard.HasInFlight(42));

    const auto d2 = guard.TryBeginInsert(1, 5, 42, 11, 0, 100, false);
    REQUIRE(d2.allowed);
    CHECK(d2.order_index == 1);
    CHECK(d2.request_id != d1.request_id);
}

TEST_CASE("NativeOrderInsertGuard unblocks immediately on rejection for valid retry", "[presentation_3d][orders]") {
    NativeOrderInsertGuard guard;

    const auto d1 = guard.TryBeginInsert(1, 5, 7, 99, 2, 50, false);
    REQUIRE(d1.allowed);
    CHECK(d1.order_index == 2);

    // Native bridge rejects the invalid station order -> vehicle unblocks at original index 2.
    REQUIRE(guard.OnCommandResult(d1.request_id, false, 50));
    CHECK_FALSE(guard.HasInFlight(7));

    const auto retry = guard.TryBeginInsert(1, 5, 7, 12, 2, 50, false);
    REQUIRE(retry.allowed);
    CHECK(retry.order_index == 2);
}

TEST_CASE("NativeOrderInsertGuard handles truncated order snapshots without stalling", "[presentation_3d][orders]") {
    NativeOrderInsertGuard guard;

    const auto d1 = guard.TryBeginInsert(1, 5, 9, 1, 3, 200, true);
    REQUIRE(d1.allowed);
    CHECK(d1.order_index == 3);
    REQUIRE(guard.OnCommandResult(d1.request_id, true, 200));

    // Even when fleet_serial advances with truncated orders and stale count 3, confirmed floor 4 is preserved.
    const auto d2 = guard.TryBeginInsert(1, 5, 9, 2, 3, 201, true);
    REQUIRE(d2.allowed);
    CHECK(d2.order_index == 4);
}

TEST_CASE("NativeOrderInsertGuard resets cleanly on save/load epoch or map_generation change", "[presentation_3d][orders]") {
    NativeOrderInsertGuard guard;

    const auto d1 = guard.TryBeginInsert(1, 5, 42, 10, 0, 100, false);
    REQUIRE(d1.allowed);
    CHECK(guard.HasInFlight(42));

    // QuickLoad increments map_generation 5 -> 7: pending state clears immediately.
    const auto after_load = guard.TryBeginInsert(1, 7, 42, 10, 1, 105, false);
    REQUIRE(after_load.allowed);
    CHECK(after_load.order_index == 1);
}
