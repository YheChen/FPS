#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/map_geometry.h"

namespace game {

struct BoxMap;

struct MinimapLayer {
    float floor_y = 0.0f;
    // RGBA8 in UI colour space. Row zero is north (minimum world Z).
    std::vector<std::uint8_t> pixels;
};

struct MinimapPlan {
    int width = 0;
    int height = 0;
    glm::vec2 min_xz{0.0f};
    glm::vec2 max_xz{0.0f};
    std::vector<MinimapLayer> layers;  // Lowest floor first.

    std::size_t layer_for(float feet_y) const;
    glm::vec2 uv(glm::vec3 world) const;
};

MinimapPlan make_minimap_plan(std::span<const MapMesh> meshes);
MinimapPlan make_minimap_plan(const BoxMap& map);

// Metres relative to the observer. Screen X increases right, screen Y down.
// The HUD scales the same offsets for the floor plan and every marker.
glm::vec2 minimap_offset(glm::vec3 world, glm::vec3 observer, float yaw, bool rotate);

}  // namespace game
