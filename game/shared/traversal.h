#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/move_config.h"

namespace game {

inline constexpr float kTraversalRadius = 0.9f;

struct JumpPad {
    glm::vec3 position{};
    glm::vec3 target{};
    glm::vec3 velocity{};  // launch from the centre
    float flight_seconds = 0.0f;
};

struct Teleporter {
    glm::vec3 entry{};
    glm::vec3 exit{};
    float yaw = 0.0f;  // exit direction, radians
};

inline constexpr std::size_t kMaxDoors = 32;  // one bit per door
inline constexpr float kDoorUseRange = 2.0f;

// Markers use full box dimensions, centred on the marker's translation.
struct Door {
    glm::vec3 center{};
    glm::vec3 size{};
    bool metal = false;
};

struct Ladder {
    glm::vec3 center{};
    glm::vec3 size{};
    glm::vec3 outward{0, 0, 1};  // from wall to climber
};

struct Lift {
    glm::vec3 center{};  // centre of platform at the lower stop
    glm::vec3 size{};
    glm::vec3 top{};  // centre at the upper stop
};

inline constexpr float kLadderSpeed = 3.0f;
inline constexpr std::uint32_t kLiftDwellTicks = 120;
inline constexpr std::uint32_t kLiftTravelTicks = 180;
inline constexpr std::uint32_t kLiftCycleTicks = 2 * (kLiftDwellTicks + kLiftTravelTicks);
glm::vec3 lift_position(const Lift& lift, std::uint32_t tick);

// Nearest leaf intersected by a unit view ray, whether open or closed.
// Clip the interaction against the first solid hit to exclude walls.
std::optional<std::size_t> door_in_reach(std::span<const Door> doors, glm::vec3 eye, glm::vec3 aim,
                                         float clear_distance = kDoorUseRange);

struct Traversal {
    std::vector<JumpPad> pads;
    std::vector<Teleporter> teleporters;
    std::vector<Door> doors;
    std::vector<Ladder> ladders;
    std::vector<Lift> lifts;
};

// Map markers initially use the default solution. Recompute after selecting
// a match's gravity and air speed, leaving shared map assets untouched.
JumpPad make_jump_pad(glm::vec3 position, glm::vec3 target, const MoveConfig& movement = kMove);
void configure_jump_pads(Traversal& traversal, const MoveConfig& movement);

// The navigation grid uses the same footprint as player movement.
bool in_traversal_trigger(const glm::vec3& position, const glm::vec3& entry, bool pad);

// Returned to the caller that owns view angles. A teleport turns the
// player on this tick, leaving subsequent mouse input free to turn again.
struct TraversalEvent {
    bool launched = false;
    std::optional<float> exit_yaw;
};

}  // namespace game
