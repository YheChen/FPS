#include "game/shared/player_movement.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>

#include "game/shared/map_geometry.h"
#include "game/shared/prediction.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

namespace {

using Catch::Approx;

TEST_CASE("Surf Lab carries a strafe up either bank, over the lip and onto the landing",
          "[movement][surf]") {
    const auto lab = test::load_arena("surf_lab.glb");
    REQUIRE(lab);
    eng::PhysicsWorld world;
    game::add_map_collision(world, lab->first);
    REQUIRE(lab->second.spawns.size() == 2);
    for (const auto& spawn : lab->second.spawns) {
        game::PlayerState state;
        state.position = spawn;
        eng::CharacterController controller{world, spawn};
        const auto strafe = spawn.x > 0.0f ? game::Button::Right : game::Button::Left;
        bool launched = false;
        bool ascending = false;
        bool cleared_lip = false;
        for (int tick = 0; tick < 320; ++tick) {
            game::InputCommand command;
            if (!launched) {
                game::set_button(command, game::Button::Forward, true);
                game::set_button(command, game::Button::Sprint, true);
            } else if (state.position.z > -6.0f) {
                game::set_button(command, strafe, true);
            }
            game::advance_player(state, command, game::kTickSeconds, controller, world,
                                 game::kSurfMove);
            if (!launched && state.position.z < 12.0f && !state.on_ground)
                launched = true;
            if (!launched)
                continue;
            if (state.on_ground)
                break;
            if (state.position.z > -6.0f && state.velocity.y > 2.0f)
                ascending = true;
            if (!cleared_lip && state.position.z < -6.1f) {
                // A predictive contact at the outgoing edge must not
                // convert forward speed into an extra jump or a stop.
                CHECK(state.velocity.z < -9.0f);
                CHECK(state.velocity.y > 1.0f);
                cleared_lip = true;
            }
        }
        REQUIRE(ascending);
        REQUIRE(cleared_lip);
        CHECK(state.on_ground);
        CHECK(state.position.z < -8.0f);
        CHECK(state.position.y == Approx(4.0f).margin(0.05f));
    }
}

TEST_CASE("Surf glides across adjoining ramp meshes and replays from mid-bank",
          "[movement][surf][prediction]") {
    eng::PhysicsWorld world;
    for (const float z : {-6.0f, 6.0f}) {
        const auto ramp = test::box({0, 2, z}, {30, 0.4f, 12}, 60.0f);
        world.add_static_mesh(ramp.mesh, ramp.transform);
    }
    game::PlayerState start;
    start.position = {0.0f, 3.5f, 5.0f};
    start.velocity = {0.0f, -4.0f, -18.0f};
    game::Prediction rider{world, start.position, {}, game::kSurfMove};
    rider.reconcile(start, 0);
    game::PlayerState snapshot;
    for (std::uint32_t tick = 1; tick <= 32; ++tick) {
        game::InputCommand command;
        command.sequence = tick;
        game::set_button(command, game::Button::Right, true);
        rider.tick(command);
        REQUIRE_FALSE(rider.state().on_ground);
        if (tick == 12)
            snapshot = rider.state();
    }
    const auto finish = rider.state();
    CHECK(snapshot.position.z > 0.0f);
    CHECK(finish.position.z < -4.0f);
    CHECK(finish.velocity.z == Approx(start.velocity.z).margin(0.1f));
    const auto replay = rider.reconcile(snapshot, 12);
    CHECK(replay.replayed == 20);
    CHECK(replay.error_meters == 0.0f);
    CHECK(rider.state().velocity == finish.velocity);
}

TEST_CASE("Surf turns under air control and limits the incoming speed of long falls",
          "[movement][surf]") {
    eng::PhysicsWorld world;
    game::PlayerState rider;
    rider.position.y = 200.0f;
    rider.velocity.z = -25.0f;
    eng::CharacterController controller{world, rider.position};
    auto normal = rider;
    game::InputCommand strafe;
    game::set_button(strafe, game::Button::Right, true);
    game::advance_player(rider, strafe, game::kTickSeconds, controller, world, game::kSurfMove);
    CHECK(rider.velocity.x > 0.0f);
    CHECK(rider.velocity.z == -25.0f);
    for (int tick = 0; tick < 200; ++tick)
        game::advance_player(rider, {}, game::kTickSeconds, controller, world, game::kSurfMove);
    CHECK(glm::length(rider.velocity) == Approx(game::kSurfMove.max_air_speed).margin(0.01f));
    game::advance_player(normal, {}, game::kTickSeconds, controller, world);
    CHECK(normal.velocity.z == -game::kMove.max_air_speed);
}

TEST_CASE("Surf cannot climb a vertical wall or turn it into ground", "[movement][surf]") {
    eng::PhysicsWorld world;
    world.add_static_box({1.0f, 4.0f, 0.0f}, {0.5f, 8.0f, 20.0f});
    game::PlayerState state;
    state.position.y = 8.0f;
    state.velocity.z = -15.0f;
    eng::CharacterController controller{world, state.position};
    game::InputCommand command;
    game::set_button(command, game::Button::Right, true);
    game::set_button(command, game::Button::Jump, true);
    for (int tick = 0; tick < 30; ++tick)
        game::advance_player(state, command, game::kTickSeconds, controller, world,
                             game::kSurfMove);
    CHECK_FALSE(state.on_ground);
    CHECK(state.position.x < 0.12f);
    CHECK(state.velocity.y < -9.0f);
    CHECK(state.velocity.z == Approx(-15.0f).margin(0.01f));
}
}  // namespace
