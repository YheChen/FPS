#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "engine/physics/physics_world.h"
#include "game/shared/grenade.h"
#include "game/shared/move_config.h"
#include "game/shared/protocol.h"

namespace game {

struct VisibilityQuery {
    SnapshotPlayer viewer;
    SnapshotPlayer target;
    std::uint32_t tick = 0;
    float rtt_seconds = 0.0f;
    bool teammates = false;
    bool radar = false;
    bool recently_seen = false;
};

// Remember only the last direct observation. A snapshot sent because of
// the hold must never refresh it, or one sighting would reveal a whole life.
constexpr bool recently_visible(std::uint32_t tick, std::optional<std::uint32_t> last_seen) {
    return last_seen && tick - *last_seen <= 30;
}

bool should_replicate(const VisibilityQuery& q, const eng::PhysicsWorld& world,
                      std::span<const SmokeCloud> smoke, std::uint32_t& rays,
                      const MoveConfig& movement = kMove);

}  // namespace game
