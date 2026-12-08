#include <catch2/catch_test_macros.hpp>

#include "presentation_3d/NativeNewsAlertQueue.hpp"

#include <vector>

TEST_CASE("Native news alert queue preserves chronology across newest-first snapshots", "[presentation_3d][news]") {
    ttd3d::presentation::NativeNewsAlertQueue<int> queue;
    queue.AppendNewestFirst(std::vector<int>{3, 2, 1});
    queue.AppendNewestFirst(std::vector<int>{5, 4});

    REQUIRE(queue.Size() == 5);
    for (int expected = 1; expected <= 5; ++expected) {
        int actual = -1;
        REQUIRE(queue.TryPop(actual));
        CHECK(actual == expected);
    }

    int empty = -1;
    CHECK_FALSE(queue.TryPop(empty));

    queue.AppendNewestFirst(std::vector<int>{8, 7, 6});
    queue.Clear();
    CHECK(queue.IsEmpty());
}
