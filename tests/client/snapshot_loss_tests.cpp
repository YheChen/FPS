#include <catch2/catch_test_macros.hpp>

#include <cstdint>

#include "game/client/snapshot_loss.h"

TEST_CASE("HUD estimates packet loss using scheduled snapshots, not render frames", "[hud][net]") {
    game::SnapshotLoss loss;
    loss.observe(3);
    CHECK_FALSE(loss.percent());
    loss.observe(6);
    loss.observe(6);
    loss.observe(3);
    CHECK(loss.percent() == 0u);
    loss.observe(15);
    CHECK(loss.percent() == 50u);
    for (std::uint32_t tick = 18; tick <= 315; tick += 3)
        loss.observe(tick);
    CHECK(loss.percent() == 0u);
    loss.observe(3000000);
    CHECK(loss.percent() == 99u);
    loss = {};
    loss.observe(21);
    CHECK_FALSE(loss.percent());
}
