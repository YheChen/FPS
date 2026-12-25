#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/traversal.h"

namespace game {

struct SceneryPart {
    glm::mat4 model;
    glm::vec3 tint;
};

// Unit cubes shared by the shadow and colour passes. Door angles are cosmetic,
// while a rider's platform must use the same tick as movement prediction.
class MovingScenery {
public:
    // Snap on the first frame, map previews and playback seeks. The returned
    // span is valid until the next update or reset.
    std::span<const SceneryPart> update(const Traversal& traversal, std::uint32_t open_doors,
                                        std::uint32_t server_tick, float dt, bool snap = false);
    void reset();

private:
    std::array<float, kMaxDoors> phase_{};
    bool initialized_ = false;
    std::vector<SceneryPart> parts_;
};

}  // namespace game
