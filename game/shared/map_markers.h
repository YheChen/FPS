#pragma once

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/breakables.h"
#include "game/shared/protocol.h"
#include "game/shared/traversal.h"
#include "game/shared/weapon.h"

namespace eng {
struct GltfNode;
}

namespace game {

// The browser menu lists these before any map package has loaded. The
// first entry is the default for both local and dedicated Zombies games.
inline constexpr std::array<std::string_view, 2> kZombieMaps{"maps/coldstore.glb",
                                                             "maps/depot.glb"};

struct ObjectiveLayout {
    std::array<glm::vec3, 2> bases{};
    std::array<glm::vec3, 3> points{};
    std::vector<glm::vec3> hills;  // Hardpoint rotation, in hill_N order
    float kill_height = -20.0f;    // Players die and dropped flags return below this world Y.
};

using Sites = std::array<glm::vec3, 2>;

enum class PickupKind : std::uint8_t { SmallHealth, LargeHealth, Armor, Ammo };

struct PickupSpawn {
    PickupKind kind;
    glm::vec3 position;
    std::uint16_t respawn_ticks;
};

constexpr bool breakable_marker(std::string_view name) {
    return name.starts_with("glass_") || name.starts_with("crate_");
}

// Only numbered names are reserved on meshes. Shipped maps also have
// permanent meshes named e.g. crate_a:metal.
bool numbered_breakable(std::string_view name);

// Wall weapons are at the centre of the outline. Local -Z points into the room.
struct WallGun {
    glm::vec3 position;
    std::uint8_t weapon;
    std::uint32_t price;
    std::uint32_t ammo_price;
    glm::vec3 inward{0, 0, 1};
};

struct ZombieBarrier {
    glm::vec3 center;
    glm::vec3 size;
    std::uint32_t price;
};

// Feet at the sill, local -Z into the room. Area zero is always open.
// Opening barrier N activates area N + 1.
struct ZombieWindow {
    glm::vec3 position;
    glm::vec3 inward;
    std::uint8_t area;
};

struct ZombieSpawn {
    glm::vec3 position;
    std::uint8_t area;
    std::uint8_t window;
};

// Trigger boxes are axis aligned. Size is the full span in world metres.
struct ZombieZone {
    glm::vec3 center;
    glm::vec3 size;
};

struct ZombieTrap {
    glm::vec3 center;
    glm::vec3 size;
    glm::vec3 lever;
};

struct PerkMachine {
    glm::vec3 position;
    ZombiePerk perk;
};

inline constexpr std::size_t kMaxSurfGates = 32;
inline constexpr float kSurfGateRadius = 5.0f;
inline constexpr float kSurfGateHalfHeight = 1.0f;

// A standing rider's feet can be slightly above the deck. Callers also
// check ground contact so flying over a landing does not count.
inline bool on_surf_gate(const glm::vec3& feet, const glm::vec3& gate) {
    const auto d = feet - gate;
    return d.y >= -kSurfGateHalfHeight && d.y <= kSurfGateHalfHeight &&
           d.x * d.x + d.z * d.z <= kSurfGateRadius * kSurfGateRadius;
}

// World-space feet positions except for interaction panels and box centres.
// A marker at the origin is valid, so track presence explicitly. A map can
// support a subset of the match modes.
struct MapMarkers {
    std::vector<glm::vec3> spawns;
    ObjectiveLayout objectives;
    Sites sites{};
    std::bitset<2> flags_present;
    std::bitset<3> points_present;
    std::bitset<2> sites_present;
    std::vector<PickupSpawn> pickups;  // global numeric suffix = snapshot slot
    Traversal traversal;
    std::vector<Breakable> breakables;  // Glass and crates share snapshot bit indices.
    std::vector<WallGun> wallguns;
    std::vector<ZombieBarrier> barriers;
    std::vector<ZombieWindow> windows;
    std::vector<ZombieSpawn> zombie_spawns;
    std::optional<glm::vec3> power;
    std::optional<glm::vec3> bench;
    std::vector<ZombieTrap> traps;
    std::optional<glm::vec3> beacon;
    std::optional<ZombieZone> exfil;
    std::vector<PerkMachine> perk_machines;
    std::vector<glm::vec3> random_crates;
    std::vector<std::string> crate_rooms;  // Optional HUD label per numbered crate pad.
    std::vector<glm::vec3> surf_gates;     // In course order. The final landing is the finish.
};

// Parse once per map. Reject malformed marker nodes independently of the
// mode, then validate required markers for each entry in the rotation.
std::optional<MapMarkers> parse_map_markers(std::span<const eng::GltfNode> nodes,
                                            std::string& error);
std::optional<std::string> marker_error(const MapMarkers& markers, MatchMode mode);

}  // namespace game
