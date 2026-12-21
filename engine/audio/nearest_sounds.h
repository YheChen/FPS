#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

#include <glm/glm.hpp>

namespace eng {

// Rebuild this set from playing and queued instances together. Picking just
// the nearest new sounds each frame would let overlapping tails pile up.
inline constexpr std::size_t kMaxZombieSounds = 4;

template <class Id>
class NearestSounds {
public:
    void consider(Id id, glm::vec3 offset, float range) {
        const float distance2 = glm::dot(offset, offset);
        if (!(range > 0.0f && distance2 <= range * range))
            return;
        if (size_ < entries_.size()) {
            entries_[size_++] = {id, distance2};
            return;
        }
        auto& farthest = *std::max_element(
            entries_.begin(), entries_.end(),
            [](const Entry& a, const Entry& b) { return a.distance2 < b.distance2; });
        // Keep a playing voice on a tie, so two co-located calls do not
        // interrupt one another on every update.
        if (distance2 < farthest.distance2)
            farthest = {id, distance2};
    }

    bool contains(Id id) const {
        for (std::size_t i = 0; i < size_; ++i)
            if (entries_[i].id == id)
                return true;
        return false;
    }

private:
    struct Entry {
        Id id;
        float distance2;
    };
    std::array<Entry, kMaxZombieSounds> entries_{};
    std::size_t size_ = 0;
};

}  // namespace eng
