#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>

#include "engine/rendering/camera.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/box_map.h"
#include "game/shared/protocol.h"

namespace game {

// A common offline test stage. No map fetches, match, spawn logic or
// intervening cover that might change visibility between the two runs.
inline BoxMap horde_stage() {
    auto stage = starter_box_map();
    std::erase_if(stage.boxes, [](const auto& box) {
        return box.material != "mat_floor" && box.material != "mat_wall";
    });
    return stage;
}

inline eng::Camera horde_camera() {
    eng::Camera camera;
    camera.position = {0.0f, 6.0f, 14.0f};
    camera.pitch = -0.42f;
    return camera;
}

inline std::array<ZombiePose, kMaxZombieViews> horde_preview() {
    std::array<ZombiePose, kMaxZombieViews> actors{};
    for (std::size_t i = 0; i < actors.size(); ++i) {
        auto& pose = actors[i];
        pose.serial = static_cast<std::uint16_t>(i + 1);
        pose.kind = static_cast<ZombieKind>(i % (static_cast<std::size_t>(kLastZombieKind) + 1u));
        const float row = static_cast<float>(i / 8u);
        const float column = static_cast<float>(i % 8u) - 3.5f;
        pose.feet = {column * (1.55f + row * 0.22f), 0.0f, 7.0f - row * 3.9f};
        pose.yaw = std::numbers::pi_v<float>;
        pose.velocity.z = pose.kind == ZombieKind::Runner ? 4.5f : 1.5f;
    }
    return actors;
}

}  // namespace game
