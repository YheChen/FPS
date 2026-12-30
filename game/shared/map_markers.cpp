#include "game/shared/map_markers.h"

#include <yyjson.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "engine/assets/gltf_loader.h"
#include "game/shared/weapon.h"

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
constexpr RouteNames lift_names{"lift_", "", "_top"};

// Remote player poses use signed Q8.8 for both metres and metres/second.
bool in_pose_range(glm::vec3 value) {
    return glm::all(glm::greaterThanEqual(value, glm::vec3{-128.0f})) &&
           glm::all(glm::lessThanEqual(value, glm::vec3{32767.0f / 256.0f}));
}

// A switchable box has a positive diagonal scale and no rotation or shear.
std::optional<glm::vec3> box_size(const glm::mat4& t) {
    const glm::vec3 size{t[0].x, t[1].y, t[2].z};
    const glm::vec3 center{t[3]};
    if (t[0] != glm::vec4{size.x, 0, 0, 0} || t[1] != glm::vec4{0, size.y, 0, 0} ||
        t[2] != glm::vec4{0, 0, size.z, 0} || t[3].w != 1.0f ||
        glm::any(glm::lessThan(size, glm::vec3{0.001f})) || !in_pose_range(center - 0.5f * size) ||
        !in_pose_range(center + 0.5f * size))
        return std::nullopt;
    return size;
}

struct TraversalBoxes {
    std::vector<std::optional<Door>> doors;
    std::vector<std::optional<Ladder>> ladders;

    bool add(const eng::GltfNode& node, std::size_t node_count) {
        const std::string_view name = node.name;
        const bool door = name.starts_with("door_");
        const auto index = index_of(name.substr(door ? 5u : 7u));
        const auto size = box_size(node.transform);
        if (!index || *index >= node_count || !size)
            return false;

        const glm::vec3 center{node.transform[3]};
        const auto put = [&](auto& slots, auto value) {
            if (slots.size() <= *index)
                slots.resize(*index + 1);
            if (slots[*index])
                return false;
            slots[*index] = value;
            return true;
        };

        // Both fields are optional. If present, require exactly one typed key.
        std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(nullptr, yyjson_doc_free);
        if (!node.extras.empty()) {
            doc.reset(yyjson_read(node.extras.data(), node.extras.size(), 0));
            if (yyjson_obj_size(yyjson_doc_get_root(doc.get())) != 1)
                return false;
        }
        if (door) {
            auto* metal = yyjson_obj_get(yyjson_doc_get_root(doc.get()), "metal");
            return *index < kMaxDoors && (!doc || yyjson_is_bool(metal)) &&
                   put(doors, Door{center, *size, yyjson_get_bool(metal)});
        }
        Ladder ladder{center, *size};
        if (doc) {
            auto* axis = yyjson_obj_get(yyjson_doc_get_root(doc.get()), "outward");
            if (!yyjson_is_str(axis))
                return false;
            const std::string_view facing{yyjson_get_str(axis), yyjson_get_len(axis)};
            if (facing == "+x")
                ladder.outward = {1, 0, 0};
            else if (facing == "-x")
                ladder.outward = {-1, 0, 0};
            else if (facing == "-z")
                ladder.outward = {0, 0, -1};
            else if (facing != "+z")
                return false;
        }
        return put(ladders, ladder);
    }
};

constexpr std::size_t max_barriers = 16;
constexpr std::size_t max_windows = ZombieEconomy{}.boards.size();

constexpr std::array<std::string_view, 5> perk_names{"perk_hull", "perk_ratchet", "perk_relay",
                                                     "perk_pulse", "perk_hush"};

struct ZombieMarkers {
    std::vector<std::optional<WallGun>> guns;
    std::vector<std::optional<ZombieBarrier>> barriers;
    std::vector<std::optional<ZombieWindow>> windows;
    std::vector<std::optional<ZombieSpawn>> spawns;
    std::vector<std::optional<glm::vec3>> crates;
    std::vector<std::optional<ZombieZone>> traps;
    std::vector<std::optional<glm::vec3>> levers;

