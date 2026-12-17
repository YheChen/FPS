#include "game/shared/grenade.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

#include "game/shared/hitscan.h"

namespace game {

float smoke_radius(const SmokeCloud& cloud, std::uint32_t tick) {
    const auto age = tick - cloud.tick;
    if (age >= kSmokeTicks)
        return 0;
    if (age < kSmokeGrowTicks)
        return kSmokeRadius * static_cast<float>(age) / kSmokeGrowTicks;
    if (age >= kSmokeTicks - kSmokeFadeTicks)
        return kSmokeRadius * static_cast<float>(kSmokeTicks - age) / kSmokeFadeTicks;
    return kSmokeRadius;
}

bool smoke_blocks(std::span<const SmokeCloud> clouds, glm::vec3 from, glm::vec3 to,
                  std::uint32_t tick) {
    const auto segment = to - from;
    const float length_sq = glm::dot(segment, segment);
    for (const auto& cloud : clouds) {
        const float radius = smoke_radius(cloud, tick);
        if (radius <= 0)
            continue;
        const auto offset = cloud.position - from;
        const float t =
            length_sq > 0 ? std::clamp(glm::dot(offset, segment) / length_sq, 0.0f, 1.0f) : 0.0f;
        const auto delta = offset - segment * t;
        if (glm::dot(delta, delta) <= radius * radius)
            return true;
    }
    return false;
}

float flash_intensity(glm::vec3 eye, glm::vec3 forward, glm::vec3 burst, bool blocked) {
    const auto delta = burst - eye;
    const float distance = glm::length(delta);
    if (blocked || distance >= kFlashRange)
        return 0;
    if (distance == 0)
        return 1;
    const float facing = std::clamp(glm::dot(delta / distance, forward), -1.0f, 1.0f);
    const float scale = 0.5f + facing * (facing > 0 ? 0.5f : 0.35f);
    return scale * (1.0f - distance / kFlashRange);
}

glm::vec3 grenade_throw_velocity(float yaw, float pitch, const glm::vec3& thrower_velocity) {
    // Inherits the thrower's motion, so a grenade thrown while running does
    // not hang in the air behind them. Only the horizontal part: inheriting a
    // fall would make a grenade thrown off a ledge drop like a stone, which
    // reads as the throw failing rather than as physics.
    const glm::vec3 aim = view_direction(yaw, pitch);
    return aim * kGrenadeThrowSpeed + glm::vec3{thrower_velocity.x, 0.0f, thrower_velocity.z};
}

std::optional<float> grenade_launch_pitch(float horizontal_distance) {
    if (horizontal_distance <= 0.0f) {
        return 0.0f;
    }
    const float ratio =
        kGrenadeGravity * horizontal_distance / (kGrenadeThrowSpeed * kGrenadeThrowSpeed);
    if (ratio > 1.0f) {
        return std::nullopt;  // past the range of any angle
    }
    return 0.5f * std::asin(ratio);
}

}  // namespace game
