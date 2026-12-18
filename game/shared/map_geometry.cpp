#include "game/shared/map_geometry.h"

#include <cstddef>
#include <cstdint>

#include "engine/assets/gltf_loader.h"
#include "engine/physics/physics_world.h"

namespace game {

MapNodeRole map_node_role(std::string_view name) {
    if (name.starts_with("vis_"))
        return {.visible = true, .solid = false, .player_clip = false};
    if (name.starts_with("col_"))
        return {.visible = false, .solid = true, .player_clip = false};
    if (name.starts_with("clip_"))
        return {.visible = false, .solid = false, .player_clip = true};
    return {.visible = true, .solid = true, .player_clip = false};
}

MapMeshes map_meshes(const eng::GltfModel& model) {
    MapMeshes result;
    for (const auto& node : model.nodes) {
        const auto role = map_node_role(node.name);
        if (node.mesh < 0 || (!role.solid && !role.player_clip))
            continue;
        for (const auto& primitive : model.meshes[static_cast<std::size_t>(node.mesh)].primitives) {
            const auto surface =
                primitive.material < 0
                    ? eng::Surface::Default
                    : model.materials[static_cast<std::size_t>(primitive.material)].surface;
            result.push_back({primitive.mesh, node.transform, surface, role.player_clip});
        }
    }
    return result;
}

void add_map_collision(eng::PhysicsWorld& world, std::span<const MapMesh> meshes) {
    for (const auto& piece : meshes)
        world.add_static_mesh(piece.mesh, piece.transform,
                              static_cast<std::uint32_t>(piece.surface), piece.player_clip);
    world.optimize();
}

}  // namespace game
