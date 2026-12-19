#pragma once

#include <optional>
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

struct Traversal {
    std::vector<JumpPad> pads;
    std::vector<Teleporter> teleporters;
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
