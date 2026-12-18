#pragma once

#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/mesh_data.h"
#include "game/shared/map_geometry.h"

// Maps built in memory out of boxes, the way tools/gen_arena.py builds the
// real ones: each box is a unit cube under a translate-rotate-scale node, and
// the server (or a test standing in for it) walks the nodes and collects
// (mesh, world transform) pairs. What these helpers call a wall is exactly
// what the physics world and the navigation grid would be handed.
namespace test {

using BoxMeshes = game::MapMeshes;

inline game::MapMesh box(const glm::vec3& center, const glm::vec3& size,
                         float rotation_z_degrees = 0.0f) {
    glm::mat4 transform = glm::translate(glm::mat4{1.0f}, center);
    if (rotation_z_degrees != 0.0f) {
        transform = glm::rotate(transform, glm::radians(rotation_z_degrees), {0.0f, 0.0f, 1.0f});
    }
    transform = glm::scale(transform, size);
    return {eng::MeshData::unit_cube(), transform};
}

// A floor whose top face is y = 0, `half` metres to each side of the origin.
inline BoxMeshes floor(float half) {
    return {box({0.0f, -0.5f, 0.0f}, {2.0f * half, 1.0f, 2.0f * half})};
}

// Descend from the edge of a 3 m deck along X, leaving the other half of
// the corridor (z < 0) open so the ground floor can reach the bottom step.
inline void add_stairs(BoxMeshes& meshes, float edge, float direction) {
    for (int i = 0; i < 12; ++i) {
        const float x = edge + direction * (0.25f + 0.5f * static_cast<float>(i));
        const float height = 3.0f - 0.25f * static_cast<float>(i);
        meshes.push_back(box({x, 0.5f * height, 1.0f}, {0.5f, height, 2.0f}));
    }
}

// Both storeys span x in [0, 6], z in [-2, 2]. The stairs run west to x = -6.
inline BoxMeshes two_storey_building() {
    BoxMeshes building{box({-1.0f, -0.5f, 0.0f}, {14.0f, 1.0f, 4.0f}),
                       box({3.0f, 2.75f, 0.0f}, {6.0f, 0.5f, 4.0f})};
    add_stairs(building, 0.0f, -1.0f);
    return building;
}

}  // namespace test
