#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/gtc/quaternion.hpp>

#include "engine/assets/surface.h"
#include "engine/physics/physics_world.h"
#include "game/shared/breakables.h"

namespace game {

// Reserve a range outside the Surface tags. Both raycast and crossings
// identify the same map piece, independent of the world's body allocation.
inline constexpr std::uint32_t kBreakMaterial = 0x80000000u;

inline std::optional<std::size_t> break_index(std::uint32_t material) {
    if (material < kBreakMaterial || material - kBreakMaterial >= kMaxBreakables)
        return std::nullopt;
    return material - kBreakMaterial;
}

class BreakCollision {
public:
    // Install once in each fresh world, in the bit order of the map markers.
    void install(eng::PhysicsWorld& world, std::span<const Breakable> pieces) {
        count_ = std::min(pieces.size(), kMaxBreakables);
        broken_ = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto& piece = pieces[i];
            const auto tread =
                piece.kind == BreakKind::Crate ? eng::Surface::Wood : eng::Surface::Glass;
            boxes_[i] = world.add_static_box(
                piece.center, piece.size * 0.5f, glm::quat{1.0f, 0.0f, 0.0f, 0.0f},
                kBreakMaterial + static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(tread));
        }
    }

    // Accept a complete mask so snapshots can skip any number of changes.
    void apply(eng::PhysicsWorld& world, std::uint64_t broken) {
        const auto changed = broken_ ^ broken;
        if (!changed)
            return;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto bit = std::uint64_t{1} << i;
            if (changed & bit)
                world.set_static_box_enabled(boxes_[i], (broken & bit) == 0);
        }
        broken_ = broken;
    }

private:
    std::array<eng::StaticBoxId, kMaxBreakables> boxes_{};
    std::size_t count_ = 0;
    std::uint64_t broken_ = 0;
};

}  // namespace game
