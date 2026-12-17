#include "game/shared/surface.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>

#include "engine/assets/gltf_loader.h"
#include "engine/assets/paths.h"
#include "engine/physics/physics_world.h"
#include "tests/game/boxes.h"

namespace {

using game::Surface;
using game::surface_underfoot;

TEST_CASE("footfalls pick the tagged box at the feet, including slopes and overlapping floors",
          "[surface]") {
    eng::PhysicsWorld world;
    const auto add = [&](const char* name, const auto& box) {
        eng::GltfNode node;
        node.name = name;
        world.add_static_mesh(box.first, box.second, game::surface_tag({}, node, {}));
    };
    add("floor:concrete", test::box({0, -0.5f, 0}, {40, 1, 40}));
    add("platform:wood", test::box({0, 0.75f, 0}, {6, 1.5f, 6}));
    add("ramp:metal", test::box({4.8f, 0.65f, 0}, {4.2f, 0.3f, 3}, -16.0f));
    const auto [mesh, transform] = test::box({-8, 0.5f, 0}, {2, 1, 2});
    world.add_static_mesh(mesh, transform, 42);
    world.optimize();

    CHECK(surface_underfoot(world, {10, 0, 0}) == Surface::Concrete);
    CHECK(surface_underfoot(world, {4.8f, 0.8f, 0}) == Surface::Metal);
    CHECK(surface_underfoot(world, {0, 1.5f, 0}) == Surface::Wood);
    // Remote feet can interpolate a little above or below the actual step.
    CHECK(surface_underfoot(world, {0, 1.6f, 0}) == Surface::Wood);
    CHECK(surface_underfoot(world, {0, 1.4f, 0}) == Surface::Wood);
    CHECK(surface_underfoot(world, {0, 3, 0}) == Surface::Concrete);
    CHECK(surface_underfoot(world, {-8, 1, 0}) == Surface::Concrete);
}

TEST_CASE("explicit surface tags take precedence over the legacy impact material", "[surface]") {
    eng::GltfModel map;
    auto& material = map.materials.emplace_back();
    eng::GltfNode node;
    eng::GltfPrimitive primitive;
    const auto surface = [&] {
        return static_cast<Surface>(game::surface_tag(map, node, primitive));
    };
    CHECK(surface() == Surface::Concrete);
    primitive.material = 0;
    material.name = "mat_pillar";
    CHECK(surface() == Surface::Metal);
    material.name = "custom";
    material.metallic = 0.8f;
    CHECK(surface() == Surface::Metal);
    node.name = "deck:wood";
    CHECK(surface() == Surface::Wood);
    node.name = "floor:concrete";
    CHECK(surface() == Surface::Concrete);
}

TEST_CASE("each shipped map has concrete, metal and wood underfoot", "[surface][assets]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto check = [&](const char* name, glm::vec3 concrete, glm::vec3 metal, glm::vec3 wood) {
        CAPTURE(name);
        const auto map = eng::load_gltf(*root / "maps" / name, false);
        REQUIRE(map);
        eng::PhysicsWorld world;
        for (const auto& node : map->nodes) {
            if (node.mesh < 0)
                continue;
            for (const auto& primitive :
                 map->meshes[static_cast<std::size_t>(node.mesh)].primitives) {
                world.add_static_mesh(primitive.mesh, node.transform,
                                      game::surface_tag(*map, node, primitive));
            }
        }
        world.optimize();
        CHECK(surface_underfoot(world, concrete) == Surface::Concrete);
        CHECK(surface_underfoot(world, metal) == Surface::Metal);
        CHECK(surface_underfoot(world, wood) == Surface::Wood);
    };
    // Cross the ramp onto the deck, or climb a crate and loading dock in the freight yard.
    check("arena01.glb", {15, 0, 15}, {4.8f, 0.8f, 0}, {0, 1.5f, 0});
    check("arena02.glb", {10, 0, 0}, {12, 0.8f, -6}, {19, 1.5f, -6});
    check("arena03.glb", {14, 0, 0}, {4.8f, 0.8f, 0}, {0, 1.5f, 0});
    check("arena04.glb", {0, 0, 60}, {45, 1.2f, -51}, {-12, 1.2f, 25});
}

}  // namespace
