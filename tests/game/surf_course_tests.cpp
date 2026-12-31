#include "game/shared/surf_run.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

#include "game/shared/input_command.h"
#include "game/shared/map_geometry.h"
#include "game/shared/player_movement.h"
#include "tests/game/arena_markers.h"
#include "tests/game/skyline.h"

namespace {

TEST_CASE("Skyline times an uninterrupted ride and recovers at the last earned gate",
          "[movement][surf][skyline]") {
    const auto course = test::load_arena("surf_skyline.glb");
    REQUIRE(course);
    const auto& map = course->second;
    REQUIRE(map.surf_gates.size() == 3);
    REQUIRE(map.spawns.size() == 1);
    const auto& spawn = map.spawns.front();
    eng::PhysicsWorld world;
    game::add_map_collision(world, course->first);
    eng::CharacterController controller{world, spawn};

    game::SurfRun run;
    game::PlayerState rider;
    rider.position = spawn;

    // Waiting for a rider to capture the mouse must be free, including
    // the small drop from the spawn point onto the deck.
    for (std::uint32_t tick = 1; tick <= 90; ++tick) {
        const auto before = rider;
        game::advance_player(rider, {}, game::kTickSeconds, controller, world, game::kSurfMove,
                             map.traversal, tick);
        REQUIRE_FALSE(game::advance_surf_run(run, map, spawn, before, rider));
    }
    REQUIRE(rider.on_ground);
    CHECK(run.elapsed_ticks == 0);
    bool fell = false;
    bool retry = false;
    SECTION("clean finish") {}
    SECTION("miss the orange bank on the second drop") {
        fell = true;
    }
    SECTION("retry the transfer in midair") {
        retry = true;
    }

    bool recovered = false;
    for (std::uint32_t tick = 1; tick <= 1800 && !run.finished; ++tick) {
        auto command = test::skyline_line(rider, tick);
        if (fell && !recovered && run.next_gate == 1)
            game::set_button(command, game::Button::Left, false);
        const auto before = rider;
        game::advance_player(rider, command, game::kTickSeconds, controller, world, game::kSurfMove,
                             map.traversal, tick);
        const bool try_again =
            retry && !recovered && run.next_gate == 2 && rider.position.z < -54.0f;
        const auto action = try_again ? game::SurfAction::Retry : game::SurfAction::None;
        if (auto reset = game::advance_surf_run(run, map, spawn, before, rider, action)) {
            CAPTURE(tick, run.next_gate, rider.position.y);
            REQUIRE_FALSE(recovered);
            REQUIRE((try_again || rider.position.y < map.objectives.kill_height));
            REQUIRE(run.next_gate == (fell ? 1u : 2u));
            CHECK(game::on_surf_gate(*reset, map.surf_gates[run.next_gate - 1]));
            CHECK(run.assisted);
            recovered = true;
            rider = {};
            rider.position = *reset;
        }
    }

    REQUIRE(run.finished);
    CHECK(run.next_gate == 3);
    CHECK(recovered == (fell || retry));
    CHECK(run.assisted == recovered);
    CHECK(run.splits[0] > 0);
    CHECK(run.splits[0] < run.splits[1]);
    CHECK(run.splits[1] < run.splits[2]);
    CHECK(run.splits[2] == run.elapsed_ticks);
    const auto restart =
        game::advance_surf_run(run, map, spawn, rider, rider, game::SurfAction::Restart);
    REQUIRE(restart);
    CHECK(*restart == spawn);
    CHECK_FALSE(run.assisted);
    CHECK_FALSE(run.finished);
    CHECK(run.next_gate == 0);
    CHECK(run.elapsed_ticks == 0);
    CHECK(run.splits == game::SurfRun{}.splits);
}

}  // namespace
