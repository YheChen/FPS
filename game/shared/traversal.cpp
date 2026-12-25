#include "game/shared/traversal.h"

#include <algorithm>
#include <cmath>

#include "game/shared/player_movement.h"

namespace game {

glm::vec3 lift_position(const Lift& lift, std::uint32_t tick) {
    const auto phase = tick % kLiftCycleTicks;
    const auto leg = phase % (kLiftCycleTicks / 2);
    const bool ascending = phase < kLiftCycleTicks / 2;
    if (leg <= kLiftDwellTicks)
        return ascending ? lift.center : lift.top;
    const float fraction =
        static_cast<float>(leg - kLiftDwellTicks) / static_cast<float>(kLiftTravelTicks);
    return glm::mix(lift.center, lift.top, ascending ? fraction : 1.0f - fraction);
}

std::optional<std::size_t> door_in_reach(std::span<const Door> doors, glm::vec3 eye, glm::vec3 aim,
                                         float clear_distance) {
    if (!(glm::dot(aim, aim) > 0.0f))
        return std::nullopt;
    std::optional<std::size_t> nearest;
    // A closed door is itself a solid hit. Allow a millimetre of
    // disagreement between the physics query and the marker's box.
    float range = std::min(kDoorUseRange, clear_distance + 0.001f);
    for (std::size_t i = 0; i < std::min(doors.size(), kMaxDoors); ++i) {
        const auto half = doors[i].size * 0.5f;
        const auto delta = doors[i].center - eye;
        float enter = 0.0f;
        float leave = range;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(aim[axis]) < 1e-6f) {
                if (std::abs(delta[axis]) > half[axis]) {
                    leave = -1.0f;
                    break;
                }
                continue;
            }
            const float a = (delta[axis] - half[axis]) / aim[axis];
            const float b = (delta[axis] + half[axis]) / aim[axis];
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
        }
        if (enter <= leave && (!nearest || enter < range)) {
            nearest = i;
            range = enter;
        }
    }
    return nearest;
}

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
