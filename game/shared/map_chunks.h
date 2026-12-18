#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "engine/rendering/light.h"
#include "engine/rendering/mesh_data.h"

namespace eng {
struct GltfModel;
}

namespace game {

// Positions, tangent frames and bounds are in world space. Draw with an identity model matrix.
struct MapChunk {
    eng::MeshData mesh;
    int material = -1;
    eng::Bounds bounds;
};

// Batch visible primitives by material and 20 m cell. Blended primitives stay
// separate so their draw order can change with the camera.
std::vector<MapChunk> map_chunks(const eng::GltfModel& model);

// Conservative against all six OpenGL clip planes, for both camera and light.
bool in_view(const glm::mat4& view_projection, const eng::Bounds& bounds);

}  // namespace game
