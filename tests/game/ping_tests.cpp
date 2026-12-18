#include "game/shared/ping.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glm/glm.hpp>

#include "engine/physics/character_controller.h"
#include "game/shared/grenade.h"
#include "game/shared/player_movement.h"

namespace {

constexpr eng::CharacterConfig capsule{};
constexpr glm::vec3 eye{0, 1, 0};
constexpr glm::vec3 ahead{0, 0, -1};
constexpr game::PingEnemy opponent{{0, 0, -10}, capsule.radius, capsule.height};

TEST_CASE("a ping marks the nearest visible enemy even on an objective", "[ping]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -15}, {5, 2, 0.1f});
    const game::PingEnemy enemies[] = {opponent, {{0, 0, -5}, capsule.radius, capsule.height}};
    const game::PingTarget targets[] = {{game::PingKind::Objective, {0, 1, -5}, 1.2f}};
    const auto hit = game::resolve_ping(world, eye, ahead, enemies, targets, {}, 0);
    REQUIRE(hit);
    CHECK(hit->kind == game::PingKind::Enemy);
    CHECK(hit->position.z == Catch::Approx(-5.0f + capsule.radius).margin(0.001f));
}

TEST_CASE("a ping clears low cover only for an exposed head", "[ping]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 0.7f, -5}, {5, 0.7f, 0.1f});
    const glm::vec3 standing_eye{0, game::kMove.eye_height, 0};
    game::PingEnemy enemies[] = {opponent};
    const auto hit = game::resolve_ping(world, standing_eye, ahead, enemies, {}, {}, 0);
    REQUIRE(hit);
    CHECK(hit->kind == game::PingKind::Enemy);
    enemies[0].height = capsule.crouch_height;
    CHECK_FALSE(game::resolve_ping(world, standing_eye, ahead, enemies, {}, {}, 0));
}

TEST_CASE("a wall in front of an enemy receives a location ping", "[ping]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -5}, {5, 2, 0.1f});
    const game::PingEnemy enemies[] = {opponent};
    const auto hit = game::resolve_ping(world, eye, ahead, enemies, {}, {}, 0);
    REQUIRE(hit);
    CHECK(hit->kind == game::PingKind::Location);
    CHECK(hit->position.z == Catch::Approx(-4.9f));
}

TEST_CASE("a ping cannot reveal an enemy through smoke", "[ping][smoke]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -15}, {5, 2, 0.1f});
    const game::PingEnemy enemies[] = {opponent};
    const game::SmokeCloud smoke[] = {{{0, 0, -5}, 0}};
    const auto hidden =
        game::resolve_ping(world, eye, ahead, enemies, {}, smoke, game::kSmokeGrowTicks);
    REQUIRE(hidden);
    CHECK(hidden->kind == game::PingKind::Location);
    CHECK(hidden->position.z == Catch::Approx(-14.9f));
    const auto visible =
        game::resolve_ping(world, eye, ahead, enemies, {}, smoke, game::kSmokeTicks);
    REQUIRE(visible);
    CHECK(visible->kind == game::PingKind::Enemy);
}

TEST_CASE("aiming near a pickup or objective snaps to the closest active marker", "[ping]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -15}, {5, 2, 0.1f});
    const game::PingTarget objective{game::PingKind::Objective, {0, 1.15f, -10}, 1.2f};
    const game::PingTarget pickup{game::PingKind::Pickup, {0, 0.62f, -5}, 0.65f};
    const game::PingTarget both[] = {objective, pickup};
    const auto item = game::resolve_ping(world, eye, ahead, {}, both, {}, 0);
    REQUIRE(item);
    CHECK(item->kind == game::PingKind::Pickup);
    CHECK(item->position == pickup.position);

    const game::PingTarget remaining[] = {objective};
    const auto point = game::resolve_ping(world, eye, ahead, {}, remaining, {}, 0);
    REQUIRE(point);
    CHECK(point->kind == game::PingKind::Objective);
    CHECK(point->position == objective.position);
}

TEST_CASE("marker aim tolerance cannot reach through a wall or around a corner", "[ping]") {
    eng::PhysicsWorld world;
    SECTION("the pickup radius extends in front of a thin wall") {
        world.add_static_box({0, 2, -5}, {5, 2, 0.05f});
        const game::PingTarget items[] = {{game::PingKind::Pickup, {0, 1, -5.2f}, 0.65f}};
        const auto hit = game::resolve_ping(world, eye, ahead, {}, items, {}, 0);
        REQUIRE(hit);
        CHECK(hit->kind == game::PingKind::Location);
    }
    SECTION("a pillar hides the objective but misses the crosshair") {
        world.add_static_box({0.5f, 2, -5}, {0.2f, 2, 0.2f});
        const game::PingTarget points[] = {{game::PingKind::Objective, {1, 1, -10}, 1.2f}};
        CHECK_FALSE(game::resolve_ping(world, eye, ahead, {}, points, {}, 0));
    }
}

TEST_CASE("open space and targets beyond 80 metres yield no ping", "[ping]") {
    eng::PhysicsWorld world;
    CHECK_FALSE(game::resolve_ping(world, eye, ahead, {}, {}, {}, 0));
    world.add_static_box({0, 2, -90}, {5, 2, 0.1f});
    const game::PingEnemy enemies[] = {{{0, 0, -82}, capsule.radius, capsule.height}};
    const game::PingTarget targets[] = {{game::PingKind::Objective, {0, 1, -81}, 1.2f}};
    CHECK_FALSE(game::resolve_ping(world, eye, ahead, enemies, targets, {}, 0));
}

}  // namespace
