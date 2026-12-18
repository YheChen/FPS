#include "game/shared/snapshot_history.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

TEST_CASE("only acknowledgements for recent, delivered snapshots select a baseline",
          "[snapshot][history]") {
    game::SnapshotHistory history;
    CHECK(history.latest() == 0);
    CHECK_FALSE(history.baseline());
    for (std::uint32_t tick : {3u, 6u, 12u, 15u}) {
        game::Snapshot snapshot;
        snapshot.server_tick = tick;
        history.remember(snapshot);
    }
    history.acknowledge(1, 9);    // never sent
    history.acknowledge(2, 999);  // in the future
    CHECK_FALSE(history.baseline());
    history.acknowledge(3, 12);
    history.acknowledge(4, 6);  // older baseline in newer input
    history.acknowledge(2, 0);  // reordered input
    REQUIRE(history.baseline());
    CHECK(history.baseline()->server_tick == 12);
    history.acknowledge(5, 0);
    CHECK_FALSE(history.baseline());
    history.acknowledge(6, 15);
    REQUIRE(history.baseline());
    for (std::uint32_t i = 1; i <= 32; ++i) {
        game::Snapshot snapshot;
        snapshot.server_tick = 15 + 3 * i;
        history.remember(snapshot);
        history.remember(snapshot);
        CHECK((history.baseline() != nullptr) == (i < 32));
    }
    CHECK(history.frames().size() == 32);
    CHECK(history.latest() == 111);
    history.acknowledge(7, 15);
    CHECK_FALSE(history.baseline());
    history.acknowledge(8, 111);
    REQUIRE(history.baseline());
    CHECK(history.baseline()->server_tick == 111);
}
