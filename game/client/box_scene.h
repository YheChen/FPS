#pragma once

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "game/shared/box_map.h"

namespace game {
// In the editor a box changes on every mouse move. Draw the existing unit
// cube with a material swatch, without rebuilding collision or GPU buffers.
inline glm::vec3 box_swatch(std::string_view name) {
    if (name == "mat_floor")
        return {0.42f, 0.48f, 0.51f};
    if (name == "mat_platform" || name == "mat_ramp")
        return {0.56f, 0.30f, 0.13f};
    if (name == "mat_pillar")
        return {0.09f, 0.19f, 0.43f};
    if (name == "mat_launch")
        return {1, 0.56f, 0.05f};
    if (name == "mat_entry")
        return {1, 0.1f, 0.6f};
    if (name == "mat_exit")
        return {0.4f, 0.05f, 0.8f};
    return {0.61f, 0.54f, 0.44f};
}

// Build the ordinary arena representation for the two scene passes.
// Use the shipped material library, never a path supplied by a map.
inline eng::GltfModel box_scene(const BoxMap& map, const eng::GltfModel& palette) {
    eng::GltfModel model;
    model.images = palette.images;
    model.materials = palette.materials;
    model.nodes = box_marker_nodes(map);
    for (const auto& box : map.boxes) {
        auto& node = model.nodes.emplace_back();
        // Editor labels must never become marker or collision prefixes.
        node.name = "box_" + box.name;
        node.mesh = static_cast<int>(model.meshes.size());
        node.transform = box_transform(box);
        auto& mesh = model.meshes.emplace_back();
        mesh.name = box.name;
        auto& primitive = mesh.primitives.emplace_back();
        const auto material = std::find_if(model.materials.begin(), model.materials.end(),
                                           [&](const auto& m) { return m.name == box.material; });
        if (material != model.materials.end()) {
            primitive.material = static_cast<int>(material - model.materials.begin());
        } else {
            // The browser can build the lobby before downloading a texture
            // library. Preserve the editor swatch for every missing material.
            primitive.material = static_cast<int>(model.materials.size());
            auto& fallback = model.materials.emplace_back();
            fallback.name = box.material;
            fallback.base_color = glm::vec4(box_swatch(box.material), 1.0f);
        }
        primitive.mesh = eng::MeshData::unit_cube();
        // Match gen_arena.py's half-repeat per metre. Signs fill the face.
        if (box.material == "mat_launch" || box.material == "mat_entry" ||
            box.material == "mat_exit")
            continue;
        for (auto& v : primitive.mesh.vertices) {
            const float u = v.normal.x != 0 ? box.size.z : box.size.x;
            const float w = v.normal.y != 0 ? box.size.z : box.size.y;
            v.uv *= glm::vec2(u, w) * 0.5f;
        }
    }
    return model;
}
}  // namespace game