    bool machine(MapMarkers& map, const eng::GltfNode& node) {
        const std::string_view name = node.name;
        const glm::vec3 position{node.transform[3]};
        if (!in_pose_range(position))
            return false;
        if (name == "exfil") {
            const auto size = box_size(node.transform);
            if (map.exfil || !size || !node.extras.empty())
                return false;
            map.exfil = ZombieZone{position, *size};
            return true;
        }
        if (name == "beacon") {
            if (map.beacon || !node.extras.empty())
                return false;
            map.beacon = position;
            return true;
        }
        if (name == "power" || name == "bench") {
            auto& control = name == "power" ? map.power : map.bench;
            if (control)
                return false;
            control = position;
            return true;
        }
        constexpr std::string_view prefix = "randomcrate_";
        if (name.starts_with(prefix)) {
            const auto slot = index_of(name.substr(prefix.size()));
            if (!slot || *slot >= 16)
                return false;
            if (*slot >= crates.size()) {
                crates.resize(*slot + 1);
                map.crate_rooms.resize(*slot + 1);
            }
            if (crates[*slot])
                return false;
            crates[*slot] = position;
            if (!node.extras.empty()) {
                const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
                    yyjson_read(node.extras.data(), node.extras.size(), 0), yyjson_doc_free);
                auto* fields = yyjson_doc_get_root(doc.get());
                auto* label = yyjson_obj_get(fields, "room");
                if (yyjson_obj_size(fields) != 1 || !yyjson_is_str(label))
                    return false;
                const std::string_view room{yyjson_get_str(label), yyjson_get_len(label)};
                if (room.empty() || room.size() > 20 ||
                    std::any_of(room.begin(), room.end(),
                                [](char c) { return c < ' ' || c > '~'; }))
                    return false;
                map.crate_rooms[*slot] = room;
            }
            return true;
        }
        for (std::size_t i = 0; i < perk_names.size(); ++i) {
            if (name != perk_names[i])
                continue;
            const auto perk = static_cast<ZombiePerk>(i);
            if (std::any_of(map.perk_machines.begin(), map.perk_machines.end(),
                            [perk](const auto& machine) { return machine.perk == perk; }))
                return false;
            map.perk_machines.push_back({position, perk});
            return true;
        }
        return false;
    }

    bool add(const eng::GltfNode& node) {
        const std::string_view name = node.name;
        const glm::vec3 position{node.transform[3]};
        const auto split = name.rfind('_');
        const auto kind = name.substr(0, split);
        const auto slot = index_of(name.substr(split + 1));
        if (!slot || !in_pose_range(position))
            return false;
        const auto put = [&](auto& slots, auto value, std::size_t limit) {
            if (*slot >= limit)
                return false;
            if (slots.size() <= *slot)
                slots.resize(*slot + 1);
            if (slots[*slot])
                return false;
            slots[*slot] = value;
            return true;
        };

        if (kind == "trap") {
            const auto size = box_size(node.transform);
            return size && node.extras.empty() &&
                   put(traps, ZombieZone{position, *size}, kMaxZombieTraps);
        }
        if (kind == "lever")
            return node.extras.empty() && put(levers, position, kMaxZombieTraps);

        // Require exactly the documented fields, rejecting duplicate keys,
        // fractional values and missing properties rather than inferring prices.
        const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
            yyjson_read(node.extras.data(), node.extras.size(), 0), yyjson_doc_free);
        auto* metadata = yyjson_doc_get_root(doc.get());
        const auto fields = yyjson_obj_size(metadata);
        const auto number = [&](const char* key,
                                std::uint32_t limit) -> std::optional<std::uint32_t> {
            auto* value = yyjson_obj_get(metadata, key);
            if (!yyjson_is_uint(value) || yyjson_get_uint(value) > limit)
                return std::nullopt;
            return static_cast<std::uint32_t>(yyjson_get_uint(value));
        };
        const auto price = number("price", kMaxZombiePoints);
        if (kind == "barrier") {
            const auto size = box_size(node.transform);
            return fields == 1 && size && price && *price > 0 &&
                   put(barriers, ZombieBarrier{position, *size, *price}, max_barriers);
        }
        const auto area = number("area", max_barriers);
        if (kind == "zombie_spawn") {
            const auto window = number("window", max_windows - 1);
            return fields == 2 && area && window &&
                   put(spawns,
                       ZombieSpawn{position, static_cast<std::uint8_t>(*area),
                                   static_cast<std::uint8_t>(*window)},
                       64);
        }
        const glm::vec3 axis{-node.transform[2]};
        const float length = std::hypot(axis.x, axis.z);
        if (!std::isfinite(length) || length < 1e-6f || !std::isfinite(axis.y))
            return false;
        const glm::vec3 inward{axis.x / length, 0, axis.z / length};
        if (kind == "window")
            return fields == 1 && area && in_pose_range(position + 1.25f * inward) &&
                   put(windows, ZombieWindow{position, inward, static_cast<std::uint8_t>(*area)},
                       max_windows);

        constexpr std::string_view prefix = "wallgun_";
        if (!kind.starts_with(prefix))
            return false;
        const auto weapon = kind.substr(prefix.size());
        const auto ammo = number("ammo_price", kMaxZombiePoints);
        for (std::size_t i = 0; i < kWeaponNames.size(); ++i) {
            if (weapon == kWeaponNames[i] && i != kKnifeSlot)
                return fields == 2 && price && ammo && *ammo > 0 && *ammo < *price &&
                       put(guns,
                           WallGun{position, static_cast<std::uint8_t>(i), *price, *ammo, inward},
                           32);
        }
        return false;
    }
};

