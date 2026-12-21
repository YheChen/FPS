#pragma once

#include <optional>
#include <span>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/camera.h"
#include "game/shared/player_movement.h"

namespace game {

// Preview nodes mark a camera at foot level without adding a gameplay spawn.
// Move only the camera so even an objective on a slope is framed exactly.
inline std::optional<eng::Camera> map_preview_camera(std::span<const eng::GltfNode> nodes,
                                                     std::string_view name, float yaw,
                                                     float pitch) {
    if (!name.starts_with("spawn_") && !name.starts_with("flag_") && !name.starts_with("point_") &&
        !name.starts_with("site_") && !name.starts_with("hill_") && !name.starts_with("preview_"))
        return std::nullopt;
    for (const auto& node : nodes) {
        if (node.mesh == -1 && node.name == name) {
            eng::Camera camera;
            camera.position =
                glm::vec3{node.transform[3]} + glm::vec3{0.0f, kMove.eye_height, 0.0f};
            camera.yaw = yaw;
            camera.pitch = pitch;
            camera.clamp_angles();
            return camera;
        }
    }
    return std::nullopt;
}

}  // namespace game
