#include "game/shared/box_map.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "engine/assets/paths.h"
#include "game/shared/surface.h"

namespace {

game::BoxMap courtyard() {
    return {"Courtyard",
            "Builder",
            {game::MatchMode::Ffa},
            {{"floor", "mat_floor", {0, -0.5f, 0}, {16, 1, 16}},
             {"north", "mat_wall", {0, 2, -8.5f}, {18, 4, 1}},
             {"south", "mat_wall", {0, 2, 8.5f}, {18, 4, 1}},
             {"east", "mat_wall", {8.5f, 2, 0}, {1, 4, 16}},
             {"west", "mat_wall", {-8.5f, 2, 0}, {1, 4, 16}}},
            {{"spawn_0", {-4, 0.1f, 0}}, {"spawn_1", {4, 0.1f, 0}}}};
}

bool problem(const game::BoxMap& map, std::string_view expected) {
    const auto errors = game::validate_box_map(map);
    CAPTURE(errors);
    return std::ranges::any_of(
        errors, [&](const auto& error) { return error.find(expected) != std::string::npos; });
}

TEST_CASE("box map limits are checked before building navigation", "[box_map]") {
    auto map = courtyard();
    SECTION("rotated bounds and non-centred maps") {
        map.boxes[0].size = {200, 1, 120};
        for (auto& box : map.boxes)
            box.center.x += 10;
        for (auto& marker : map.markers)
            marker.position.x += 10;
        CHECK(game::validate_box_map(map).empty());
        map.boxes[0].rotation.y = 45;
        CHECK(problem(map, "200 x 200"));
    }
    SECTION("two small distant boxes") {
        map.boxes[3].center.x = 101;
        map.boxes[4].center.x = -101;
        CHECK(problem(map, "200 x 200"));
    }
    SECTION("box count") {
        map.boxes.resize(game::kMaxBoxes, map.boxes.back());
        REQUIRE(game::validate_box_map(map).empty());
        map.boxes.push_back(map.boxes.back());
        CHECK(problem(map, "400"));
    }
    SECTION("serialized draft size") {
        auto long_name = map.boxes.back();
        long_name.name.assign(game::kBoxNameBytes, '"');
        map.boxes.resize(game::kMaxBoxes, long_name);
        REQUIRE(game::write_box_map(map).size() > game::kBoxMapBytes);
        CHECK(problem(map, "64 KB"));
    }
    SECTION("invalid values in a draft") {
        map.boxes[0].size.y = 0;
        map.boxes[1].center.x = std::numeric_limits<float>::infinity();
        map.boxes[2].rotation.z = std::numeric_limits<float>::quiet_NaN();
        map.boxes[3].material = "unknown";
        map.markers.front().position.z = 2000;
        CHECK(problem(map, "floor"));
        CHECK(problem(map, "north"));
        CHECK(problem(map, "south"));
        CHECK(problem(map, "east"));
        CHECK(problem(map, "spawn_0"));
    }
}

TEST_CASE("box map headers and every selected mode validate their markers", "[box_map]") {
    auto map = courtyard();
    CHECK(game::validate_box_map(map).empty());
    map.modes = {game::MatchMode::Ctf, game::MatchMode::Domination, game::MatchMode::Hardpoint,
                 game::MatchMode::Search};
    CHECK(problem(map, "flag_b"));
    CHECK(problem(map, "site_a"));
    CHECK(problem(map, "point_2"));
    CHECK(problem(map, "hill_1"));
    map.markers.clear();
    CHECK(problem(map, "spawn_0"));
    map = courtyard();
    map.markers.push_back({"spwan_2", {1, 0, 2}});
    CHECK(problem(map, "spwan_2"));
    map.markers.back().name = "spawn_1";
    CHECK(problem(map, "duplicate"));
    map.name.clear();
    map.author = " ";
    map.modes.clear();
    CHECK(problem(map, "map name"));
    CHECK(problem(map, "author"));
    CHECK(problem(map, "mode"));
}

TEST_CASE("box map flood detects a single gap even between grid samples", "[box_map]") {
    auto map = courtyard();
    auto& north = map.boxes[1];
    north.center = {-4.75f, 2, -8.5f};
    north.size.x = 8.5f;
    map.boxes.push_back({"north east", "mat_wall", {4.75f, 2, -8.5f}, {8.5f, 4, 1}});
    CHECK(problem(map, "Open edge"));
    // A disconnected piece of floor beyond the opening cannot hide the drop.
    map.boxes.push_back({"decoy", "mat_floor", {0, -0.5f, -25}, {16, 1, 16}});
    CHECK(problem(map, "Open edge"));
    map.boxes.push_back({"patch", "mat_wall", {0, 2, -8.025f}, {1, 4, 0.05f}});
    CHECK(game::validate_box_map(map).empty());
}

TEST_CASE("box maps reject exposed drops, low walls and unwalkable spawns", "[box_map]") {
    auto map = courtyard();
    SECTION("step over a short wall") {
        map.boxes.back().size.y = 1;
        map.boxes.back().center.y = 0.5f;
        CHECK(problem(map, "Open edge"));
    }
    SECTION("a hole inside the walls") {
        map.boxes.front().size.x = 12;
        CHECK(problem(map, "Open edge"));
    }
    SECTION("spawn in a wall or high above it") {
        map.markers[0].position = {8.25f, 0, 0};
        CHECK(problem(map, "spawn_0"));
        map.markers[0].position.y = 12;
        CHECK(problem(map, "spawn_0"));
    }
    SECTION("isolated spawn has an escape even when the first spawn is enclosed") {
        map.boxes.pop_back();
        map.boxes.push_back({"partition", "mat_wall", {0, 2, 0}, {1, 4, 16}});
        std::swap(map.markers.front().position, map.markers.back().position);
        CHECK(problem(map, "spawn_1"));
        CHECK(problem(map, "Open edge"));
    }
}

TEST_CASE("every spawn must reach every objective and other spawn via directed routes",
          "[box_map]") {
    auto map = courtyard();
    map.modes = {game::MatchMode::Ctf};
    map.boxes.push_back({"partition", "mat_wall", {0, 2, 0}, {1, 4, 16}});
    map.markers.push_back({"flag_a", {-3, 0, 3}});
    map.markers.push_back({"flag_b", {3, 0, 3}});
    CHECK(problem(map, "flag_b"));
    CHECK(problem(map, "spawn_1"));
    map.markers.push_back({"teleport_0_in", {-3, 0, -2}});
    map.markers.push_back({"teleport_0_out", {3, 0, -2}, 90});
    CHECK(problem(map, "spawn_1"));
    map.markers.push_back({"teleport_1_in", {3, 0, 1}});
    map.markers.push_back({"teleport_1_out", {-3, 0, 1}});
    game::MapMarkers markers;
    REQUIRE(game::validate_box_map(map, &markers).empty());
    REQUIRE(markers.traversal.teleporters.size() == 2);
    CHECK(std::abs(markers.traversal.teleporters[0].yaw - glm::radians(90.0f)) < 1e-5f);
}

game::BoxMap exported(const char* name) {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto json = eng::read_text_file(*root / "maps" / name);
    REQUIRE(json);
    std::string error;
    const auto map = game::read_box_map(*json, error);
    INFO(error);
    REQUIRE(map);
    return *map;
}

TEST_CASE("all exported layouts and the starter map validate", "[box_map][assets]") {
    REQUIRE(game::validate_box_map(game::starter_box_map()).empty());
    for (const char* name : {"arena01.json", "arena02.json", "arena03.json", "arena04.json"}) {
        CAPTURE(name);
        const auto errors = game::validate_box_map(exported(name));
        CAPTURE(errors);
        CHECK(errors.empty());
    }
}

TEST_CASE("thin boxes keep their orientation and surface in both geometry paths", "[box_map]") {
    game::BoxMap map;
    map.boxes.push_back({"plate", "mat_launch", {2, 3, 4}, {4, 0.05f, 2}, {21, -46, 12}});
    const auto meshes = game::box_meshes(map);
    REQUIRE(meshes.size() == 1);
    const auto transform = meshes[0].second;
    const glm::vec3 normal = glm::normalize(glm::vec3{transform[1]});
    const glm::vec3 point{transform * glm::vec4{0.48f, 0.5f, -0.48f, 1}};
    eng::PhysicsWorld world;
    game::add_box_collision(world, map);
    const auto hit = world.raycast(point + normal, -normal, 2);
    REQUIRE(hit);
    CHECK(glm::distance(point, hit->position) < 1e-4f);
    CHECK(glm::distance(normal, hit->normal) < 1e-4f);
    CHECK(static_cast<game::Surface>(hit->material) == game::Surface::Metal);
}

TEST_CASE("arena01 JSON and GLB collision agree across a ray grid", "[box_map][assets]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto glb = eng::load_gltf(*root / "maps" / "arena01.glb", false);
    REQUIRE(glb);
    eng::PhysicsWorld original;
    for (const auto& node : glb->nodes) {
        if (node.mesh < 0)
            continue;
        for (const auto& primitive : glb->meshes[static_cast<std::size_t>(node.mesh)].primitives)
            original.add_static_mesh(primitive.mesh, node.transform,
                                     game::surface_tag(*glb, node, primitive));
    }
    original.optimize();
    eng::PhysicsWorld boxes;
    game::add_box_collision(boxes, exported("arena01.json"));
    boxes.optimize();
    REQUIRE(boxes.body_count() == original.body_count());
    // Offset from face seams and include the empty margin outside the walls.
    for (int i = -44; i < 44; ++i) {
        for (int j = -44; j < 44; ++j) {
            const glm::vec3 from{0.5f * static_cast<float>(i) + 0.17f, 8,
                                 0.5f * static_cast<float>(j) + 0.29f};
            constexpr glm::vec3 down{0, -1, 0};
            const auto a = original.raycast(from, down, 12);
            const auto b = boxes.raycast(from, down, 12);
            CAPTURE(from.x, from.z);
            REQUIRE(a.has_value() == b.has_value());
            if (a) {
                REQUIRE(std::abs(a->distance - b->distance) < 1e-4f);
                REQUIRE(glm::distance(a->normal, b->normal) < 1e-4f);
                REQUIRE(a->material == b->material);
            }
        }
    }
}

}  // namespace
