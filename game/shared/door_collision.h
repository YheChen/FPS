#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/gtc/quaternion.hpp>

#include "engine/assets/surface.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/hitscan.h"
#include "game/shared/player_movement.h"
#include "game/shared/traversal.h"

namespace game {

inline std::optional<std::size_t> usable_door(const Traversal& traversal,
                                              const eng::PhysicsWorld& world,
                                              const PlayerState& state, const InputCommand& command,
                                              const MoveConfig& movement) {
    if (traversal.doors.empty())
        return std::nullopt;
    const auto eye = state.position + glm::vec3{0, eye_height_for(state, movement), 0};
    const auto direction = view_direction(command.yaw, command.pitch);
    const auto hit = world.raycast(eye, direction, kDoorUseRange);
    return door_in_reach(traversal.doors, eye, direction, hit ? hit->distance : kDoorUseRange);
}

// Distance between the capsule axis and the closed leaf's bounding box.
// A player grazing the hinge can keep walking when someone tries to close it.
inline bool blocks_door(const Door& door, const PlayerState& state) {
    constexpr eng::CharacterConfig body;
    const auto height = state.crouching ? body.crouch_height : body.height;
    const auto middle = state.position + glm::vec3{0, height * 0.5f, 0};
    const auto gap = glm::max(glm::abs(middle - door.center) - door.size * 0.5f -
                                  glm::vec3{0, height * 0.5f - body.radius, 0},
                              glm::vec3{0});
    return glm::dot(gap, gap) <= body.radius * body.radius;
}

// A door is either solid or absent. Only the renderer animates the swing.
class DoorCollision {
public:
    void install(eng::PhysicsWorld& world, std::span<const Door> doors) {
        count_ = std::min(doors.size(), kMaxDoors);
        opened_ = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto& door = doors[i];
            const auto surface = door.metal ? eng::Surface::Metal : eng::Surface::Wood;
            boxes_[i] = world.add_static_box(door.center, door.size * 0.5f,
                                             glm::quat{1.0f, 0.0f, 0.0f, 0.0f},
                                             static_cast<std::uint32_t>(surface));
        }
    }

    // Full snapshot mask, in marker order. A lost delta never leaves a
    // stale collider behind after the next complete snapshot arrives.
    void apply(eng::PhysicsWorld& world, std::uint32_t opened) {
        const auto changed = opened_ ^ opened;
        if (changed == 0)
            return;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto bit = std::uint32_t{1} << i;
            if (changed & bit)
                world.set_static_box_enabled(boxes_[i], (opened & bit) == 0);
        }
        opened_ = opened;
    }

private:
    std::array<eng::StaticBoxId, kMaxDoors> boxes_{};
    std::size_t count_ = 0;
    std::uint32_t opened_ = 0;
};

}  // namespace game
