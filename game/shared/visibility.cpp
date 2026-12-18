#include "game/shared/visibility.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>

#include "game/shared/footsteps.h"
#include "game/shared/interpolation.h"
#include "game/shared/player_movement.h"

namespace game {

bool should_replicate(const VisibilityQuery& q, const eng::PhysicsWorld& world,
                      std::span<const SmokeCloud> smoke, std::uint32_t& rays,
                      const MoveConfig& movement) {
    if (q.teammates || q.radar || q.recently_seen)
        return true;

    const auto& viewer = q.viewer;
    const auto& target = q.target;
    const bool crouching = (target.flags & kFlagCrouching) != 0;
    if ((target.flags & kFlagOnGround) && (target.flags & kFlagAlive)) {
        const float speed = glm::length(glm::vec2{target.velocity.x, target.velocity.z});
        const float range = footstep_hearing_range(speed, crouching, target.light_step, movement);
        if (range > 0.0f && glm::distance(viewer.position, target.position) <= range)
            return true;
    }

    const auto clear = [&](glm::vec3 from, glm::vec3 to) {
        if (smoke_blocks(smoke, from, to, q.tick))
            return false;
        const auto delta = to - from;
        const float distance = glm::length(delta);
        if (distance < 0.0001f)
            return true;
        ++rays;
        return !world.raycast(from, delta / distance, distance);
    };

    const float lead = 0.5f * std::max(0.0f, q.rtt_seconds) +
                       static_cast<float>(kInterpolationDelayTicks / kTickRate) + 0.05f;
    const float eye_height =
        (viewer.flags & kFlagCrouching) ? movement.crouch_eye_height : movement.eye_height;
    const glm::vec3 eye = viewer.position + glm::vec3{0, eye_height, 0};
    const auto right = 0.6f * glm::vec3{std::cos(viewer.yaw), 0, std::sin(viewer.yaw)};
    const float height = crouching ? movement.crouch_height : movement.stand_height;
    const auto displacement = target.velocity * lead;
    const auto chest = target.position + glm::vec3{0, 0.7f * height, 0};
    // Keep a moving player visible while they are still in the open, even
    // if their projected position has already rounded a corner. This also
    // saves the projection ray on common, unobstructed sightlines.
    if (displacement != glm::vec3{} && clear(eye, chest))
        return true;
    // Never extrapolate through a thin wall or across a smoke screen.
    const auto feet =
        clear(chest, chest + displacement) ? target.position + displacement : target.position;
    const auto sees_target = [&](glm::vec3 origin) {
        for (const float fraction : std::array{0.93f, 0.7f, 0.48f, 0.05f}) {
            if (clear(origin, feet + glm::vec3{0, fraction * height, 0}))
                return true;
        }
        return false;
    };
    if (sees_target(eye))
        return true;
    for (const auto& origin : std::array{eye + right, eye - right, eye + viewer.velocity * lead}) {
        if (origin != eye && clear(eye, origin) && sees_target(origin))
            return true;
    }
    return false;
}

}  // namespace game
