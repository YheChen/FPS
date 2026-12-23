#pragma once

#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/camera.h"
#include "game/client/character_animation.h"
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

struct PlayerPreview {
    Team team;
    CharacterMotion motion;
};

inline bool player_preview_pose(std::string_view name) {
    return name == "standing" || name == "crouched" || name == "running";
}

// Mirror the two teams across the camera and give them different view elevations.
// The renderer samples one shared instant of the normal locomotion system.
inline std::array<PlayerPreview, 2> preview_players(const eng::Camera& camera,
                                                    std::string_view pose) {
    const auto actor = [&](Team team, float side) {
        const float yaw = camera.yaw + std::numbers::pi_v<float> + side * 0.38f;
        const auto forward = glm::vec3{std::sin(camera.yaw), 0, -std::cos(camera.yaw)};
        const auto right = glm::vec3{-forward.z, 0, forward.x};
        CharacterMotion motion;
        motion.yaw = yaw;
        motion.pitch = side * 0.22f;
        motion.position = camera.position - glm::vec3{0, kMove.eye_height, 0} + forward * 2.8f +
                          right * side * 0.85f;
        motion.crouching = pose == "crouched";
        if (pose == "running")
            motion.velocity = glm::vec3{std::sin(yaw), 0, -std::cos(yaw)} * kMove.max_speed;
        return PlayerPreview{team, motion};
    };
    return {actor(Team::A, -1.0f), actor(Team::B, 1.0f)};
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
