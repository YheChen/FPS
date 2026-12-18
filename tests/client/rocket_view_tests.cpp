#include "game/client/rocket_view.h"

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace {

constexpr glm::vec3 velocity{0, 0, -game::kRocketSpeed};
const game::FireEventMsg launch{1, game::kRocketSlot, 12, {}, {{velocity}}};

TEST_CASE("confirmed launches fill gaps between snapshots without rewinding", "[client][rocket]") {
    game::RocketViews rockets;
    auto bullet = launch;
    bullet.slot = 0;
    rockets.launch(bullet);
    REQUIRE(rockets.active().empty());
    rockets.advance(1.0f);  // no snapshot yet and no flight to advance
    rockets.launch(launch);
    REQUIRE(rockets.active().size() == 1);
    CHECK(rockets.active().front().velocity == velocity);
    rockets.advance(1.0f);
    CHECK(rockets.active().front().position.z > -1.51f);
    CHECK(rockets.active().front().position.z < -1.49f);
    rockets.snapshot({{1, 12, {0, 0, -3}, velocity}}, 6);
    rockets.launch(launch);
    REQUIRE(rockets.active().size() == 1);
    CHECK(rockets.active().front().position.z == -3.0f);
    rockets.snapshot({}, 9);
    CHECK(rockets.active().empty());
}

TEST_CASE("an impact removes only its own flight even ahead of a snapshot", "[client][rocket]") {
    game::RocketViews rockets;
    rockets.launch(launch);
    rockets.explode({1, 12, {}, 7});
    REQUIRE(rockets.active().empty());
    rockets.snapshot({{1, 12, {}, velocity}, {1, 13, {}, velocity}, {0, 12, {}, velocity}}, 6);
    REQUIRE(rockets.active().size() == 2);
    CHECK(rockets.active()[0].input_sequence == 13);
    CHECK(rockets.active()[1].shooter == 0);
}

}  // namespace
