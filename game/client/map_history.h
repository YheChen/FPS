#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "game/shared/box_map.h"
#include "game/shared/breakables.h"
#include "game/shared/map_markers.h"

namespace game {

// A gesture can generate many preview revisions but only one undo step.
// Store the selection along with each draft, so restoring a deleted object
// also restores its inspector, even when the indices have shifted.
struct MapDraft {
    BoxMap map;
    std::size_t index = 0;
    bool marker = false;

    MapBox* box() { return !marker && index < map.boxes.size() ? &map.boxes[index] : nullptr; }
    BoxMarker* point() {
        return marker && index < map.markers.size() ? &map.markers[index] : nullptr;
    }
};

// Pickups share a sequence, as do glass and crates. Fill the first gap.
inline std::optional<std::string> next_marker(const BoxMap& map, std::string_view pattern) {
    for (std::size_t i = 0; i <= map.markers.size(); ++i) {
        if (breakable_marker(pattern) && i >= kMaxBreakables)
            return std::nullopt;
        auto name = std::string(pattern);
        const auto pos = name.find("{}");
        if (pos != std::string::npos)
            name.replace(pos, 2, std::to_string(i));
        const auto used = [&](const BoxMarker& marker) {
            if (breakable_marker(name))
                return breakable_marker(marker.name) && marker.name.substr(6) == name.substr(6);
            if (name.starts_with("pickup_"))
                return marker.name.starts_with("pickup_") &&
                       marker.name.ends_with("_" + std::to_string(i));
            return marker.name == name;
        };
        if (std::none_of(map.markers.begin(), map.markers.end(), used))
            return name;
        if (pos == std::string::npos)
            break;
    }
    return std::nullopt;
}

// Transform the ray into the box's unit cube, keeping its parameter in
// world metres so differently scaled, rotated boxes can be compared.
inline float box_hit(const MapBox& box, glm::vec3 eye, glm::vec3 ray, float limit) {
    if (glm::any(glm::lessThanEqual(box.size, glm::vec3{0})))
        return limit;
    const auto inverse = glm::inverse(box_transform(box));
    const glm::vec3 origin{inverse * glm::vec4(eye, 1)};
    const glm::vec3 direction{inverse * glm::vec4(ray, 0)};
    float near_hit = 0;
    float far_hit = limit;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-7f) {
            if (std::abs(origin[axis]) > 0.5f)
                return limit;
            continue;
        }
        const float a = (-0.5f - origin[axis]) / direction[axis];
        const float b = (0.5f - origin[axis]) / direction[axis];
        near_hit = std::max(near_hit, std::min(a, b));
        far_hit = std::min(far_hit, std::max(a, b));
    }
    return near_hit <= far_hit ? near_hit : limit;
}

class MapHistory {
public:
    MapDraft draft{starter_box_map()};
    std::size_t revision = 1;
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    void undo() { restore(undo_, redo_); }
    void redo() { restore(redo_, undo_); }

    void edit(unsigned gesture = 0) {
        if (!gesture || gesture != gesture_) {
            if (undo_.size() == 64)
                undo_.pop_front();
            undo_.push_back(draft);
            redo_.clear();
        }
        gesture_ = gesture;
        ++revision;
    }
    void release() { gesture_ = 0; }

private:
    using Stack = std::deque<MapDraft>;
    Stack undo_;
    Stack redo_;
    unsigned gesture_ = 0;

    void restore(Stack& from, Stack& to) {
        if (from.empty())
            return;
        to.push_back(std::move(draft));
        draft = std::move(from.back());
        from.pop_back();
        release();
        ++revision;
    }
};
}  // namespace game
