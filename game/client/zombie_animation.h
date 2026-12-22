#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include <glm/glm.hpp>

#include "game/client/zombie_tracks.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

namespace game {

struct ZombieAnimation {
    std::string_view clip = "walk";
    float phase = 0.0f;
    float opacity = 1.0f;
    glm::vec3 tint{1.0f};
    glm::vec3 scale{1.0f};
    float lean = 0.0f;
};

// State transitions have to line up with the server's swing and window
// timers. Only the repeating locomotion cycle uses the local render clock.
inline ZombieAnimation zombie_animation(const ZombiePose& pose, float elapsed_seconds) {
    ZombieAnimation out;
    out.tint = zombie_tint(pose);
    out.scale = zombie_scale(pose.kind);
    if (pose.kind == ZombieKind::Walker && !pose.flash) {
        // Three different work clothes. Keep their silhouettes close to
        // the hit capsule and their hues distinct from the special kinds.
        constexpr std::array coats{glm::vec3{1.35f, 1.20f, 0.85f}, glm::vec3{0.90f, 1.28f, 1.50f},
                                   glm::vec3{1.55f, 1.05f, 1.30f}};
        out.tint *= coats[pose.serial % coats.size()];
    }

    const float age = static_cast<float>(pose.state_age);
    const auto progress = [age](float ticks) { return std::clamp(age / ticks, 0.0f, 1.0f); };
    // Use the first part of the swing to telegraph the strike. The hand
    // reaches its target as WindUp becomes Recover, even for a fast runner.
    constexpr float contact = 0.5f;
    if (pose.state == ZombieState::Dying) {
        out.clip = "death";
        const float fraction = progress(kZombieDyingTicks);
        out.phase = std::min(1.0f, fraction / 0.75f);
        out.opacity = std::clamp((1.0f - fraction) * 3.0f, 0.0f, 1.0f);
    } else if (pose.state == ZombieState::WindUp) {
        out.clip = "attack";
        out.phase = contact * progress(windup_duration(pose));
    } else if (pose.state == ZombieState::Recover) {
        out.clip = "attack";
        out.phase = contact + (1.0f - contact) * progress(zombie_recovery_ticks(pose.kind));
    } else if (pose.state == ZombieState::Tear) {
        out.clip = "attack";
        out.phase =
            std::fmod(std::max(age, 0.0f), static_cast<float>(kZombieTearTicks)) / kZombieTearTicks;
    } else if (pose.state == ZombieState::Climb) {
        // The server already carries the body in an arc over the sill.
        out.clip = "climb";
        out.phase = progress(kZombieClimbTicks);
    } else if (pose.flash) {
        out.clip = "hit";
        out.phase = std::clamp(static_cast<float>(pose.flash_age) / kZombieFlashTicks, 0.0f, 1.0f);
    } else if (pose.state == ZombieState::Rising) {
        out.clip = "climb";
        out.phase = progress(kZombieRiseTicks);
    } else {
        const bool charging = pose.state == ZombieState::Charging;
        const bool running =
            charging || pose.kind == ZombieKind::Runner || glm::length(pose.velocity) > 3.1f;
        out.clip = running ? "run" : "walk";
        out.lean = charging ? 0.23f : 0.0f;
        const float frequency = charging ? 2.3f : (running ? 1.55f : 0.92f);
        const float offset = static_cast<float>(pose.serial % 31u) / 31.0f;
        out.phase = std::fmod(std::max(0.0f, elapsed_seconds) * frequency + offset, 1.0f);
    }
    return out;
}

}  // namespace game
