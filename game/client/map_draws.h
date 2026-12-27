#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/rendering/mesh_data.h"

namespace game {

// A packed mesh keeps each chunk's original index order. Sun and camera
// depth passes can combine neighbouring opaque ranges regardless of material.
// Never bridge an invisible cell, a different buffer, glass or a cutout.
struct MapDraw {
    std::size_t mesh = 0;
    std::uint32_t first = 0;
    std::uint32_t count = 0;

    bool extend(const MapDraw& next) {
        if (mesh != next.mesh || first + count != next.first)
            return false;
        count += next.count;
        return true;
    }
};

inline MapDraw append_map_draw(eng::MeshData& packed, const eng::MeshData& chunk) {
    const auto base = static_cast<std::uint32_t>(packed.vertices.size());
    const auto first = static_cast<std::uint32_t>(packed.indices.size());
    packed.vertices.insert(packed.vertices.end(), chunk.vertices.begin(), chunk.vertices.end());
    for (auto index : chunk.indices)
        packed.indices.push_back(base + index);
    return {0, first, static_cast<std::uint32_t>(chunk.indices.size())};
}

}  // namespace game
