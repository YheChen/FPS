#include "game/client/minimap_plan.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/shared/box_map.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

namespace {

using Pixel = std::array<std::uint8_t, 4>;

Pixel sample(const game::MinimapPlan& plan, glm::vec3 feet) {
    const auto uv = plan.uv(feet);
    REQUIRE(uv.x >= 0.0f);
    REQUIRE(uv.x < 1.0f);
    REQUIRE(uv.y >= 0.0f);
    REQUIRE(uv.y < 1.0f);
    const auto x = static_cast<int>(uv.x * static_cast<float>(plan.width));
    const auto z = static_cast<int>(uv.y * static_cast<float>(plan.height));
    const auto index = static_cast<std::size_t>(z * plan.width + x) * 4;
    const auto& pixels = plan.layers.at(plan.layer_for(feet.y)).pixels;
    return {pixels.at(index), pixels.at(index + 1), pixels.at(index + 2), pixels.at(index + 3)};
}

TEST_CASE("the minimap traces collision at player height and leaves doorways open", "[minimap]") {
    auto meshes = test::floor(8);
    meshes.push_back(test::box({3, 1, -3}, {1, 2, 4}));
    meshes.push_back(test::box({3, 1, 3}, {1, 2, 4}));
    meshes.push_back(test::box({3, 2.5f, 0}, {1, 1, 2}));
    meshes.push_back(test::box({-4, 1, 2}, {0.1f, 2, 3}));
    meshes.back().player_clip = true;
    const auto plan = game::make_minimap_plan(meshes);
    REQUIRE_FALSE(plan.layers.empty());
    const auto floor = sample(plan, {0, 0, 0});
    const auto wall = sample(plan, {3, 0, -3});
    CHECK(floor[3] > 0);
    CHECK(wall[3] > 0);
    CHECK(wall != floor);
    CHECK(sample(plan, {3, 0, 3}) == wall);
    CHECK(sample(plan, {-4, 0, 2}) == wall);
    CHECK(sample(plan, {3, 0, 0}) == floor);
    CHECK(sample(plan, {2, 0, -3}) == floor);
    CHECK(sample(plan, {-3, 0, 3}) == floor);
}

TEST_CASE("the minimap separates a deck and its supports from the passage below", "[minimap]") {
    auto meshes = test::two_storey_building();
    meshes.push_back(test::box({1, 1, 0}, {1, 2, 2}));
    meshes.push_back(test::box({5, 4, 0}, {1, 2, 2}));
    const auto plan = game::make_minimap_plan(meshes);
    REQUIRE(plan.layers.size() >= 2);
    const auto low = plan.layer_for(0.0f);
    const auto high = plan.layer_for(3.0f);
    CHECK(plan.layers[low].floor_y == Catch::Approx(0.0f));
    CHECK(plan.layers[high].floor_y == Catch::Approx(3.0f));
    CHECK(plan.layer_for(2.0f) == low);
    CHECK(plan.layer_for(2.95f) == high);
    CHECK(plan.layer_for(-1.0f) == low);
    const auto floor = sample(plan, {3, 0, 0});
    const auto wall = sample(plan, {1, 0, 0});
    CHECK(floor != wall);
    CHECK(sample(plan, {1, 3, 0}) == floor);
    CHECK(sample(plan, {5, 0, 0}) == floor);
    CHECK(sample(plan, {5, 3, 0}) == wall);
    CHECK(sample(plan, {-4, 3, -1})[3] == 0);
}

TEST_CASE("a kit storey is selected without promoting the roof above it", "[minimap]") {
    const auto arena = test::load_arena("twinspan.glb");
    REQUIRE(arena);
    const auto plan = game::make_minimap_plan(arena->first);
    REQUIRE_FALSE(plan.layers.empty());
    CHECK(plan.layers[plan.layer_for(0.1f)].floor_y == Catch::Approx(0.0f));
    CHECK(plan.layers[plan.layer_for(4.3f)].floor_y == Catch::Approx(4.2f));
    for (const auto spawn : arena->second.spawns)
        CHECK(sample(plan, spawn)[3] > 0);
}

TEST_CASE("a player spawning on an elevated gallery sees its walkable floor", "[minimap]") {
    const auto arena = test::load_arena("arena02.glb");
    REQUIRE(arena);
    const auto plan = game::make_minimap_plan(arena->first);
    REQUIRE_FALSE(plan.layers.empty());
    const auto ground = sample(plan, {0, 0, 5});
    CHECK(plan.layer_for(1.2f) == plan.layer_for(0.0f));
    for (const auto spawn : arena->second.spawns)
        CHECK(sample(plan, spawn) == ground);
}

TEST_CASE("editor minimaps are empty without a floor and keep a fixed texture budget",
          "[minimap]") {
    game::BoxMap map;
    CHECK(game::make_minimap_plan(map).layers.empty());
    for (int i = 0; i < 10; ++i)
        map.boxes.push_back(
            {"deck", "mat_floor", {0, static_cast<float>(i) * 3.0f - 0.5f, 0}, {800, 1, 500}});
    const auto plan = game::make_minimap_plan(map);
    REQUIRE_FALSE(plan.layers.empty());
    CHECK(plan.layers.size() <= 4);
    CHECK(plan.width <= 320);
    CHECK(plan.height <= 320);
    for (const auto& layer : plan.layers)
        CHECK(layer.pixels.size() == static_cast<std::size_t>(plan.width * plan.height) * 4);
}

TEST_CASE("minimap offsets keep north up or face along the observer's yaw", "[minimap]") {
    const glm::vec3 eye{5, 7, -3};
    const glm::vec3 east{8, 1, -3};
    const glm::vec3 south{5, 4, 1};
    constexpr float turn = std::numbers::pi_v<float> / 2.0f;
    CHECK(game::minimap_offset(eye, eye, turn, true) == glm::vec2{0.0f});
    CHECK(game::minimap_offset(east, eye, turn, false) == glm::vec2{3, 0});
    CHECK(game::minimap_offset(south, eye, turn, false) == glm::vec2{0, 4});
    CHECK(game::minimap_offset(south, eye, 0.0f, true) == glm::vec2{0, 4});
    CHECK(glm::distance(game::minimap_offset(east, eye, turn, true), glm::vec2{0, -3}) < 1e-5f);
    CHECK(glm::distance(game::minimap_offset(south, eye, turn, true), glm::vec2{4, 0}) < 1e-5f);
    CHECK(glm::distance(game::minimap_offset(east, eye, -turn, true), glm::vec2{0, 3}) < 1e-5f);
}

}  // namespace
