#include "game/shared/map_markers.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "engine/assets/gltf_loader.h"

namespace game {
namespace {

constexpr std::array<std::string_view, 2> flags{"flag_a", "flag_b"};
constexpr std::array<std::string_view, 3> points{"point_0", "point_1", "point_2"};
constexpr std::array<std::string_view, 2> sites{"site_a", "site_b"};

struct PickupType {
    std::string_view prefix;
    PickupKind kind;
    std::uint16_t ticks;
};

constexpr std::array pickup_types{
    PickupType{"pickup_small_health_", PickupKind::SmallHealth, 10 * 60},
    PickupType{"pickup_large_health_", PickupKind::LargeHealth, 20 * 60},
    PickupType{"pickup_armor_", PickupKind::Armor, 20 * 60},
    PickupType{"pickup_ammo_", PickupKind::Ammo, 12 * 60},
};

std::optional<std::size_t> index_of(std::string_view digits) {
    if (digits.empty() || (digits.size() > 1 && digits.front() == '0')) {
        return std::nullopt;
    }
    std::size_t value = 0;
    const auto* end = digits.data() + digits.size();
    const auto result = std::from_chars(digits.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt;
    }
    return value;
}

}  // namespace

std::optional<MapMarkers> parse_map_markers(std::span<const eng::GltfNode> nodes,
                                            std::string& error) {
    error.clear();
    MapMarkers markers;
    // Bound storage by actual node count, never by an untrusted suffix.
    std::vector<std::optional<glm::vec3>> spawns;
    std::vector<std::optional<glm::vec3>> hills;
    std::array<std::optional<PickupSpawn>, kMaxPickups> pickups{};
    std::size_t pickup_count = 0;
    bool has_kill_height = false;
    for (const auto& node : nodes) {
        const std::string_view name = node.name;
        const bool is_kill_height = name == "kill_height";
        if (!name.starts_with("spawn_") && !name.starts_with("flag_") &&
            !name.starts_with("point_") && !name.starts_with("site_") &&
            !name.starts_with("pickup_") && !name.starts_with("hill_") && !is_kill_height) {
            continue;
        }
        const glm::vec3 position{node.transform[3]};
        if (node.mesh != -1 || !std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z)) {
            error = "expected an empty marker with a finite position: " + node.name;
            return std::nullopt;
        }

        if (is_kill_height) {
            if (has_kill_height) {
                error = "duplicate marker: " + node.name;
                return std::nullopt;
            }
            has_kill_height = true;
            markers.objectives.kill_height = position.y;
        } else if (name.starts_with("spawn_") || name.starts_with("hill_")) {
            const bool hill = name.starts_with("hill_");
            auto& positions = hill ? hills : spawns;
            const auto index = index_of(name.substr(hill ? 5u : 6u));
            if (!index || *index >= nodes.size() || (hill && *index >= kMaxHills)) {
                error = "invalid marker index: " + node.name;
                return std::nullopt;
            }
            if (positions.size() <= *index) {
                positions.resize(*index + 1);
            }
            if (positions[*index]) {
                error = "duplicate marker: " + node.name;
                return std::nullopt;
            }
            positions[*index] = position;
        } else if (name.starts_with("pickup_")) {
            const PickupType* type = nullptr;
            for (const auto& candidate : pickup_types) {
                if (name.starts_with(candidate.prefix)) {
                    type = &candidate;
                    break;
                }
            }
            const auto index = type ? index_of(name.substr(type->prefix.size())) : std::nullopt;
            if (!index || *index >= kMaxPickups) {
                error = "invalid pickup kind or index (expected 0-15): " + node.name;
                return std::nullopt;
            }
            if (pickups[*index]) {
                error = "duplicate pickup slot: " + node.name;
                return std::nullopt;
            }
            pickups[*index] = PickupSpawn{type->kind, position, type->ticks};
            ++pickup_count;
        } else {
            const auto assign = [&](const auto& names, auto& positions, auto& present) {
                for (std::size_t i = 0; i < names.size(); ++i) {
                    if (names[i] == name) {
                        if (present[i]) {
                            error = "duplicate marker: " + node.name;
                            return false;
                        }
                        positions[i] = position;
                        present.set(i);
                        return true;
                    }
                }
                return false;
            };
            if (!assign(flags, markers.objectives.bases, markers.flags_present) &&
                !assign(points, markers.objectives.points, markers.points_present) &&
                !assign(sites, markers.sites, markers.sites_present)) {
                if (error.empty()) {
                    error = "unknown marker: " + node.name;
                }
                return std::nullopt;
            }
        }
    }
    const auto collect = [&](const auto& positions, auto& result, const char* prefix) {
        for (std::size_t i = 0; i < positions.size(); ++i) {
            if (!positions[i]) {
                error = prefix + std::to_string(i);
                return false;
            }
            result.push_back(*positions[i]);
        }
        return true;
    };
    if (!collect(spawns, markers.spawns, "missing spawn_") ||
        !collect(hills, markers.objectives.hills, "missing hill_")) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < pickup_count; ++i) {
        if (!pickups[i]) {
            error = "missing pickup slot " + std::to_string(i);
            return std::nullopt;
        }
        markers.pickups.push_back(*pickups[i]);
    }
    return markers;
}

std::optional<std::string> marker_error(const MapMarkers& markers, MatchMode mode) {
    std::string missing;
    const auto append = [&](std::string_view name) {
        if (!missing.empty()) {
            missing += ", ";
        }
        missing += name;
    };
    if (markers.spawns.empty()) {
        append("spawn_0");
    }
    const auto require = [&](const auto& names, const auto& present) {
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (!present[i]) {
                append(names[i]);
            }
        }
    };
    switch (mode) {
        case MatchMode::Ctf:
            require(flags, markers.flags_present);
            break;
        case MatchMode::Domination:
            require(points, markers.points_present);
            break;
        case MatchMode::Search:
            require(sites, markers.sites_present);
            break;
        case MatchMode::Hardpoint:
            if (markers.objectives.hills.empty())
                append("hill_0");
            if (markers.objectives.hills.size() < 2)
                append("hill_1");
            break;
        case MatchMode::GunGame:
        case MatchMode::KillConfirmed:
        case MatchMode::Tdm:
        case MatchMode::Ffa:
            break;
    }
    if (!missing.empty()) {
        return "missing markers: " + missing;
    }
    if (markers.pickups.size() > kMaxPickups) {
        return "too many pickup markers";
    }
    if (markers.objectives.hills.size() > kMaxHills) {
        return "too many hill markers";
    }
    return std::nullopt;
}

}  // namespace game
