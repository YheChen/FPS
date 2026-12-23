#include "game/client/minimap_contacts.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>

namespace game {

bool MinimapSight::visible(glm::vec3 head) const {
    const auto clip = projection * glm::vec4(head, 1.0f);
    if (!(clip.w > 0 && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w &&
          std::abs(clip.z) <= clip.w))
        return false;
    const auto offset = head - camera.position;
    const float distance = glm::length(offset);
    return distance >= 0.01f && !world.raycast(camera.position, offset / distance, distance) &&
           !smoke_blocks(smoke, camera.position, head, tick);
}

void MinimapShots::listen(std::uint8_t viewer) {
    if (viewer_ != viewer)
        marks_ = {};
    viewer_ = viewer;
}

void MinimapShots::hear(std::uint8_t shooter, bool friendly, glm::vec3 from, glm::vec3 ear,
                        std::uint32_t tick, float range) {
    if (viewer_ != kNoPlayer && shooter < marks_.size() && shooter != viewer_ && !friendly &&
        glm::distance(from, ear) <= range)
        marks_[shooter] = {from, tick, true};
}

std::span<const glm::vec3> MinimapShots::active(std::uint32_t tick) {
    std::size_t count = 0;
    for (auto& mark : marks_) {
        if (tick - mark.tick >= 36)
            mark.live = false;
        if (mark.live)
            output_[count++] = mark.position;
    }
    return {output_.data(), count};
}

}  // namespace game
