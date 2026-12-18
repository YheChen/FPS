#include "game/shared/map_geometry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/nav.h"
#include "game/shared/penetration.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

TEST_CASE("one map assigns visual, solid and movement geometry independently", "[map]") {
    eng::GltfModel model;
    model.materials.emplace_back().surface = eng::Surface::Brick;
    model.meshes.emplace_back().primitives.push_back({eng::MeshData::unit_cube(), 0});
    const auto wall = [&](const char* name, float x) {
        auto& node = model.nodes.emplace_back();
        node.name = name;
        node.mesh = 0;
        node.transform = test::box({x, 1.5f, 0}, {2, 3, 0.5f}).transform;
    };
    wall("cover", -6);
    wall("vis_pipe", -2);
    wall("col_wall", 2);
    wall("clip_fence", 6);
    auto meshes = game::map_meshes(model);
    REQUIRE(meshes.size() == 3);
    meshes.push_back(test::floor(10).front());
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    const auto check = [&](const char* name, float x, bool drawn, bool stops_player,
                           bool stops_ray) {
        CAPTURE(name);
        CHECK(game::map_node_role(name).visible == drawn);
        eng::CharacterController player{world, {x, 0.1f, 2}};
        for (int i = 0; i < 60; ++i) {
            player.set_velocity({0, -1, -4});
            player.update(world, 1.0f / 60.0f, {0, -20, 0});
        }
        CHECK((player.position().z > 0) == stops_player);
        const auto hit = world.raycast({x, 1, 2}, {0, 0, -1}, 4);
        REQUIRE(hit.has_value() == stops_ray);
        if (hit)
            CHECK(hit->material == static_cast<std::uint32_t>(eng::Surface::Brick));
    };
    check("cover", -6, true, true, true);
    check("vis_pipe", -2, true, false, false);
    check("col_wall", 2, false, true, true);
    check("clip_fence", 6, false, true, false);

    const auto grid = game::build_nav_grid(meshes);
    const auto path = game::find_path(grid, {6, 0, 3}, {6, 0, -3});
    REQUIRE(path.size() >= 2);
    CHECK(std::ranges::any_of(path, [](glm::vec3 p) { return std::abs(p.x - 6.0f) > 1.0f; }));
    CHECK(std::ranges::all_of(path, [](glm::vec3 p) { return p.y < 0.1f; }));
}

TEST_CASE("the four original arenas still charge the old penetration distances",
          "[map][penetration]") {
    for (const auto* name : {"arena01.glb", "arena02.glb", "arena03.glb", "arena04.glb"}) {
        CAPTURE(name);
        auto arena = test::load_arena(name);
        REQUIRE(arena);
        auto& pieces = arena->first;
        REQUIRE(std::ranges::any_of(
            pieces, [](const auto& p) { return p.surface == eng::Surface::Metal; }));
        eng::PhysicsWorld current;
        game::add_map_collision(current, pieces);
        for (auto& piece : pieces)
            piece.surface = eng::Surface::Default;
        eng::PhysicsWorld original;
        game::add_map_collision(original, pieces);

        game::WeaponConfig weapon;
        weapon.range = 100.0f;
        int through = 0;
        for (const auto* gun : {"rifle", "sniper", "smg", "shotgun"}) {
            weapon.name = gun;
            for (int i = -16; i <= 16; ++i) {
                const float offset = static_cast<float>(i) + 0.125f;
                for (const auto direction : {glm::vec3{1, 0, 0}, glm::vec3{0, 0, 1}}) {
                    const glm::vec3 start =
                        glm::vec3{offset, 0.85f, offset} - direction * (offset + 14.75f);
                    const auto a = game::trace_shot(original, start, direction, weapon);
                    const auto b = game::trace_shot(current, start, direction, weapon);
                    CHECK(a.distance == b.distance);
                    CHECK(a.count == b.count);
                    CHECK(a.exits == b.exits);
                    if (a.count != 0)
                        ++through;
                }
            }
        }
        CHECK(through > 0);
    }
}

TEST_CASE("Breakwater's thin concrete east wall stops a rifle round",
          "[map][assets][arena][penetration]") {
    auto arena = test::load_arena("breakwater.glb");
    REQUIRE(arena);
    auto& pieces = arena->first;
    eng::PhysicsWorld world;
    game::add_map_collision(world, pieces);
    const glm::vec3 origin{32, 1, 0};
    const glm::vec3 east{1, 0, 0};
    game::WeaponConfig rifle;
    rifle.name = "rifle";
    rifle.range = 100.0f;
    const auto wall = world.raycast(origin, east, rifle.range);
    REQUIRE(wall);
    CHECK(wall->material == static_cast<std::uint32_t>(eng::Surface::Concrete));
    const auto blocked = game::trace_shot(world, origin, east, rifle);
    CHECK(blocked.distance == Catch::Approx(wall->distance).margin(0.001f));
    CHECK(blocked.count == 0);

    // An open mesh would also stop the shot. The same wall with the default
    // surface must have an exit within the rifle's penetration budget.
    for (auto& piece : pieces)
        piece.surface = eng::Surface::Default;
    eng::PhysicsWorld untagged;
    game::add_map_collision(untagged, pieces);
    CHECK(game::trace_shot(untagged, origin, east, rifle).count == 1);
}
