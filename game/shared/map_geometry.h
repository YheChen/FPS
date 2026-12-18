#pragma once

#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/surface.h"
#include "engine/rendering/mesh_data.h"

namespace eng {
struct GltfModel;
class PhysicsWorld;
}  // namespace eng

namespace game {

struct MapNodeRole {
    bool visible;
    bool solid;
    bool player_clip;
};

MapNodeRole map_node_role(std::string_view name);

// Keep the collision data alive across rotations, independent of the asset cache.
struct MapMesh {
    eng::MeshData mesh;
    glm::mat4 transform{1.0f};
    eng::Surface surface = eng::Surface::Default;
    bool player_clip = false;
    eng::Surface tread = eng::Surface::Default;
};

using MapMeshes = std::vector<MapMesh>;
MapMeshes map_meshes(const eng::GltfModel& model);
void add_map_collision(eng::PhysicsWorld& world, std::span<const MapMesh> meshes);

}  // namespace game
