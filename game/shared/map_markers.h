#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/protocol.h"
#include "game/shared/traversal.h"

namespace eng {
struct GltfNode;
}

namespace game {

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

// World-space feet positions. A marker at the origin is valid, so track
// presence explicitly. A map can support a subset of the match modes.
struct MapMarkers {
    std::vector<glm::vec3> spawns;
    ObjectiveLayout objectives;
    Sites sites{};
    std::bitset<2> flags_present;
    std::bitset<3> points_present;
    std::bitset<2> sites_present;
    std::vector<PickupSpawn> pickups;  // global numeric suffix = snapshot slot
    Traversal traversal;
};

// Parse once per map. Reject malformed marker nodes independently of the
// mode, then validate required markers for each entry in the rotation.
std::optional<MapMarkers> parse_map_markers(std::span<const eng::GltfNode> nodes,
                                            std::string& error);
std::optional<std::string> marker_error(const MapMarkers& markers, MatchMode mode);

}  // namespace game
