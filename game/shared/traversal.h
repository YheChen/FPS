#pragma once

#include <optional>
#include <vector>

#include <glm/glm.hpp>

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

// Solve once when collecting the map's paired markers.
JumpPad make_jump_pad(glm::vec3 position, glm::vec3 target);

// The navigation grid uses the same footprint as player movement.
bool in_traversal_trigger(const glm::vec3& position, const glm::vec3& entry, bool pad);

// Returned to the caller that owns view angles. A teleport turns the
// player on this tick, leaving subsequent mouse input free to turn again.
struct TraversalEvent {
    bool launched = false;
    std::optional<float> exit_yaw;
};

}  // namespace game
