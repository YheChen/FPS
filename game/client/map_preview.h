#pragma once

#include <cmath>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/camera.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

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

// The offline screenshot harness poses one actor in front of the preview
// camera. No gameplay slot, snapshot or network command is created.
inline std::optional<ZombieKind> preview_kind(std::string_view name) {
    if (name == "walker")
        return ZombieKind::Walker;
    if (name == "runner")
        return ZombieKind::Runner;
    if (name == "brute")
        return ZombieKind::Brute;
    if (name == "bloater")
        return ZombieKind::Bloater;
    if (name == "spitter")
        return ZombieKind::Spitter;
    if (name == "boss")
        return ZombieKind::Boss;
    return std::nullopt;
}

inline ZombiePose preview_zombie(const eng::Camera& camera, ZombieKind kind) {
    ZombiePose pose;
    pose.serial = 1;
    pose.kind = kind;
    pose.state = ZombieState::WindUp;
    pose.feet = camera.position + glm::vec3{3.8f * std::sin(camera.yaw), -kMove.eye_height,
                                            -3.8f * std::cos(camera.yaw)};
    pose.yaw = camera.yaw + std::numbers::pi_v<float>;
    if (kind == ZombieKind::Boss)
        pose.action = BossAction::Charge;
    pose.state_age = 0.7 * windup_duration(pose);
    return pose;
}

}  // namespace game
