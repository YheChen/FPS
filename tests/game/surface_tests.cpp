#include "game/shared/surface.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <utility>

#include "engine/assets/surface.h"
#include "engine/physics/physics_world.h"
#include "game/shared/map_geometry.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

namespace {

using eng::Surface;
using game::FootfallBank;
using game::surface_underfoot;

TEST_CASE("footfalls pick the tagged box at the feet, including slopes and overlapping floors",
          "[surface]") {
    eng::PhysicsWorld world;
    game::MapMeshes pieces{test::box({0, -0.5f, 0}, {40, 1, 40}),
                           test::box({0, 0.75f, 0}, {6, 1.5f, 6}),
                           test::box({4.8f, 0.65f, 0}, {4.2f, 0.3f, 3}, -16.0f)};
    pieces[0].surface = Surface::Concrete;
    pieces[1].surface = Surface::Wood;
    pieces[2].surface = Surface::Metal;
    const auto box = test::box({-8, 0.5f, 0}, {2, 1, 2});
    world.add_static_mesh(box.mesh, box.transform, 42);
    game::add_map_collision(world, pieces);

    CHECK(surface_underfoot(world, {10, 0, 0}) == FootfallBank::Concrete);
    CHECK(surface_underfoot(world, {4.8f, 0.8f, 0}) == FootfallBank::Metal);
    CHECK(surface_underfoot(world, {0, 1.5f, 0}) == FootfallBank::Wood);
    // Remote feet can interpolate a little above or below the actual step.
    CHECK(surface_underfoot(world, {0, 1.6f, 0}) == FootfallBank::Wood);
    CHECK(surface_underfoot(world, {0, 1.4f, 0}) == FootfallBank::Wood);
    CHECK(surface_underfoot(world, {0, 3, 0}) == FootfallBank::Concrete);
    CHECK(surface_underfoot(world, {-8, 1, 0}) == FootfallBank::Concrete);
}

TEST_CASE("footfall banks preserve collision tags and use the finish underfoot", "[surface]") {
    constexpr std::pair<Surface, FootfallBank> banks[]{
        {Surface::Default, FootfallBank::Concrete}, {Surface::Concrete, FootfallBank::Concrete},
        {Surface::Brick, FootfallBank::Concrete},   {Surface::Glass, FootfallBank::Concrete},
        {Surface::Dirt, FootfallBank::Concrete},    {Surface::Metal, FootfallBank::Metal},
        {Surface::Wood, FootfallBank::Wood},
    };
    const auto floor = test::box({0, -0.5f, 0}, {4, 1, 4});
    for (const auto& [tag, bank] : banks) {
        CAPTURE(tag);
        eng::PhysicsWorld world;
        world.add_static_mesh(floor.mesh, floor.transform, static_cast<std::uint32_t>(tag));
        world.optimize();
        CHECK(surface_underfoot(world, {}) == bank);
    }

    eng::PhysicsWorld world;
    constexpr std::uint32_t tag = 0x80000001u;
    world.add_static_mesh(floor.mesh, floor.transform, tag, false,
                          static_cast<std::uint32_t>(Surface::Wood));
    world.optimize();
    CHECK(surface_underfoot(world, {}) == FootfallBank::Wood);
    const glm::vec3 from{0.2f, 1, 0};
    const glm::vec3 down{0, -1, 0};
    const auto hit = world.raycast(from, down, 3);
    REQUIRE(hit);
    CHECK(hit->material == tag);
    const auto faces = world.crossings(from, down, 3);
    REQUIRE(faces.size() == 2);
    CHECK(faces.front().material == tag);
    CHECK(faces.back().material == tag);
}

TEST_CASE("each original arena has concrete, metal and wood underfoot", "[surface][assets]") {
    const auto check = [&](const char* name, glm::vec3 concrete, glm::vec3 metal, glm::vec3 wood) {
        CAPTURE(name);
        const auto arena = test::load_arena(name);
        REQUIRE(arena);
        eng::PhysicsWorld world;
        game::add_map_collision(world, arena->first);
        CHECK(surface_underfoot(world, concrete) == FootfallBank::Concrete);
        CHECK(surface_underfoot(world, metal) == FootfallBank::Metal);
        CHECK(surface_underfoot(world, wood) == FootfallBank::Wood);
        const auto deck = world.raycast(wood + glm::vec3{0, 0.2f, 0}, {0, -1, 0}, 0.4f);
        REQUIRE(deck);
        CHECK(deck->material == static_cast<std::uint32_t>(Surface::Default));
    };
    // Cross the ramp onto the deck, or climb a crate and loading dock in the freight yard.
    check("arena01.glb", {15, 0, 15}, {4.8f, 0.8f, 0}, {0, 1.5f, 0});
    check("arena02.glb", {10, 0, 0}, {12, 0.8f, -6}, {19, 1.5f, -6});
    check("arena03.glb", {14, 0, 0}, {4.8f, 0.8f, 0}, {0, 1.5f, 0});
    check("arena04.glb", {0, 0, 60}, {45, 1.2f, -51}, {-12, 1.2f, 25});
}

}  // namespace
