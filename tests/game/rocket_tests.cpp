#include "game/shared/rocket.h"

#include <algorithm>
#include <cstdint>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace {

using Catch::Approx;

TEST_CASE("a rocket flies straight at 30 m/s and expires on an open map", "[rocket]") {
    eng::PhysicsWorld world;
    auto rocket = game::launch_rocket(4, 202, game::Team::B, {2, 1, 0}, {0, 0, -1});
    CHECK(rocket.view.shooter == 4);
    CHECK(rocket.view.input_sequence == 202);
    CHECK(rocket.team == game::Team::B);
    for (int i = 0; i < 60; ++i) {
        REQUIRE_FALSE(game::step_rocket(rocket, world));
    }
    CHECK(rocket.view.position.x == 2.0f);
    CHECK(rocket.view.position.y == 1.0f);
    CHECK(rocket.view.position.z == Approx(-30.0f));
    for (std::uint32_t i = 61; i < game::kRocketLifetimeTicks; ++i) {
        REQUIRE_FALSE(game::step_rocket(rocket, world));
    }
    CHECK(game::step_rocket(rocket, world));
}

TEST_CASE("a rocket stops on the near side of a wall and cover blocks the blast", "[rocket]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 1, -0.3f}, {3, 2, 0.1f});
    world.optimize();
    auto rocket = game::launch_rocket(0, 1, game::Team::A, {0, 1, 0}, {0, 0, -1});
    game::PlayerState victim;
    victim.position = {0, 0, -0.9f};
    const game::RocketTarget targets[] = {{victim.position}};
    REQUIRE(game::step_rocket(rocket, world, targets));
    CHECK(rocket.view.position.z == Approx(-0.2f + game::kRocketRadius));
    const auto blast = game::rocket_blast(world, rocket.view.position, victim, false);
    CHECK(blast.damage == 0.0f);
    CHECK(blast.impulse == glm::vec3{});
}

TEST_CASE("rockets hit the nearest capsule, including a player crossing the path", "[rocket]") {
    eng::PhysicsWorld world;
    auto rocket = game::launch_rocket(0, 1, game::Team::A, {0, 1, 0}, {0, 0, -1});
    game::PlayerState victim;
    victim.position = {0, 0, -0.7f};
    const game::RocketTarget targets[] = {{{0, 0, -0.9f}}, {victim.position}};
    REQUIRE(game::step_rocket(rocket, world, targets));
    CHECK(rocket.view.position.z == Approx(-0.25f));
    const auto blast = game::rocket_blast(world, rocket.view.position, victim, false);
    CHECK(blast.damage == 100.0f);
    CHECK(blast.impulse.z < 0.0f);

    auto inside = game::launch_rocket(0, 2, game::Team::A, {0, 1, -0.6f}, {0, 0, 1});
    REQUIRE(game::step_rocket(inside, world, targets));
    CHECK(inside.view.position.z == -0.6f);

    auto high = game::launch_rocket(0, 3, game::Team::A, {0, 1.5f, 0}, {0, 0, -1});
    const game::RocketTarget crouched[] = {{victim.position, 0.4f, game::kMove.crouch_height}};
    CHECK_FALSE(game::step_rocket(high, world, crouched));
}

TEST_CASE("rocket damage reaches 30 at four metres and the shooter takes half", "[rocket]") {
    CHECK(game::rocket_damage_at(0) == 100.0f);
    CHECK(game::rocket_damage_at(2) == 65.0f);
    CHECK(game::rocket_damage_at(4) == 30.0f);
    CHECK(game::rocket_damage_at(4.001f) == 0.0f);
    CHECK(game::rocket_damage_at(0, true) == 50.0f);
    CHECK(game::rocket_damage_at(4, true) == 15.0f);

    eng::PhysicsWorld world;
    game::PlayerState state;
    const glm::vec3 origin{-2.4f, 1, 0};
    const auto splash = game::rocket_blast(world, origin, state, false);
    const auto self = game::rocket_blast(world, origin, state, true);
    CHECK(splash.damage == Approx(65));
    CHECK(self.damage == Approx(32.5));
    CHECK(self.impulse.x > 0.0f);
    CHECK(self.impulse == splash.impulse);
    const auto distant = game::rocket_blast(world, {-5, 1, 0}, state, false);
    CHECK(distant.damage == 0.0f);
    CHECK(distant.impulse == glm::vec3{});
}

TEST_CASE("an impulse interrupts a mantle and adds to existing velocity", "[rocket][movement]") {
    game::PlayerState state;
    state.velocity = {1, 2, 3};
    state.tech.mantle_ticks = 4;
    state.tech.mantle_target = {1, 2, 1};
    game::apply_rocket_impulse(state, {});
    REQUIRE(state.tech.mantle_ticks == 4);
    game::apply_rocket_impulse(state, {-2, 5, 1});
    CHECK(state.velocity == glm::vec3(-1, 7, 4));
    CHECK(state.tech.mantle_ticks == 0);
    CHECK(state.tech.mantle_target == glm::vec3{});
}

TEST_CASE("a rocket at the shooter's feet launches them higher than a jump", "[rocket][movement]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, -0.5f, 0}, {20, 0.5f, 20});
    world.optimize();
    const auto apex = [&](bool rocket_jump) {
        game::PlayerState state;
        state.position.y = 0.1f;
        eng::CharacterController controller{world, state.position};
        for (int i = 0; i < 30; ++i) {
            game::advance_player(state, {}, game::kTickSeconds, controller, world);
        }
        REQUIRE(state.on_ground);
        if (rocket_jump) {
            const auto eye = state.position + glm::vec3{0, game::eye_height_for(state), 0};
            auto rocket = game::launch_rocket(0, 1, game::Team::A, eye, {0, -1, 0});
            for (int i = 0; i < 3; ++i) {
                REQUIRE_FALSE(game::step_rocket(rocket, world));
            }
            REQUIRE(game::step_rocket(rocket, world));
            const auto blast = game::rocket_blast(world, rocket.view.position, state, true);
            CHECK(blast.damage == 50.0f);
            game::apply_rocket_impulse(state, blast.impulse);
            CHECK_FALSE(state.on_ground);
        }
        float peak = 0.0f;
        for (int tick = 0; tick < 120; ++tick) {
            game::InputCommand cmd;
            game::set_button(cmd, game::Button::Jump, !rocket_jump && tick == 0);
            game::advance_player(state, cmd, game::kTickSeconds, controller, world);
            peak = std::max(peak, state.position.y);
        }
        CHECK(state.on_ground);
        return peak;
    };
    const auto jump = apex(false);
    const auto launch = apex(true);
    CHECK(jump > 1.0f);
    CHECK(launch > jump + 1.0f);
}

}  // namespace