// Also check hand-built maps which never pass through the glTF parser.
std::optional<std::string> trap_or_escape_error(const MapMarkers& map) {
    if (map.traps.size() > kMaxZombieTraps)
        return "too many trap markers";
    if (!map.traps.empty() && !map.power)
        return "missing power for trap";
    if (map.beacon && !map.exfil)
        return "missing exfil for beacon";
    if (map.exfil && !map.beacon)
        return "missing beacon for exfil";
    return std::nullopt;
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
        if (names.prefix == lift_names.prefix) {
            const auto size = box_size(start->transform);
            if (!size || !start->extras.empty() || !end->extras.empty() || to.x != from.x ||
                to.z != from.z || to.y <= from.y || !in_pose_range(to + 0.5f * *size)) {
                error = "invalid lift platform or upper stop: " + end->name;
                return false;
            }
            traversal.lifts.push_back({from, *size, to});
            continue;
        }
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
    std::vector<std::optional<glm::vec3>> gates;
    std::vector<Route> pads;
    std::vector<Route> teleporters;
    std::vector<Route> lifts;
    TraversalBoxes boxes;
    std::array<std::optional<PickupSpawn>, kMaxPickups> pickups{};
    std::size_t pickup_count = 0;
    std::vector<std::optional<Breakable>> pieces;
    ZombieMarkers zombies;
    bool has_kill_height = false;
    for (const auto& node : nodes) {
        const std::string_view name = node.name;
        const bool is_kill_height = name == "kill_height";
        constexpr std::string_view gate_prefix = "surf_gate_";
        const bool gate = name.starts_with(gate_prefix);
        const bool pad = name.starts_with(pad_names.prefix);
        const bool teleport = name.starts_with(teleport_names.prefix);
        const bool lift = name.starts_with(lift_names.prefix);
        const bool door = name.starts_with("door_");
        const bool ladder = name.starts_with("ladder_");
        // Arena04 has permanent frame meshes named door_north_a, etc.
        if (door && node.mesh != -1 && !index_of(name.substr(5)))
            continue;
        const bool piece = breakable_marker(name);
        const bool machine = name == "power" || name == "bench" || name == "beacon" ||
                             name == "exfil" || name.starts_with("perk_") ||
                             name.starts_with("randomcrate_");
        const bool zombie = machine || name.starts_with("wallgun_") ||
                            name.starts_with("barrier_") || name.starts_with("window_") ||
                            name.starts_with("trap_") || name.starts_with("lever_") ||
                            name.starts_with("zombie_spawn_");
        if (piece && node.mesh != -1 && !numbered_breakable(name))
            continue;
        if (!name.starts_with("spawn_") && !name.starts_with("flag_") &&
            !name.starts_with("point_") && !name.starts_with("site_") &&
            !name.starts_with("pickup_") && !name.starts_with("hill_") && !pad && !teleport &&
            !lift && !door && !ladder && !piece && !is_kill_height && !zombie && !gate) {
            continue;
        }
        const glm::vec3 position{node.transform[3]};
        if (node.mesh != -1 || !std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z)) {
            error = "expected an empty marker with a finite position: " + node.name;
            return std::nullopt;
        }

        if (zombie) {
            if (!(machine ? zombies.machine(markers, node) : zombies.add(node))) {
                error = "invalid or duplicate Zombies marker: " + node.name;
                return std::nullopt;
            }
        } else if (door || ladder) {
            if (!boxes.add(node, nodes.size())) {
                error = "invalid or duplicate traversal box: " + node.name;
                return std::nullopt;
            }
        } else if (piece) {
            const auto index = index_of(name.substr(6));
            if (!index || *index >= kMaxBreakables) {
                error = "invalid breakable index (expected 0-63): " + node.name;
                return std::nullopt;
            }
            const auto size = box_size(node.transform);
            if (!size) {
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
            pieces[*index] = Breakable{kind, position, *size};
        } else if (is_kill_height) {
            if (has_kill_height) {
                error = "duplicate marker: " + node.name;
                return std::nullopt;
            }
            has_kill_height = true;
            markers.objectives.kill_height = position.y;
        } else if (pad || teleport || lift) {
            const auto& names = pad ? pad_names : teleport ? teleport_names : lift_names;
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
            auto& routes = pad ? pads : teleport ? teleporters : lifts;
            if (routes.size() <= *index) {
                routes.resize(*index + 1);
            }
            auto& slot = start ? routes[*index].start : routes[*index].end;
            if (slot) {
                error = "duplicate marker: " + node.name;
                return std::nullopt;
            }
            slot = &node;
        } else if (name.starts_with("spawn_") || name.starts_with("hill_") || gate) {
            const bool hill = name.starts_with("hill_");
            auto& positions = gate ? gates : (hill ? hills : spawns);
            const auto index = index_of(name.substr(gate ? gate_prefix.size() : (hill ? 5u : 6u)));
            if (!index || *index >= nodes.size() || (hill && *index >= kMaxHills) ||
                (gate && *index >= kMaxSurfGates)) {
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
        !collect(gates, markers.surf_gates, "missing surf_gate_") ||
        !collect(hills, markers.objectives.hills, "missing hill_") ||
        !collect(pieces, markers.breakables, "missing breakable slot ") ||
        !collect(zombies.crates, markers.random_crates, "missing randomcrate_") ||
        !collect(zombies.guns, markers.wallguns, "missing wallgun slot ") ||
        !collect(zombies.barriers, markers.barriers, "missing barrier_") ||
        !collect(zombies.windows, markers.windows, "missing window_") ||
        !collect(zombies.spawns, markers.zombie_spawns, "missing zombie_spawn_") ||
        !collect(boxes.doors, markers.traversal.doors, "missing door_") ||
        !collect(boxes.ladders, markers.traversal.ladders, "missing ladder_") ||
        !collect_routes(lifts, lift_names, markers.traversal, error) ||
        !collect_routes(pads, pad_names, markers.traversal, error) ||
        !collect_routes(teleporters, teleport_names, markers.traversal, error)) {
        return std::nullopt;
    }
    // Measure to the near face of the closed leaf so wide doors cannot
    // put the Use action inside a site's interaction area.
    for (std::size_t i = 0; i < markers.traversal.doors.size(); ++i) {
        const auto& door = markers.traversal.doors[i];
        const auto half = door.size * 0.5f;
        for (std::size_t j = 0; j < sites.size(); ++j) {
            if (!markers.sites_present[j])
                continue;
            const auto site = markers.sites[j];
            if (glm::distance(site, glm::clamp(site, door.center - half, door.center + half)) <
                4.0f) {
                error = "door_" + std::to_string(i) + " must be at least 4 m from " +
                        std::string{sites[j]};
                return std::nullopt;
            }
        }
    }
    for (std::size_t i = 0; i < pickup_count; ++i) {
        if (!pickups[i]) {
            error = "missing pickup slot " + std::to_string(i);
            return std::nullopt;
        }
        markers.pickups.push_back(*pickups[i]);
    }
    if ((markers.bench || !markers.perk_machines.empty()) && !markers.power) {
        error = "missing power for perk machine or bench";
        return std::nullopt;
    }
    if (markers.random_crates.size() == 1) {
        error = "moving crate needs at least two positions";
        return std::nullopt;
    }
    const auto count = std::max(zombies.traps.size(), zombies.levers.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (i >= zombies.traps.size() || !zombies.traps[i]) {
            error = "missing trap_" + std::to_string(i);
            return std::nullopt;
        }
        if (i >= zombies.levers.size() || !zombies.levers[i]) {
            error = "missing lever_" + std::to_string(i);
            return std::nullopt;
        }
        const auto& zone = *zombies.traps[i];
        markers.traps.push_back({zone.center, zone.size, *zombies.levers[i]});
    }
    if (const auto issue = trap_or_escape_error(markers)) {
        error = *issue;
        return std::nullopt;
    }
    for (const auto& window : markers.windows) {
        if (window.area > markers.barriers.size()) {
            error = "Zombies window references a missing barrier";
            return std::nullopt;
        }
    }
    for (const auto& spawn : markers.zombie_spawns) {
        if (spawn.window >= markers.windows.size() ||
            spawn.area != markers.windows[spawn.window].area) {
            error = "Zombies spawn needs a window in its own area";
            return std::nullopt;
        }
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
        case MatchMode::Zombies:
            if (const auto issue = trap_or_escape_error(markers))
                return issue;
            if (markers.windows.empty())
                append("window_0");
            if (std::none_of(markers.zombie_spawns.begin(), markers.zombie_spawns.end(),
                             [](const ZombieSpawn& spawn) { return spawn.area == 0; }))
                append("zombie_spawn in starting area");
            break;
        case MatchMode::Infected:
        case MatchMode::Oitc:
        case MatchMode::Duel:
        case MatchMode::Survival:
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
