#include "game/shared/box_map.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/assets/surface.h"
#include "game/shared/nav.h"
#include "game/shared/objectives.h"

namespace game {
namespace {

glm::quat orientation(const MapBox& box) {
    const glm::vec3 r = glm::radians(box.rotation);
    return glm::normalize(glm::angleAxis(r.y, glm::vec3{0, 1, 0}) *
                          glm::angleAxis(r.x, glm::vec3{1, 0, 0}) *
                          glm::angleAxis(r.z, glm::vec3{0, 0, 1}));
}

struct BoxFinish {
    eng::Surface surface;
    eng::Surface tread = eng::Surface::Default;
};

BoxFinish box_finish(const MapBox& box) {
    // Match the shipped palette. Decks have wood footsteps but retain the
    // legacy structural penetration cost. Ramps, pillars and signs are metal.
    if (box.material == "mat_platform")
        return {eng::Surface::Default, eng::Surface::Wood};
    if (box.material == "mat_floor" || box.material == "mat_wall")
        return {eng::Surface::Default};
    return {eng::Surface::Metal};
}

bool valid_label(std::string_view name) {
    return name.size() <= kBoxNameBytes && name.find_first_not_of(' ') != name.npos &&
           std::none_of(name.begin(), name.end(),
                        [](char c) { return static_cast<unsigned char>(c) < 32 || c == 127; });
}

bool marker_name(std::string_view name) {
    // parse_map_markers skips unrelated glTF nodes. Our explicit marker list
    // must not silently accept a typo, even for an optional marker.
    for (const auto prefix :
         {"spawn_", "flag_", "site_", "point_", "hill_", "pickup_", "jumppad_", "teleport_"}) {
        if (name.starts_with(prefix))
            return true;
    }
    return breakable_marker(name);
}

bool finite(glm::vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Support of a transformed box along each axis. Includes the extremities of
// a rotated box, which checking the centre plus half the size would miss.
glm::vec3 extent(const glm::mat4& transform, glm::vec3 half) {
    return glm::abs(glm::vec3{transform[0]}) * half.x + glm::abs(glm::vec3{transform[1]}) * half.y +
           glm::abs(glm::vec3{transform[2]}) * half.z;
}

std::string location(glm::vec3 p) {
    return std::format(" at x={:.2f}, z={:.2f}", p.x, p.z);
}

// A one-metre doorway centred between two samples loses both to the nav
// grid's clearance band. Let the centre shift by half a cell sideways, but
// check the whole step for a thin wall between samples.
bool blocked(std::span<const glm::mat4> inverses, glm::vec3 from, glm::vec3 step) {
    constexpr NavParams params;
    constexpr float lateral = params.agent_radius - params.cell_size * 0.5f;
    const glm::vec3 half{step.x == 0 ? lateral : params.cell_size * 0.5f, 0.3f,
                         step.z == 0 ? lateral : params.cell_size * 0.5f};
    const glm::vec4 center{from + 0.5f * step + glm::vec3{0, 0.8f, 0}, 1};
    for (const auto& inverse : inverses) {
        const glm::vec3 local{inverse * center};
        if (glm::all(glm::lessThanEqual(glm::abs(local), glm::vec3{0.5f} + extent(inverse, half))))
            return true;
    }
    return false;
}

// The nav grid has an empty margin, so no walkable cell ever lies on its
// literal border. Flood from all starts and traversal landings together.
// Unlike a bot, a player can also mantle low cover and drop off ledges.
// Only a step into a cell with no surface below it is an escape.
std::optional<glm::vec3> open_edge(const NavGrid& grid, const BoxMap& map) {
    std::vector<glm::mat4> inverses;
    for (const auto& box : map.boxes)
        inverses.push_back(glm::inverse(box_transform(box)));
    std::vector<bool> seen(grid.slot_count());
    std::vector<NavCell> pending;
    const auto visit = [&](NavCell cell) {
        if (!seen[grid.index_of(cell)]) {
            seen[grid.index_of(cell)] = true;
            pending.push_back(cell);
        }
    };
    for (const auto& marker : map.markers) {
        if (marker.name.starts_with("spawn_") || marker.name.ends_with("_out") ||
            marker.name.ends_with("_target")) {
            const auto start = grid.cell_of(marker.position);
            if (start && grid.walkable(*start))
                visit(*start);
        }
    }

    constexpr glm::ivec2 directions[] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    while (!pending.empty()) {
        const auto cell = pending.back();
        pending.pop_back();
        const auto from = grid.center_of(cell);
        for (const auto d : directions) {
            // Layers are local to each column. Ignore overhead decks and
            // land on the highest floor we can reach by mantling or dropping.
            NavCell next{cell.x + d.x, cell.y + d.y};
            constexpr float mantle = 1.3f;
            while (grid.has_floor(next) && grid.floor_height(next) > from.y + mantle)
                ++next.layer;
            const bool floor = grid.has_floor(next);
            if (floor && seen[grid.index_of(next)])
                continue;
            if (!grid.walkable(next) || !grid.walkable(cell)) {
                const glm::vec3 step = glm::vec3{d.x, 0, d.y} * grid.cell_size();
                auto raised = from;
                if (floor)
                    raised.y = std::max(from.y, grid.floor_height(next));
                if (blocked(inverses, raised, step))
                    continue;
                if (!floor)
                    return from + 0.5f * step;
            }
            visit(next);
        }
    }
    return std::nullopt;
}

void check_routes(const BoxMap& map, const MapMarkers& markers, std::vector<std::string>& errors) {
    auto grid = build_nav_grid(box_meshes(map));
    add_traversal_links(grid, markers.traversal);
    // The map must remain enclosed with all cover gone and the objectives
    // must be reachable at match start with every piece intact.
    if (const auto gap = open_edge(grid, map))
        errors.push_back("Map is not enclosed. Open edge" + location(*gap));
    grid.block_breakables(markers.breakables, 0);
    // M58 has already flood-filled each connected walking region. Join
    // regions only in the direction of an actual pad or teleporter.
    using Region = std::uint32_t;
    std::vector<std::pair<Region, Region>> links;
    if (grid.has_links()) {
        for (const auto index : grid.walkable_cells()) {
            const auto cell = grid.cell_at_index(index);
            if (const auto* link = grid.link_from(cell)) {
                const auto edge = std::pair{grid.region(cell), grid.region(link->destination)};
                if (std::find(links.begin(), links.end(), edge) == links.end())
                    links.push_back(edge);
            }
        }
    }
    const auto region = [&](glm::vec3 position) -> Region {
        const auto cell = grid.cell_of(position);
        if (!cell || !grid.walkable(*cell) ||
            std::abs(position.y - grid.floor_height(*cell)) > NavParams{}.step_height)
            return 0;
        return grid.region(*cell);
    };
    const auto start = region(markers.spawns.front());
    const auto flood = [&](bool reverse) {
        std::vector<bool> reached(grid.walkable_count() + 1);
        std::vector<Region> pending{start};
        reached[start] = true;
        while (!pending.empty()) {
            const auto current = pending.back();
            pending.pop_back();
            for (auto [a, b] : links) {
                if (reverse)
                    std::swap(a, b);
                if (a == current && !reached[b]) {
                    reached[b] = true;
                    pending.push_back(b);
                }
            }
        }
        return reached;
    };
    const auto outward = flood(false);
    const auto back = flood(true);
    for (const auto& marker : map.markers) {
        if (breakable_marker(marker.name))
            continue;
        const Region r = region(marker.position);
        if (!r || !outward[r] || (marker.name.starts_with("spawn_") && !back[r]))
            errors.push_back("Unreachable " + marker.name + location(marker.position));
    }
}

}  // namespace

glm::mat4 box_transform(const MapBox& box) {
    return glm::scale(glm::translate(glm::mat4{1}, box.center) * glm::mat4_cast(orientation(box)),
                      box.size);
}

void add_box_collision(eng::PhysicsWorld& world, const BoxMap& map) {
    for (const auto& box : map.boxes) {
        const auto finish = box_finish(box);
        world.add_static_box(box.center, box.size * 0.5f, orientation(box),
                             static_cast<std::uint32_t>(finish.surface),
                             static_cast<std::uint32_t>(finish.tread));
    }
    world.optimize();
}

MapMeshes box_meshes(const BoxMap& map) {
    MapMeshes meshes;
    meshes.reserve(map.boxes.size());
    for (const auto& box : map.boxes) {
        const auto finish = box_finish(box);
        meshes.push_back(
            {eng::MeshData::unit_cube(), box_transform(box), finish.surface, false, finish.tread});
    }
    return meshes;
}

std::vector<eng::GltfNode> box_marker_nodes(const BoxMap& map) {
    std::vector<eng::GltfNode> nodes;
    nodes.reserve(map.markers.size());
    for (const auto& marker : map.markers) {
        auto& node = nodes.emplace_back();
        node.name = marker.name;
        node.translation = marker.position;
        node.rotation = glm::angleAxis(glm::radians(-marker.yaw), glm::vec3{0, 1, 0});
        if (breakable_marker(marker.name))
            node.scale = marker.size;
        node.transform = glm::scale(
            glm::translate(glm::mat4{1}, node.translation) * glm::mat4_cast(node.rotation),
            node.scale);
    }
    return nodes;
}

std::vector<std::string> validate_box_map(const BoxMap& map, MapMarkers* markers) {
    std::vector<std::string> errors;
    if (!valid_label(map.name))
        errors.emplace_back("Enter a map name (1-48 bytes)");
    if (!valid_label(map.author))
        errors.emplace_back("Enter an author (1-48 bytes)");
    if (map.modes.empty())
        errors.emplace_back("Choose at least one mode");
    for (const auto mode : map.modes) {
        if (match_mode_name(mode) == "unknown" ||
            std::count(map.modes.begin(), map.modes.end(), mode) > 1) {
            errors.emplace_back("Unknown or duplicate mode");
            break;
        }
    }
    if (map.boxes.empty() || map.boxes.size() > kMaxBoxes)
        errors.emplace_back("A map needs 1-400 boxes");
    if (map.markers.size() > kMaxBoxMarkers)
        errors.emplace_back("At most 128 markers");
    if (map.boxes.size() > kMaxBoxes || map.markers.size() > kMaxBoxMarkers)
        return errors;

    // Remote poses use signed Q8.8. Allow off-centre arenas within that
    // range, bounded by the complete rotated footprint, before rasterizing.
    glm::vec3 low{128};
    glm::vec3 high{-128};
    const auto include = [&](glm::vec3 p, glm::vec3 half, const std::string& name) {
        if (!finite(p) || !finite(half) ||
            glm::any(glm::greaterThan(glm::abs(p) + half, glm::vec3{127.99f}))) {
            errors.push_back("Outside world coordinates: " + name);
            return;
        }
        low = glm::min(low, p - half);
        high = glm::max(high, p + half);
    };
    for (const auto& box : map.boxes) {
        if (!valid_label(box.name))
            errors.emplace_back("Enter a box name (1-48 bytes)");
        if (numbered_breakable(box.name))
            errors.push_back("Breakable name reserved for a marker: " + box.name);
        if (!valid_box_material(box.material))
            errors.push_back("Unknown material on " + box.name);
        if (!finite(box.rotation) || !finite(box.size) ||
            glm::any(glm::lessThan(box.size, glm::vec3{0.001f}))) {
            errors.push_back("Invalid size or rotation on " + box.name);
            continue;
        }
        include(box.center, extent(box_transform(box), glm::vec3{0.5f}), box.name);
    }
    for (const auto& marker : map.markers) {
        if (!valid_label(marker.name) || !marker_name(marker.name) || !std::isfinite(marker.yaw))
            errors.push_back("Invalid marker: " + marker.name);
        const bool piece = breakable_marker(marker.name);
        if (piece && marker.yaw != 0.0f)
            errors.push_back("Breakable must have zero yaw: " + marker.name);
        include(marker.position, piece ? 0.5f * marker.size : glm::vec3{0}, marker.name);
    }
    if (high.x - low.x > 200.0001f || high.z - low.z > 200.0001f)
        errors.emplace_back("Map footprint exceeds 200 x 200 m");
    if (!errors.empty())
        return errors;

    const auto bytes = write_box_map(map).size();
    if (bytes == 0)
        errors.emplace_back("Invalid map text");
    if (bytes > kBoxMapBytes)
        errors.emplace_back("Map exceeds 64 KB");
    std::string error;
    auto parsed = parse_map_markers(box_marker_nodes(map), error);
    if (!parsed) {
        errors.push_back(error);
        return errors;
    }
    for (const auto mode : map.modes) {
        if (auto missing = marker_error(*parsed, mode))
            errors.push_back(std::string(match_mode_name(mode)) + ": " + *missing);
    }
    if (errors.empty())
        check_routes(map, *parsed, errors);
    if (errors.empty() && markers)
        *markers = std::move(*parsed);
    return errors;
}

}  // namespace game
