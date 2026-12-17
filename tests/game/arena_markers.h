#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>

#include "engine/assets/gltf_loader.h"
#include "engine/assets/paths.h"
#include "game/shared/map_markers.h"
#include "tests/game/boxes.h"

namespace test {

// The shipped arenas, loaded the way game/server/main.cpp loads them. A new
// map whose ramps do not connect, or whose spawns sit somewhere the grid
// cannot reach, fails here before a bot ever stands on it.
inline std::optional<std::pair<BoxMeshes, game::MapMarkers>> load_arena(const std::string& name) {
    const auto root = eng::find_assets_root();
    if (!root) {
        return std::nullopt;
    }
    const auto model = eng::load_gltf(*root / "maps" / name, /*decode_images=*/false);
    if (!model) {
        return std::nullopt;
    }
    BoxMeshes meshes;
    std::string error;
    auto markers = game::parse_map_markers(model->nodes, error);
    if (!markers) {
        return std::nullopt;
    }
    for (const eng::GltfNode& node : model->nodes) {
        if (node.mesh < 0) {
            continue;
        }
        for (const eng::GltfPrimitive& primitive :
             model->meshes[static_cast<std::size_t>(node.mesh)].primitives) {
            meshes.emplace_back(primitive.mesh, node.transform);
        }
    }
    return std::pair{std::move(meshes), std::move(*markers)};
}

// Keep the expected coordinates independent of both the asset generator
// and parser. Box tests can reuse them without file I/O.
inline game::MapMarkers arena01_markers() {
    using enum game::PickupKind;
    game::MapMarkers m;
    m.spawns = {{15, 0.1f, 15}, {-15, 0.1f, 15}, {15, 0.1f, -15}, {-15, 0.1f, -15},
                {0, 0.1f, 16},  {0, 0.1f, -16},  {16, 0.1f, 0},   {-16, 0.1f, 0},
                {17, 0.1f, 7},  {-17, 0.1f, 7},  {17, 0.1f, -7},  {-17, 0.1f, -7},
                {7, 0.1f, 17},  {-7, 0.1f, 17},  {7, 0.1f, -17},  {-7, 0.1f, -17}};
    m.objectives.bases = {{{-18, 0, 0}, {18, 0, 0}}};
    m.objectives.points = {{{-12, 0, -10}, {0, 1.5f, 0}, {12, 0, 10}}};
    m.objectives.hills = {{0, 1.5f, 0}, {-12, 0, -10}, {12, 0, 10}};
    m.sites = {{{10, 0, -10}, {10, 0, 10}}};
    m.flags_present.set();
    m.points_present.set();
    m.sites_present.set();
    m.pickups = {{Armor, {-12, 0, -6}, 1200},       {Armor, {12, 0, 6}, 1200},
                 {SmallHealth, {-14, 0, 8}, 600},   {SmallHealth, {14, 0, -8}, 600},
                 {LargeHealth, {-5, 0, -12}, 1200}, {LargeHealth, {5, 0, 12}, 1200},
                 {Ammo, {-7, 0, 4}, 720},           {Ammo, {7, 0, -4}, 720}};
    return m;
}

inline game::MapMarkers arena02_markers() {
    using enum game::PickupKind;
    game::MapMarkers m;
    m.spawns = {{20, 1.6f, -7},  {20, 1.6f, 7},  {-20, 1.6f, -7},  {-20, 1.6f, 7},
                {0, 0.1f, -14},  {0, 0.1f, 14},  {10, 0.1f, 0},    {-10, 0.1f, 0},
                {21, 0.1f, -13}, {21, 0.1f, 13}, {-21, 0.1f, -13}, {-21, 0.1f, 13},
                {11, 0.1f, -13}, {11, 0.1f, 13}, {-11, 0.1f, -13}, {-11, 0.1f, 13}};
    m.objectives.bases = {{{-20, 1.5f, 0}, {20, 1.5f, 0}}};
    m.objectives.points = {{{-16, 1.5f, -6}, {0, 0, 5}, {16, 1.5f, 6}}};
    m.objectives.hills = {{0, 0, 5}, {-18, 1.5f, 0}, {18, 1.5f, 0}};
    m.sites = {{{7, 0, -5}, {7, 0, 5}}};
    m.flags_present.set();
    m.points_present.set();
    m.sites_present.set();
    m.pickups = {{Armor, {-17, 1.5f, 6}, 1200},     {Armor, {17, 1.5f, -6}, 1200},
                 {SmallHealth, {-16, 0, -12}, 600}, {SmallHealth, {16, 0, 12}, 600},
                 {LargeHealth, {-6, 0, 11}, 1200},  {LargeHealth, {6, 0, -11}, 1200},
                 {Ammo, {-7, 0, -4}, 720},          {Ammo, {7, 0, 4}, 720}};
    return m;
}

}  // namespace test
