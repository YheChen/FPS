#include "game/shared/ping.h"

#include <cstdint>
#include <optional>
#include <span>

#include "game/shared/hitscan.h"

namespace game {

std::optional<PingHit> resolve_ping(const eng::PhysicsWorld& world, glm::vec3 eye,
                                    glm::vec3 direction, std::span<const PingEnemy> enemies,
                                    std::span<const PingTarget> targets,
                                    std::span<const SmokeCloud> smoke, std::uint32_t tick) {
    const auto wall = world.raycast(eye, direction, kPingRange);

    // An enemy standing on an objective wins over its marker. Use the actual
    // point in sight, even if only the top of the capsule clears cover.
    std::optional<float> closest;
    for (const auto& enemy : enemies) {
        const auto hit =
            ray_vertical_capsule(eye, direction, enemy.feet, enemy.radius, enemy.height);
        if (hit && *hit <= kPingRange && (!wall || *hit < wall->distance) &&
            (!closest || *hit < *closest)) {
            closest = hit;
        }
    }
    if (closest) {
        const auto point = eye + direction * *closest;
        if (!smoke_blocks(smoke, eye, point, tick))
            return PingHit{PingKind::Enemy, point};
    }

    std::optional<PingHit> result;
    if (wall)
        result = PingHit{PingKind::Location, wall->position};
    float limit = wall ? wall->distance : kPingRange;
    for (const auto& target : targets) {
        const auto offset = target.position - eye;
        const float along = glm::dot(offset, direction);
        if (along <= 0.0f || along > limit ||
            glm::length(offset - direction * along) > target.radius)
            continue;

        // The aim tolerance can reach around a corner. Check the exact point
        // we would send, too, so a hidden item cannot give itself away.
        const float distance = glm::length(offset);
        if (distance > kPingRange || world.raycast(eye, offset / distance, distance) ||
            smoke_blocks(smoke, eye, target.position, tick))
            continue;
        limit = along;
        result = PingHit{target.kind, target.position};
    }
    return result;
}

}  // namespace game
