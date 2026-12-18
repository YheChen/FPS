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

struct Route {
    const eng::GltfNode* start = nullptr;
    const eng::GltfNode* end = nullptr;
};

struct RouteNames {
    std::string_view prefix;
    std::string_view start;
    std::string_view end;
};

constexpr RouteNames pad_names{"jumppad_", "", "_target"};
constexpr RouteNames teleport_names{"teleport_", "_in", "_out"};

// Remote player poses use signed Q8.8 for both metres and metres/second.
bool in_pose_range(glm::vec3 value) {
    return glm::all(glm::greaterThanEqual(value, glm::vec3{-128.0f})) &&
           glm::all(glm::lessThanEqual(value, glm::vec3{32767.0f / 256.0f}));
}

bool collect_routes(const std::vector<Route>& routes, const RouteNames& names, Traversal& traversal,
                    std::string& error) {
    const bool pad = names.prefix == pad_names.prefix;
    for (std::size_t i = 0; i < routes.size(); ++i) {
        const auto& [start, end] = routes[i];
        if (!start || !end) {
            error = "missing ";
            error += names.prefix;
            error += std::to_string(i);
            error += start ? names.end : names.start;
            return false;
        }
        const glm::vec3 from{start->transform[3]};
        const glm::vec3 to{end->transform[3]};
        if (in_traversal_trigger(to, from, pad)) {
            error = "destination overlaps its trigger: " + end->name;
            return false;
        }
        if (pad) {
            const auto launch = make_jump_pad(from, to);
            if (!in_pose_range(launch.velocity)) {
                error = "launch velocity out of range: " + start->name;
                return false;
            }
            traversal.pads.push_back(launch);
        } else {
            // Project local -Z through the full world transform. In game
            // coordinates yaw zero faces -Z and positive yaw turns toward +X.
            const glm::vec3 forward{-end->transform[2]};
            if (!std::isfinite(forward.x) || !std::isfinite(forward.y) ||
                !std::isfinite(forward.z) || std::hypot(forward.x, forward.z) < 1e-6f) {
                error = "invalid exit facing: " + end->name;
                return false;
            }
            traversal.teleporters.push_back({from, to, std::atan2(forward.x, -forward.z)});
        }
    }
    return true;
}

}  // namespace

bool numbered_breakable(std::string_view name) {
    return breakable_marker(name) && index_of(name.substr(6)).has_value();
}

std::optional<MapMarkers> parse_map_markers(std::span<const eng::GltfNode> nodes,
                                            std::string& error) {
    error.clear();
    MapMarkers markers;
    // Bound storage by actual node count, never by an untrusted suffix.
    std::vector<std::optional<glm::vec3>> spawns;
    std::vector<std::optional<glm::vec3>> hills;
    std::vector<Route> pads;
    std::vector<Route> teleporters;
    std::array<std::optional<PickupSpawn>, kMaxPickups> pickups{};
    std::size_t pickup_count = 0;
    std::vector<std::optional<Breakable>> pieces;
    bool has_kill_height = false;
    for (const auto& node : nodes) {
        const std::string_view name = node.name;
        const bool is_kill_height = name == "kill_height";
        const bool pad = name.starts_with(pad_names.prefix);
        const bool teleport = name.starts_with(teleport_names.prefix);
        const bool piece = breakable_marker(name);
        if (piece && node.mesh != -1 && !numbered_breakable(name))
            continue;
        if (!name.starts_with("spawn_") && !name.starts_with("flag_") &&
            !name.starts_with("point_") && !name.starts_with("site_") &&
            !name.starts_with("pickup_") && !name.starts_with("hill_") && !pad && !teleport &&
            !piece && !is_kill_height) {
            continue;
        }
        const glm::vec3 position{node.transform[3]};
        if (node.mesh != -1 || !std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z)) {
            error = "expected an empty marker with a finite position: " + node.name;
            return std::nullopt;
        }

        if (piece) {
            const auto index = index_of(name.substr(6));
            if (!index || *index >= kMaxBreakables) {
                error = "invalid breakable index (expected 0-63): " + node.name;
                return std::nullopt;
            }
            const auto& t = node.transform;
            const glm::vec3 size{t[0].x, t[1].y, t[2].z};
            // Require a positive diagonal scale with no rotation or shear.
            if (t[0] != glm::vec4{size.x, 0, 0, 0} || t[1] != glm::vec4{0, size.y, 0, 0} ||
                t[2] != glm::vec4{0, 0, size.z, 0} || t[3].w != 1.0f ||
                glm::any(glm::lessThan(size, glm::vec3{0.001f})) ||
                !in_pose_range(position - 0.5f * size) || !in_pose_range(position + 0.5f * size)) {
                error = "invalid breakable size or transform: " + node.name;
                return std::nullopt;
            }
            if (pieces.size() <= *index)
                pieces.resize(*index + 1);
            if (pieces[*index]) {
                error = "duplicate breakable slot: " + node.name;
                return std::nullopt;
            }
            const auto kind = name.starts_with("glass_") ? BreakKind::Glass : BreakKind::Crate;
            pieces[*index] = Breakable{kind, position, size};
        } else if (is_kill_height) {
            if (has_kill_height) {
                error = "duplicate marker: " + node.name;
                return std::nullopt;
            }
            has_kill_height = true;
            markers.objectives.kill_height = position.y;
        } else if (pad || teleport) {
            const auto& names = pad ? pad_names : teleport_names;
            const auto tail = name.substr(names.prefix.size());
            const auto split = tail.find('_');
            const auto index = index_of(tail.substr(0, split));
            const auto suffix =
                split == std::string_view::npos ? std::string_view{} : tail.substr(split);
            const bool start = suffix == names.start;
            if (!index || *index >= nodes.size() || (!start && suffix != names.end) ||
                !in_pose_range(position)) {
                error = "invalid traversal marker: " + node.name;
                return std::nullopt;
            }
            auto& routes = pad ? pads : teleporters;
            if (routes.size() <= *index) {
                routes.resize(*index + 1);
            }
            auto& slot = start ? routes[*index].start : routes[*index].end;
            if (slot) {
                error = "duplicate marker: " + node.name;
                return std::nullopt;
            }
            slot = &node;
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
        !collect(hills, markers.objectives.hills, "missing hill_") ||
        !collect(pieces, markers.breakables, "missing breakable slot ") ||
        !collect_routes(pads, pad_names, markers.traversal, error) ||
        !collect_routes(teleporters, teleport_names, markers.traversal, error)) {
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
        case MatchMode::Infected:
        case MatchMode::Oitc:
        case MatchMode::Duel:
        case MatchMode::Survival:
        case MatchMode::Zombies:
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
    if (markers.breakables.size() > kMaxBreakables) {
        return "too many breakable markers";
    }
    return std::nullopt;
}

}  // namespace game
