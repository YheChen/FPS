#include "game/shared/visibility.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>

#include "game/shared/footsteps.h"
#include "game/shared/grenade.h"
#include "game/shared/protocol.h"

namespace {

game::VisibilityQuery opponents() {
    game::VisibilityQuery q;
    q.viewer.flags = game::kFlagAlive | game::kFlagOnGround;
    q.target.flags = game::kFlagAlive | game::kFlagOnGround;
    q.target.position.z = -10;
    q.target.player_id = 1;
    q.tick = 100;
    return q;
}

TEST_CASE("a solid wall hides enemies unless the team or radar reveals them", "[visibility]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -5}, {10, 2, 0.2f});
    auto q = opponents();
    std::uint32_t rays = 0;
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    REQUIRE(rays > 0);
    rays = 0;
    q.teammates = true;
    CHECK(game::should_replicate(q, world, {}, rays));
    q.teammates = false;
    q.radar = true;
    CHECK(game::should_replicate(q, world, {}, rays));
    CHECK(rays == 0);
}

TEST_CASE("either player can round a corner within the latency lead", "[visibility]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -5}, {1.2f, 2, 0.05f});
    auto q = opponents();
    std::uint32_t rays = 0;
    SECTION("the viewer strafes into view") {
        q.viewer.velocity.x = 9;
    }
    SECTION("the airborne target steps out silently") {
        q.target.velocity.x = -9;
        q.target.flags = game::kFlagAlive;
    }
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    // 150 ms each way plus interpolation and margin projects a 9 m/s
    // player 2.775 m sideways. At the wall that clears the 1.2 m corner.
    q.rtt_seconds = 0.3f;
    CHECK(game::should_replicate(q, world, {}, rays));
}

TEST_CASE("side eyes and exposed capsule extremities reveal a target", "[visibility]") {
    eng::PhysicsWorld world;
    auto q = opponents();
    std::uint32_t rays = 0;
    SECTION("a narrow pillar") {
        world.add_static_box({0, 2, -5}, {0.2f, 2, 0.1f});
        CHECK(game::should_replicate(q, world, {}, rays));
    }
    SECTION("only the standing head is exposed") {
        world.add_static_box({0, 0.8f, -5}, {10, 0.8f, 0.1f});
        CHECK(game::should_replicate(q, world, {}, rays));
        q.target.flags |= game::kFlagCrouching;
        CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    }
    SECTION("feet under a suspended wall") {
        world.add_static_box({0, 2, -5}, {10, 1, 0.1f});
        CHECK(game::should_replicate(q, world, {}, rays));
    }
}

TEST_CASE("smoke blocks sight until the shared cloud expires", "[visibility][smoke]") {
    const eng::PhysicsWorld world;
    auto q = opponents();
    std::uint32_t rays = 0;
    const game::SmokeCloud smoke[] = {{{0, 0, -5}, 0}};
    CHECK_FALSE(game::should_replicate(q, world, smoke, rays));
    q.tick = game::kSmokeTicks;
    CHECK(game::should_replicate(q, world, smoke, rays));
}

TEST_CASE("only moving boots in hearing range reveal an occluded player", "[visibility]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -5}, {10, 2, 0.1f});
    auto q = opponents();
    std::uint32_t rays = 0;
    q.target.flags |= game::kFlagCrouching;
    q.target.velocity.x = 2.7f;
    CHECK(game::should_replicate(q, world, {}, rays));
    q.target.position.z = -11;
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    q.target.flags = game::kFlagAlive | game::kFlagOnGround;
    q.target.velocity.x = 6;
    CHECK(game::should_replicate(q, world, {}, rays));
    q.target.flags = game::kFlagAlive;
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    q.target.flags = game::kFlagOnGround;
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    q.target.flags = game::kFlagAlive | game::kFlagOnGround;
    q.target.position.z = -61;
    q.target.velocity.x = 9.3f;
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    CHECK(game::footstep_hearing_range(9.3f, false) > game::footstep_hearing_range(6.0f, false));
}

TEST_CASE("Light step conceals an occluded runner beyond four metres", "[visibility][class]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -2}, {10, 2, 0.1f});
    auto q = opponents();
    q.target.velocity.x = 9.3f;
    q.target.position.z = -4.01f;
    std::uint32_t rays = 0;
    REQUIRE(game::should_replicate(q, world, {}, rays));
    q.target.light_step = true;
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
    q.target.position.z = -4.0f;
    CHECK(game::should_replicate(q, world, {}, rays));
}

TEST_CASE("recent visibility lasts half a second from the last direct sighting", "[visibility]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -5}, {10, 2, 0.1f});
    auto q = opponents();
    std::uint32_t rays = 0;
    CHECK_FALSE(game::recently_visible(1, std::nullopt));
    q.recently_seen = game::recently_visible(q.tick, 70);
    CHECK(game::should_replicate(q, world, {}, rays));
    q.recently_seen = game::recently_visible(++q.tick, 70);
    CHECK_FALSE(game::should_replicate(q, world, {}, rays));
}

}  // namespace
