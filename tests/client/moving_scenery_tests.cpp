#include "game/client/moving_scenery.h"

#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/shared/traversal.h"

namespace {

glm::vec3 hinge(const glm::mat4& leaf) {
    return glm::vec3{leaf * glm::vec4{-0.5f, 0, 0, 1}};
}

TEST_CASE("a door swings about the jamb and reverses from its current angle", "[moving]") {
    game::Traversal map;
    map.doors.push_back({{-12, 1.75f, 6}, {1.8f, 3.5f, 0.1f}});
    game::MovingScenery scenery;
    const auto closed = scenery.update(map, 0, 0, 0).front().model;
    CHECK(glm::vec3(closed[3]) == map.doors.front().center);
    CHECK(glm::vec3(closed[0]) == glm::vec3(1.8f, 0, 0));
    const auto swinging = scenery.update(map, 1, 0, 0.125f).front().model;
    CHECK(glm::distance(hinge(closed), hinge(swinging)) < 0.0001f);
    CHECK(swinging[3].x < closed[3].x);
    CHECK(swinging[3].x > hinge(closed).x);
    CHECK(swinging[3].z < closed[3].z);
    const auto reversed = scenery.update(map, 0, 0, 0.0625f).front().model;
    CHECK(reversed[3].x > swinging[3].x);
    CHECK(reversed[3].x < closed[3].x);
    CHECK(scenery.update(map, 0, 0, 1).front().model == closed);

    const auto open = scenery.update(map, 1, 0, 0, true).front().model;
    CHECK(glm::distance(hinge(closed), hinge(open)) < 0.0001f);
    CHECK(glm::distance(glm::vec3(open[3]), glm::vec3(-12.9f, 1.75f, 5.1f)) < 0.0001f);
    scenery.reset();
    CHECK(scenery.update(map, 0, 0, 0).front().model == closed);
}

TEST_CASE("door bits independently pose wood and steel leaves on both axes", "[moving]") {
    game::Traversal map;
    map.doors.push_back({{1, 1, 2}, {2, 2, 0.1f}});
    game::MovingScenery scenery;
    const auto wood = scenery.update(map, 0, 0, 0);
    const auto wood_count = wood.size();
    const auto wood_tint = wood.front().tint;
    map.doors.push_back({{3, 1, 4}, {0.1f, 2, 2}, true});
    scenery.reset();
    const auto parts = scenery.update(map, 2, 0, 0);
    REQUIRE(parts.size() > wood_count);
    CHECK(glm::vec3(parts.front().model[3]) == map.doors.front().center);
    CHECK(parts[wood_count].tint != wood_tint);
    CHECK(glm::distance(glm::vec3(parts[wood_count].model[3]), glm::vec3(2, 1, 5)) < 0.0001f);
}

TEST_CASE("ladder parts stay at the wall behind the climb volume", "[moving]") {
    game::Traversal map;
    map.ladders.push_back({{6.8f, 2.1f, 16}, {1, 4.2f, 1.5f}, {-1, 0, 0}});
    game::MovingScenery scenery;
    const auto parts = scenery.update(map, 0, 0, 0);
    REQUIRE_FALSE(parts.empty());
    for (const auto& part : parts) {
        CHECK(part.model[3].x > 7.1f);
        CHECK(part.model[3].x < 7.3f);
    }
}

TEST_CASE("the lift deck follows the movement tick independently of frame time", "[moving]") {
    game::Traversal map;
    const game::Lift lift{{16, -0.12f, -7.5f}, {2.4f, 0.24f, 2.4f}, {16, 4.08f, -7.5f}};
    map.lifts.push_back(lift);
    game::MovingScenery scenery;
    for (std::uint32_t tick = 0; tick <= game::kLiftCycleTicks; tick += 30) {
        const auto parts = scenery.update(map, 0, tick, 0);
        REQUIRE_FALSE(parts.empty());
        const auto center = game::lift_position(lift, tick);
        CHECK(glm::vec3(parts.front().model[3]) == center);
        CHECK(parts.front().model[1].y == lift.size.y);
        CHECK(parts.back().model[3].y > center.y);
    }
}

}  // namespace
