#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/map_markers.h"
#include "game/shared/move_config.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// A lethal hit replaces the ordinary hit award. A knife kill takes precedence
// even if the ray also clipped the head.
constexpr std::uint32_t zombie_award(bool kill, bool headshot, bool knife) {
    return !kill ? 10u : knife ? 130u : headshot ? 100u : 60u;
}

inline constexpr std::uint32_t kZombieTrapPrice = 500;
inline constexpr std::uint32_t kZombieBeaconPrice = 3000;

// Zones use full dimensions. Include feet on the edge of the painted area.
inline bool zombie_inside(glm::vec3 feet, glm::vec3 center, glm::vec3 size) {
    return glm::all(glm::lessThanEqual(glm::abs(feet - center), size * 0.5f));
}

inline constexpr std::uint32_t kZombieBenchPrice = 2500;
inline constexpr std::uint32_t kZombieCratePrice = 650;
inline constexpr std::uint8_t kCrateUses = 4;
constexpr std::string_view zombie_perk_name(ZombiePerk perk) {
    constexpr std::array<std::string_view, 5> names{"Hull", "Ratchet", "Relay", "Pulse", "Hush"};
    return names.at(static_cast<std::size_t>(perk));
}
constexpr std::uint32_t zombie_perk_price(ZombiePerk perk) {
    constexpr std::array<std::uint32_t, 5> prices{1000, 750, 600, 1250, 900};
    return prices.at(static_cast<std::size_t>(perk));
}
std::uint8_t zombie_crate_draw(std::uint32_t tick, std::uint8_t player, std::uint8_t allowed);
std::uint8_t zombie_crate_move(std::uint32_t tick, std::uint8_t player, std::uint8_t current,
                               std::size_t count);

enum class ZombieUse { None, WallGun, Barrier, Window, Power, Perk, Bench, Crate, Trap, Beacon };
struct ZombieTarget {
    ZombieUse kind = ZombieUse::None;
    std::size_t index = 0;
    glm::vec3 point{};
    float eye_height = kMove.eye_height;
};

// The prompt and the server use the same geometry. No price, index or
// target position is supplied by the player.
ZombieTarget zombie_target(const MapMarkers& map, const ZombieEconomy& economy, glm::vec3 feet,
                           glm::vec3 forward, float eye_height = kMove.eye_height);
bool zombie_sight(const eng::PhysicsWorld& world, glm::vec3 feet, const ZombieTarget& target);

class ZombieBarrierCollision {
public:
    void install(eng::PhysicsWorld& world, const MapMarkers& map);
    void apply(eng::PhysicsWorld& world, std::uint16_t opened);

private:
    std::array<eng::StaticBoxId, 16> bodies_{};
    std::size_t count_ = 0;
    std::uint16_t opened_ = 0;
};

// Rebuild from the static grid only once for both sets of obstacles.
class NavGrid;
void block_zombie_routes(NavGrid& grid, const MapMarkers& map, std::uint64_t broken,
                         std::uint16_t opened);

}  // namespace game
