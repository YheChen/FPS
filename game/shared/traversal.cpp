#include "game/shared/traversal.h"

#include <algorithm>
#include <cmath>

#include "game/shared/player_movement.h"

namespace game {

bool in_traversal_trigger(const glm::vec3& position, const glm::vec3& entry, bool pad) {
    const glm::vec3 offset = position - entry;
    return offset.y >= -0.25f && offset.y <= (pad ? 0.25f : 1.5f) &&
           offset.x * offset.x + offset.z * offset.z <= kTraversalRadius * kTraversalRadius;
}

JumpPad make_jump_pad(glm::vec3 position, glm::vec3 target, const MoveConfig& movement) {
    const glm::vec3 delta = target - position;
    // Clear the higher end by at least two metres. Long arcs also need
    // enough time to stay under the air-speed cap, even with the LMG and
    // a launch from the far rim.
    const float gravity = movement.gravity;
    const float apex = std::max(delta.y, 0.0f) + 2.0f;
    const float arc =
        std::sqrt(2.0f * apex / gravity) + std::sqrt(2.0f * (apex - delta.y) / gravity);
    const float reach = std::hypot(delta.x, delta.z) + kTraversalRadius;
    const float duration = std::max(arc, reach / (movement.max_air_speed * 0.9f));
    const float time = std::ceil(duration / kTickSeconds) * kTickSeconds;

    // Gravity is applied before each of the next N steps, so the total
    // drop is g * dt^2 * N * (N + 1) / 2.
    glm::vec3 velocity = delta / time;
    velocity.y += 0.5f * gravity * (time + kTickSeconds);
    return {position, target, velocity, time};
}

void configure_jump_pads(Traversal& traversal, const MoveConfig& movement) {
    for (auto& pad : traversal.pads)
        pad = make_jump_pad(pad.position, pad.target, movement);
}

}  // namespace game
