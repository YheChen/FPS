#include "game/shared/nav.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>

#include "engine/core/log.h"
#include "game/shared/breakables.h"
#include "game/shared/player_movement.h"
#include "game/shared/rng.h"
#include "game/shared/traversal.h"

namespace game {

namespace {

constexpr float kSqrt2 = 1.41421356f;
constexpr float kInfinity = std::numeric_limits<float>::infinity();
// Above this the grid is refused. 2048 x 2048 cells at half a metre is a
// kilometre square, which no arena here is anywhere near; it is a guard
// against a mesh with one stray vertex far from the rest turning startup
// into a minute of rasterizing nothing.
constexpr std::int64_t kMaxCells = 1 << 22;

struct Triangle {
    glm::vec3 a;
    glm::vec3 b;
    glm::vec3 c;
    glm::vec3 min;
    glm::vec3 max;
    std::size_t piece = 0;
    bool player_clip = false;
    glm::vec3 normal;  // unit, or zero for a degenerate triangle
};

std::vector<Triangle> world_triangles(std::span<const MapMesh> meshes) {
    std::vector<Triangle> triangles;
    for (std::size_t id = 0; id < meshes.size(); ++id) {
        const auto& piece = meshes[id];
        const auto& mesh = piece.mesh;
        const auto& transform = piece.transform;
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            Triangle t;
            t.piece = id;
            t.player_clip = piece.player_clip;
            t.a = glm::vec3{transform * glm::vec4{mesh.vertices[mesh.indices[i]].position, 1.0f}};
            t.b =
                glm::vec3{transform * glm::vec4{mesh.vertices[mesh.indices[i + 1]].position, 1.0f}};
            t.c =
                glm::vec3{transform * glm::vec4{mesh.vertices[mesh.indices[i + 2]].position, 1.0f}};
            t.min = glm::min(t.a, glm::min(t.b, t.c));
            t.max = glm::max(t.a, glm::max(t.b, t.c));
            const glm::vec3 cross = glm::cross(t.b - t.a, t.c - t.a);
            const float length = glm::length(cross);
            t.normal = length > 1e-8f ? cross / length : glm::vec3{0.0f};
            triangles.push_back(t);
        }
    }
    return triangles;
}

// Whether (x, z) lies inside the triangle's projection onto the ground
// plane, edges included. Inclusive so a cell centre exactly on the seam
// between two floor triangles belongs to both -- they agree on the height
// there, and a seam of missing floor across the middle of every box would
// otherwise cut the arena in two.
bool contains_xz(const Triangle& t, float x, float z) {
    const auto edge = [](const glm::vec3& p, const glm::vec3& q, float px, float pz) {
        return (q.x - p.x) * (pz - p.z) - (q.z - p.z) * (px - p.x);
    };
    const float e0 = edge(t.a, t.b, x, z);
    const float e1 = edge(t.b, t.c, x, z);
    const float e2 = edge(t.c, t.a, x, z);
    constexpr float kTolerance = 1e-5f;
    const bool all_non_negative = e0 >= -kTolerance && e1 >= -kTolerance && e2 >= -kTolerance;
    const bool all_non_positive = e0 <= kTolerance && e1 <= kTolerance && e2 <= kTolerance;
    return all_non_negative || all_non_positive;
}

// Height of the triangle's plane at (x, z). Only called for triangles whose
// normal has a real vertical component.
float height_at(const Triangle& t, float x, float z) {
    return t.a.y - (t.normal.x * (x - t.a.x) + t.normal.z * (z - t.a.z)) / t.normal.y;
}

void cell_range(float lo, float hi, float origin, float cell, int limit, int& first, int& last) {
    const auto index = [&](float x) {
        return static_cast<int>(
            std::clamp((x - origin) / cell, 0.0f, static_cast<float>(limit - 1)));
    };
    first = index(lo);
    last = index(hi);
}

float horizontal_distance(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

}  // namespace

bool triangle_intersects_box(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                             const glm::vec3& box_center, const glm::vec3& box_half_extents) {
    // Akenine-Moller: thirteen separating axes. The triangle is moved into
    // the box's frame first so the box is centred on the origin.
    const glm::vec3 v0 = a - box_center;
    const glm::vec3 v1 = b - box_center;
    const glm::vec3 v2 = c - box_center;
    const glm::vec3& h = box_half_extents;

    const auto separated_on = [&](const glm::vec3& axis) {
        const float p0 = glm::dot(v0, axis);
        const float p1 = glm::dot(v1, axis);
        const float p2 = glm::dot(v2, axis);
        const float radius =
            h.x * std::abs(axis.x) + h.y * std::abs(axis.y) + h.z * std::abs(axis.z);
        return std::max({p0, p1, p2}) < -radius || std::min({p0, p1, p2}) > radius;
    };

    // The box's own axes: a plain bounds overlap.
    if (std::max({v0.x, v1.x, v2.x}) < -h.x || std::min({v0.x, v1.x, v2.x}) > h.x ||
        std::max({v0.y, v1.y, v2.y}) < -h.y || std::min({v0.y, v1.y, v2.y}) > h.y ||
        std::max({v0.z, v1.z, v2.z}) < -h.z || std::min({v0.z, v1.z, v2.z}) > h.z) {
        return false;
    }

    // Nine cross products of triangle edges with box axes.
    const glm::vec3 edges[3] = {v1 - v0, v2 - v1, v0 - v2};
    const glm::vec3 box_axes[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    for (const glm::vec3& edge : edges) {
        for (const glm::vec3& box_axis : box_axes) {
            const glm::vec3 axis = glm::cross(edge, box_axis);
            if (glm::dot(axis, axis) < 1e-12f) {
                continue;  // edge parallel to this box axis: no information
            }
            if (separated_on(axis)) {
                return false;
            }
        }
    }

    // The triangle's own plane.
    return !separated_on(glm::cross(edges[0], edges[1]));
}

std::size_t NavGrid::storage_bytes() const {
    const auto bytes = [](const auto& v) { return v.capacity() * sizeof(v.front()); };
    std::size_t memory = sizeof(*this) + bytes(offsets_) + bytes(columns_) + bytes(floor_) +
                         bytes(walkable_) + bytes(permanent_walkable_) + bytes(region_) +
                         bytes(walkable_cells_) + bytes(region_cells_) + bytes(traversal_.pads) +
                         bytes(traversal_.teleporters) + bytes(links_) + bytes(trigger_) +
                         bytes(link_lower_bound_) + bytes(traversal_.doors) + bytes(doors_) +
                         bytes(traversal_.ladders) + bytes(traversal_.lifts);
    for (const auto& cells : region_cells_)
        memory += bytes(cells);
    return memory;
}

std::optional<NavCell> NavGrid::cell_of(const glm::vec3& position) const {
    if (empty())
        return std::nullopt;
    const float x = std::floor((position.x - origin_.x) / params_.cell_size);
    const float z = std::floor((position.z - origin_.y) / params_.cell_size);
    if (!(x >= 0 && z >= 0 && x < static_cast<float>(width_) && z < static_cast<float>(depth_)))
        return std::nullopt;
    NavCell cell{static_cast<int>(x), static_cast<int>(z)};
    const auto layers = layer_count(cell.x, cell.y);
    // The centre of a sloping cell can lie a fraction above the feet.
    while (cell.layer + 1 < layers && floor_height(cell) > position.y + params_.step_height)
        ++cell.layer;
    return cell;
}

glm::vec3 NavGrid::center_of(NavCell cell) const {
    return {origin_.x + (static_cast<float>(cell.x) + 0.5f) * params_.cell_size,
            floor_[index_of(cell)],
            origin_.y + (static_cast<float>(cell.y) + 0.5f) * params_.cell_size};
}

bool NavGrid::can_step(NavCell from, NavCell to) const {
    if (!walkable(from) || !walkable(to))
        return false;
    if (const auto* link = link_from(from); link && link->kind == NavLinkKind::Trigger)
        return false;
    const int dx = to.x - from.x;
    const int dz = to.y - from.y;
    if ((dx == 0 && dz == 0) || std::abs(dx) > 1 || std::abs(dz) > 1 ||
        std::abs(floor_height(to) - floor_height(from)) > params_.step_height)
        return false;
    // Each side of a diagonal must support the agent on this level too.
    return dx == 0 || dz == 0 ||
           (neighbour(from, {dx, 0}).has_value() && neighbour(from, {0, dz}).has_value());
}

std::optional<NavCell> NavGrid::neighbour(NavCell from, glm::ivec2 offset) const {
    NavCell next{from.x + offset.x, from.y + offset.y};
    const auto layers = layer_count(next.x, next.y);
    for (; next.layer < layers; ++next.layer) {
        if (can_step(from, next))
            return next;
    }
    return std::nullopt;
}

NavGrid build_nav_grid(std::span<const MapMesh> meshes, const NavParams& params) {
    NavGrid grid;
    grid.params_ = params;

    const std::vector<Triangle> triangles = world_triangles(meshes);
    if (triangles.empty() || params.cell_size <= 0.0f || params.step_height < 0.0f ||
        params.agent_height <= params.step_height || params.agent_radius < 0.0f) {
        return grid;
    }

    glm::vec3 min{kInfinity};
    glm::vec3 max{-kInfinity};
    for (const Triangle& t : triangles) {
        min = glm::min(min, t.min);
        max = glm::max(max, t.max);
    }
    // One cell of margin on every side, and the origin snapped to the cell
    // size so cell edges fall on the same world coordinates whatever the
    // geometry's exact extent is.
    const float cell = params.cell_size;
    grid.origin_ = {std::floor(min.x / cell) * cell - cell, std::floor(min.z / cell) * cell - cell};
    const std::int64_t width =
        static_cast<std::int64_t>(std::ceil((max.x - grid.origin_.x) / cell)) + 1;
    const std::int64_t depth =
        static_cast<std::int64_t>(std::ceil((max.z - grid.origin_.y) / cell)) + 1;
    if (width <= 0 || depth <= 0 || width > kMaxCells / depth) {
        eng::log::warn("Nav grid: geometry spans {}x{} cells of {} m; refusing to build it", width,
                       depth, cell);
        return NavGrid{};
    }
    grid.width_ = static_cast<int>(width);
    grid.depth_ = static_cast<int>(depth);
    const std::size_t count = static_cast<std::size_t>(width * depth);
    // Pass one: sample each column through all upward and downward faces.
    // Pair tops with undersides from the same piece. Testing triangle
    // intersections alone would leave a phantom floor inside a tall solid.
    struct Hit {
        std::size_t piece;
        float height;
        float bottom;
        bool underside;
        bool support;
    };
    std::vector<std::vector<Hit>> hits(count);
    std::size_t hit_count = 0;
    const float min_normal_y = std::cos(glm::radians(params.max_slope_degrees));
    for (const Triangle& t : triangles) {
        if (std::abs(t.normal.y) < 1e-6f) {
            continue;
        }
        int x0 = 0;
        int x1 = 0;
        int z0 = 0;
        int z1 = 0;
        cell_range(t.min.x, t.max.x, grid.origin_.x, cell, grid.width_, x0, x1);
        cell_range(t.min.z, t.max.z, grid.origin_.y, cell, grid.depth_, z0, z1);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                const float cx = grid.origin_.x + (static_cast<float>(x) + 0.5f) * cell;
                const float cz = grid.origin_.y + (static_cast<float>(z) + 0.5f) * cell;
                if (!contains_xz(t, cx, cz))
                    continue;
                if (++hit_count > static_cast<std::size_t>(4 * kMaxCells)) {
                    eng::log::warn("Nav grid: excessive vertical overlap");
                    return NavGrid{};
                }
                const float height = height_at(t, cx, cz);
                hits[static_cast<std::size_t>(z * grid.width_ + x)].push_back(
                    {t.piece, height, height, t.normal.y < 0.0f,
                     !t.player_clip && t.normal.y >= min_normal_y});
            }
        }
    }

    grid.floor_.reserve(count);
    grid.columns_.reserve(count);
    grid.offsets_.reserve(count + 1);
    for (std::size_t column = 0; column < count; ++column) {
        grid.offsets_.push_back(static_cast<std::uint32_t>(grid.floor_.size()));
        auto& faces = hits[column];
        // One piece can contain multiple separate slabs. A single unpaired
        // sheet is its own underside and can still be walked beneath.
        std::sort(faces.begin(), faces.end(), [](const Hit& a, const Hit& b) {
            return a.piece != b.piece ? a.piece < b.piece : a.height < b.height;
        });
        const Hit* underside = nullptr;
        for (auto& face : faces) {
            if (face.underside)
                underside = &face;
            else if (underside != nullptr && face.piece == underside->piece) {
                face.bottom = underside->height;
                underside = nullptr;  // a higher open walkway in this mesh has no such bottom
            }
        }
        std::sort(faces.begin(), faces.end(), [](const Hit& a, const Hit& b) {
            return a.height != b.height ? a.height > b.height : a.support > b.support;
        });
        float ceiling = kInfinity;
        const auto add_slot = [&](float height) {
            grid.floor_.push_back(height);
            grid.columns_.push_back(static_cast<std::uint32_t>(column));
        };
        for (const auto& face : faces) {
            if (face.support && face.height + params.agent_height <= ceiling)
                add_slot(face.height);
            ceiling = std::min(ceiling, face.bottom);
        }
        if (grid.floor_.size() == grid.offsets_.back())
            add_slot(-kInfinity);
    }
    grid.offsets_.push_back(static_cast<std::uint32_t>(grid.floor_.size()));
    hits.clear();
    grid.walkable_.assign(grid.slot_count(), 0);

    // Pass two: standing room. A cell with a floor is walkable unless some
    // triangle intersects the box an agent would occupy standing on it --
    // from step height up (anything lower is stepped over) to head height,
    // and the agent's radius to either side. The radius is what keeps routes
    // off walls: the cells within it of a wall face are not walkable, so a
    // path never asks the capsule to overlap one.
    const glm::vec3 half{params.agent_radius, 0.5f * (params.agent_height - params.step_height),
                         params.agent_radius};
    for (const Triangle& t : triangles) {
        int x0 = 0;
        int x1 = 0;
        int z0 = 0;
        int z1 = 0;
        cell_range(t.min.x - params.agent_radius, t.max.x + params.agent_radius, grid.origin_.x,
                   cell, grid.width_, x0, x1);
        cell_range(t.min.z - params.agent_radius, t.max.z + params.agent_radius, grid.origin_.y,
                   cell, grid.depth_, z0, z1);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                const auto column = static_cast<std::size_t>(z * grid.width_ + x);
                for (std::size_t index = grid.offsets_[column]; index < grid.offsets_[column + 1];
                     ++index) {
                    const float floor = grid.floor_[index];
                    if (floor == -kInfinity || grid.walkable_[index] == 2) {
                        continue;  // no floor, or already known to be blocked
                    }
                    // Cheap vertical reject first: the floor's own triangles sit
                    // below every box, and they are the ones covering every cell.
                    const float bottom = floor + params.step_height;
                    const float top = floor + params.agent_height;
                    if (t.max.y <= bottom || t.min.y >= top) {
                        continue;
                    }
                    const glm::vec3 center = grid.center_of({x, z});
                    const glm::vec3 box_center{center.x, 0.5f * (bottom + top), center.z};
                    if (triangle_intersects_box(t.a, t.b, t.c, box_center, half)) {
                        grid.walkable_[index] = 2;  // blocked, and no need to test it again
                    }
                }
            }
        }
    }
    for (std::size_t i = 0; i < grid.slot_count(); ++i) {
        const bool walkable = grid.floor_[i] != -kInfinity && grid.walkable_[i] != 2;
        grid.walkable_[i] = walkable ? 1 : 0;
    }
    grid.rebuild_regions();
    return grid;
}

void NavGrid::mark_box(glm::vec3 center, glm::vec3 size, std::span<std::uint8_t> cells,
                       std::uint8_t value) const {
    const glm::vec3 half =
        0.5f * size + glm::vec3{params_.agent_radius, 0.0f, params_.agent_radius};
    const glm::vec3 lo = center - half;
    const glm::vec3 hi = center + half;
    int x0, x1, z0, z1;
    cell_range(lo.x, hi.x, origin_.x, params_.cell_size, width_, x0, x1);
    cell_range(lo.z, hi.z, origin_.y, params_.cell_size, depth_, z0, z1);
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            const auto layers = layer_count(x, z);
            for (std::size_t layer = 0; layer < layers; ++layer) {
                const NavCell cell{x, z, layer};
                const auto p = center_of(cell);
                if (p.x >= lo.x && p.x <= hi.x && p.z >= lo.z && p.z <= hi.z &&
                    p.y + params_.agent_height > lo.y && p.y + params_.step_height < hi.y)
                    cells[index_of(cell)] = value;
            }
        }
    }
}

std::uint8_t NavGrid::closed_door(NavCell cell) const {
    if (doors_.empty() || !in_bounds(cell))
        return 0;
    const auto id = doors_[index_of(cell)];
    return id && !(open_doors_ & (std::uint32_t{1} << (id - 1))) ? id : 0;
}

void NavGrid::block_breakables(std::span<const Breakable> pieces, std::uint64_t broken,
                               std::span<const Breakable> closed_barriers) {
    if (walkable_.empty() ||
        (pieces.empty() && closed_barriers.empty() && permanent_walkable_.empty()))
        return;

    // Start with the permanent map each time. Overlapping clearance bands
    // stay blocked until every piece covering a cell has gone.
    if (permanent_walkable_.empty())
        permanent_walkable_ = walkable_;
    else
        walkable_ = permanent_walkable_;
    const auto block = [&](const Breakable& piece) {
        mark_box(piece.center, piece.size, walkable_, 0);
    };
    for (std::size_t i = 0; i < std::min(pieces.size(), kMaxBreakables); ++i) {
        if ((broken & (std::uint64_t{1} << i)) == 0)
            block(pieces[i]);
    }
    for (const auto& barrier : closed_barriers)
        block(barrier);
    rebuild_regions();
    rebuild_links();
}

// Flood fill over walking steps before adding directed traversal links.
// Opening one doorway can join regions far beyond the affected cells.
void NavGrid::rebuild_regions() {
    links_.clear();
    walkable_cells_.clear();
    for (std::size_t i = 0; i < walkable_.size(); ++i) {
        if (walkable_[i])
            walkable_cells_.push_back(i);
    }
    region_cells_.clear();
    region_.assign(walkable_.size(), 0);
    std::vector<std::size_t> frontier;
    constexpr glm::ivec2 kNeighbours[8] = {{1, 0}, {-1, 0}, {0, 1},  {0, -1},
                                           {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    for (const std::size_t seed : walkable_cells_) {
        if (region_[seed] != 0) {
            continue;
        }
        const auto region_id = static_cast<std::uint32_t>(region_cells_.size() + 1);
        region_cells_.emplace_back();
        region_[seed] = region_id;
        frontier.assign(1, seed);
        while (!frontier.empty()) {
            const std::size_t index = frontier.back();
            frontier.pop_back();
            const NavCell current = cell_at_index(index);
            for (const glm::ivec2& offset : kNeighbours) {
                const auto next = neighbour(current, offset);
                if (next && region_[index_of(*next)] == 0) {
                    region_[index_of(*next)] = region_id;
                    frontier.push_back(index_of(*next));
                }
            }
        }
    }
    // Keep each region in index order without sorting again on every break.
    for (const auto index : walkable_cells_)
        region_cells_[region_[index] - 1].push_back(index);
}

std::span<const std::size_t> NavGrid::region_cells(std::uint32_t region) const {
    if (region == 0 || region > region_cells_.size()) {
        return {};
    }
    return region_cells_[region - 1];
}

std::optional<NavCell> nearest_walkable(const NavGrid& grid, const glm::vec3& position,
                                        float max_distance) {
    if (grid.empty()) {
        return std::nullopt;
    }
    // Off the grid entirely still gets the nearest cell on it, measured from
    // the grid's edge, so a player pressed into the boundary wall is not
    // unreachable.
    const glm::vec3 low = grid.center_of({0, 0});
    const glm::vec3 high = grid.center_of({grid.width() - 1, grid.depth() - 1});
    const glm::vec3 anchor{std::clamp(position.x, low.x, high.x), position.y,
                           std::clamp(position.z, low.z, high.z)};
    const auto cell = grid.cell_of(anchor);
    if (!cell) {
        return std::nullopt;
    }
    // A cell more than this above or below the position is somewhere else: a
    // wall's top beside a player on the floor, or the floor beneath one who
    // has just stepped off a gallery. Two metres clears a jump and the
    // tallest ledge in the arenas, and rejects every wall and pillar top.
    constexpr float kMaxHeightDifference = 2.0f;
    if (grid.walkable(*cell) &&
        std::abs(grid.floor_height(*cell) - anchor.y) <= kMaxHeightDifference) {
        return cell;
    }
    const int radius = std::max(1, static_cast<int>(std::ceil(max_distance / grid.cell_size())));
    std::optional<NavCell> best;
    float best_score = kInfinity;
    for (int dz = -radius; dz <= radius; ++dz) {
        for (int dx = -radius; dx <= radius; ++dx) {
            NavCell candidate{cell->x + dx, cell->y + dz};
            const auto layers = grid.layer_count(candidate.x, candidate.y);
            for (; candidate.layer < layers; ++candidate.layer) {
                if (!grid.walkable(candidate)) {
                    continue;
                }
                const glm::vec3 center = grid.center_of(candidate);
                const float sideways = horizontal_distance(center, anchor);
                const float vertical = std::abs(center.y - anchor.y);
                if (sideways > max_distance || vertical > kMaxHeightDifference) {
                    continue;
                }
                // Height counts double: a player at a gallery's edge belongs to
                // the gallery, not to the floor cell a metre and a half below
                // that happens to be as close sideways.
                const float score = sideways * sideways + 4.0f * vertical * vertical;
                if (score < best_score) {
                    best_score = score;
                    best = candidate;
                }
            }
        }
    }
    return best;
}

void add_traversal_links(NavGrid& grid, const Traversal& traversal) {
    grid.traversal_ = traversal;
    grid.set_open_doors(0);
    grid.set_lift_tick(0);
    grid.doors_.clear();
    if (!traversal.doors.empty() && grid.slot_count() != 0) {
        grid.doors_.resize(grid.slot_count());
        for (std::size_t i = 0; i < std::min(traversal.doors.size(), kMaxDoors); ++i) {
            const auto& door = traversal.doors[i];
            grid.mark_box(door.center, door.size, grid.doors_, static_cast<std::uint8_t>(i + 1));
        }
    }
    grid.rebuild_links();
}

void NavGrid::rebuild_links() {
    links_.clear();
    trigger_.clear();
    link_lower_bound_.clear();
    if (empty() || (traversal_.pads.empty() && traversal_.teleporters.empty() &&
                    traversal_.ladders.empty() && traversal_.lifts.empty())) {
        return;
    }
    trigger_.assign(slot_count(), 0);
    link_lower_bound_.assign(slot_count(), kInfinity);
    // The trigger and landing are fixed points. Snapping either one off
    // an intact pane to a nearby walkable cell would still send a bot into it.
    const auto blocked = [&](glm::vec3 point) {
        const auto cell = cell_of(point);
        return !permanent_walkable_.empty() && cell && permanent_walkable_[index_of(*cell)] &&
               !walkable(*cell);
    };
    const auto add = [&](glm::vec3 entry, glm::vec3 exit, bool pad, float cost) {
        if (blocked(entry) || blocked(exit))
            return;
        const auto landing = nearest_walkable(*this, exit);
        if (!landing || glm::distance(center_of(*landing), exit) > kTraversalRadius) {
            return;
        }
        const std::size_t id = links_.size() + 1;
        bool used = false;
        for (const std::size_t index : walkable_cells()) {
            const glm::vec3 point = center_of(cell_at_index(index));
            if (trigger_[index] == 0 && in_traversal_trigger(point, entry, pad)) {
                trigger_[index] = id;
                used = true;
            }
            // Every route using a link must walk at least as far as its
            // first trigger, then pay for that crossing. Ignore all walls,
            // height changes and the entire trip after the first exit.
            const float approach =
                std::max(0.0f, horizontal_distance(point, entry) - kTraversalRadius);
            link_lower_bound_[index] = std::min(link_lower_bound_[index], approach + cost);
        }
        if (used) {
            links_.push_back({entry, exit, *landing, cost});
        }
    };
    // Same precedence as advance_player for overlapping triggers.
    for (const JumpPad& pad : traversal_.pads) {
        add(pad.position, pad.target, true, pad.flight_seconds * params_.walk_speed);
    }
    for (const Teleporter& gate : traversal_.teleporters) {
        add(gate.entry, gate.exit, false, 0.0f);
    }

    const auto connect = [&](NavCell from, NavCell to, glm::vec3 entry, float seconds,
                             NavLinkKind kind, std::size_t marker) {
        if (from == to || trigger_[index_of(from)] != 0)
            return;
        // Walking around a lift or past a ladder remains possible. These
        // links cost at least a direct walk, so they cannot shorten the
        // octile heuristic or the lower bound to a compulsory trigger.
        const auto exit = center_of(to);
        const float cost = std::max(seconds * params_.walk_speed,
                                    kSqrt2 * horizontal_distance(center_of(from), exit));
        links_.push_back({entry, exit, to, cost, kind, marker});
        trigger_[index_of(from)] = links_.size();
    };
    for (std::size_t i = 0; i < traversal_.ladders.size(); ++i) {
        const auto& ladder = traversal_.ladders[i];
        const glm::vec3 rise{0, ladder.size.y, 0};
        const auto foot = ladder.center - 0.5f * rise;
        const auto lip = foot + rise - ladder.outward;
        const auto bottom = nearest_walkable(*this, foot, kTraversalRadius);
        const auto top = nearest_walkable(*this, lip, kTraversalRadius);
        if (bottom && top && !blocked(foot) && !blocked(lip) &&
            std::abs(floor_height(*bottom) - foot.y) <= params_.step_height &&
            std::abs(floor_height(*top) - lip.y) <= params_.step_height)
            connect(*bottom, *top, foot, ladder.size.y / kLadderSpeed, NavLinkKind::Ladder, i);
    }

    for (std::size_t i = 0; i < traversal_.lifts.size(); ++i) {
        const auto& lift = traversal_.lifts[i];
        // The wait point is on adjacent permanent flooring, outside the
        // platform. Never pick a tile directly beneath a descending lift.
        const auto stop = [&](glm::vec3 center) {
            const auto half = lift.size * 0.5f;
            std::optional<NavCell> best;
            float distance = kInfinity;
            for (const auto index : walkable_cells()) {
                const auto cell = cell_at_index(index);
                const auto offset = glm::abs(center_of(cell) - center);
                if (std::abs(floor_height(cell) - center.y - half.y) > params_.step_height)
                    continue;
                const bool along_x =
                    offset.x <= half.x && offset.z >= half.z + params_.agent_radius;
                const bool along_z =
                    offset.z <= half.z && offset.x >= half.x + params_.agent_radius;
                if (!along_x && !along_z)
                    continue;
                const float gap = along_x ? offset.z - half.z : offset.x - half.x;
                const float side = along_x ? offset.x : offset.z;
                if (gap <= params_.agent_radius + 2.0f * params_.cell_size &&
                    gap + side < distance) {
                    best = cell;
                    distance = gap + side;
                }
            }
            return best;
        };
        const auto bottom = stop(lift.center);
        const auto top = stop(lift.top);
        if (bottom && top) {
            // A* adds the time waiting at the stop upon arrival.
            constexpr float seconds = kLiftTravelTicks * kTickSeconds;
            connect(*bottom, *top, center_of(*bottom), seconds, NavLinkKind::Lift, i);
            connect(*top, *bottom, center_of(*top), seconds, NavLinkKind::Lift, i);
        }
    }
}

const NavLink* NavGrid::link_from(NavCell cell) const {
    if (!has_links() || !in_bounds(cell)) {
        return nullptr;
    }
    const std::size_t id = trigger_[index_of(cell)];
    return id == 0 ? nullptr : &links_[id - 1];
}

const NavLink* NavGrid::link_between(glm::vec3 from, glm::vec3 to) const {
    for (const auto& link : links_) {
        if (link.entry == from && link.exit == to)
            return &link;
    }
    return nullptr;
}

float NavGrid::crossing_cost(const NavLink& link, float approach) const {
    if (link.kind != NavLinkKind::Lift || params_.walk_speed <= 0.0f)
        return link.cost;
    // The upper stop follows the same timetable half a cycle later.
    // Include the walk to the stop. Missing the boarding window by even
    // one tick can make a nearby ramp much faster.
    const auto offset = link.entry.y < link.exit.y ? 0u : kLiftCycleTicks / 2;
    const auto arrival = static_cast<std::uint32_t>(std::fmod(
        approach / (params_.walk_speed * kTickSeconds), static_cast<float>(kLiftCycleTicks)));
    const auto phase = (lift_tick_ % kLiftCycleTicks + offset + arrival) % kLiftCycleTicks;
    const auto wait = (phase + kLiftBoardTicks <= kLiftDwellTicks ? 0u : kLiftCycleTicks) +
                      kLiftDwellTicks - phase;
    return link.cost + static_cast<float>(wait) * kTickSeconds * params_.walk_speed;
}

// Octile distance bounds a walk, but can overestimate a route through
// even one teleporter. Take the cheaper bound, including for chained links.
float NavGrid::estimate_cost(NavCell from, NavCell goal) const {
    const float dx = static_cast<float>(std::abs(from.x - goal.x));
    const float dz = static_cast<float>(std::abs(from.y - goal.y));
    const float walk = (std::max(dx, dz) + (kSqrt2 - 1.0f) * std::min(dx, dz)) * params_.cell_size;
    return has_links() ? std::min(walk, link_lower_bound_[index_of(from)]) : walk;
}

namespace {

// Paint a narrow band around the other routes once per search. A* sees the
// same surcharge however densely the caller sampled a leg, and does not
// have to scan the samples for every edge it visits.
std::vector<std::uint8_t> teammate_cells(const NavGrid& grid, std::span<const glm::vec3> samples) {
    if (samples.empty()) {
        return {};
    }
    constexpr float kRadius = 1.25f;
    const int radius = static_cast<int>(std::ceil(kRadius / grid.cell_size()));
    std::vector<std::uint8_t> busy(grid.slot_count(), 0);
    for (const glm::vec3& point : samples) {
        const auto cell = grid.cell_of(point);
        if (!cell) {
            continue;
        }
        for (int z = cell->y - radius; z <= cell->y + radius; ++z) {
            for (int x = cell->x - radius; x <= cell->x + radius; ++x) {
                // Layer indices are local to a column. Test the full 3D distance
                // so a teammate on a bridge leaves the path beneath it clear.
                for (std::size_t layer = 0; layer < grid.layer_count(x, z); ++layer) {
                    const NavCell candidate{x, z, layer};
                    if (!grid.walkable(candidate))
                        continue;
                    const glm::vec3 delta = grid.center_of(candidate) - point;
                    if (glm::dot(delta, delta) <= kRadius * kRadius)
                        busy[grid.index_of(candidate)] = 1;
                }
            }
        }
    }
    return busy;
}

bool clear_leg(const NavGrid& grid, NavCell from, NavCell to, std::span<const std::uint8_t> busy) {
    if (!grid.walkable(from) || !grid.walkable(to)) {
        return false;
    }
    if (from == to) {
        return true;
    }
    // Amanatides-Woo traversal from centre to centre, crossing one cell face
    // at a time, so every intermediate cell is visited -- a line that merely
    // sampled points could skip the corner of a pillar between two samples.
    // Each visited cell must be steppable from the one before it; a corner
    // crossed exactly is resolved by stepping X then Z, which checks both
    // cells the line touches there.
    const glm::vec3 start = grid.center_of(from);
    const glm::vec3 end = grid.center_of(to);
    const float dx = end.x - start.x;
    const float dz = end.z - start.z;
    const int step_x = dx > 0.0f ? 1 : (dx < 0.0f ? -1 : 0);
    const int step_z = dz > 0.0f ? 1 : (dz < 0.0f ? -1 : 0);
    const float cell = grid.cell_size();
    // Parametric distance along the line to the next X (or Z) cell boundary,
    // and the distance between successive boundaries. Starting from a cell
    // centre, the first boundary is half a cell away.
    float t_max_x = step_x != 0 ? (0.5f * cell) / std::abs(dx) : kInfinity;
    float t_max_z = step_z != 0 ? (0.5f * cell) / std::abs(dz) : kInfinity;
    const float t_delta_x = step_x != 0 ? cell / std::abs(dx) : kInfinity;
    const float t_delta_z = step_z != 0 ? cell / std::abs(dz) : kInfinity;

    NavCell current = from;
    // Bounded by the Manhattan distance: the traversal takes exactly that
    // many face crossings to arrive.
    const int crossings = std::abs(to.x - from.x) + std::abs(to.y - from.y);
    for (int i = 0; i < crossings; ++i) {
        glm::ivec2 delta{0};
        if (t_max_x < t_max_z) {
            delta.x = step_x;
            t_max_x += t_delta_x;
        } else if (t_max_z < t_max_x) {
            delta.y = step_z;
            t_max_z += t_delta_z;
        } else {
            // Exactly through a corner. Take the X step now and let the Z
            // step come on the next iteration, which visits both cells.
            delta.x = step_x;
            t_max_x += t_delta_x;
        }
        const auto next = grid.neighbour(current, delta);
        if (!next)
            return false;
        // Pull straight within a lane, but preserve the turns that leave
        // or rejoin a teammate's lane. Otherwise a shortcut across open
        // floor would undo the detour A* just found.
        if (grid.closed_door(*next) != grid.closed_door(from) ||
            (!busy.empty() && busy[grid.index_of(*next)] != busy[grid.index_of(from)])) {
            return false;
        }
        current = *next;
    }
    return current == to;
}

struct OpenNode {
    float f;
    float h;
    std::size_t index;
    // The heap pops the SMALLEST f. Ties go to the smaller h (closer to the
    // goal, so the search does not wander across a plateau), then to the
    // smaller index, so two runs over the same grid pop the same order and
    // the route is a function of its inputs rather than of heap internals.
    bool operator>(const OpenNode& other) const {
        if (f != other.f) {
            return f > other.f;
        }
        if (h != other.h) {
            return h > other.h;
        }
        return index > other.index;
    }
};

// The cells of the route from `start` to `goal` inclusive, or empty.
std::vector<NavCell> astar(const NavGrid& grid, NavCell start, NavCell goal,
                           std::span<const std::uint8_t> busy) {
    const std::size_t count = grid.slot_count();
    constexpr std::size_t kNoParent = std::numeric_limits<std::size_t>::max();
    std::vector<float> cost(count, kInfinity);
    std::vector<std::size_t> parent(count, kNoParent);
    std::vector<std::uint8_t> closed(count, 0);
    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;

    const std::size_t start_index = grid.index_of(start);
    const std::size_t goal_index = grid.index_of(goal);
    const float cell = grid.cell_size();
    cost[start_index] = 0.0f;
    const float estimate = grid.estimate_cost(start, goal);
    open.push({estimate, estimate, start_index});

    constexpr glm::ivec2 kNeighbours[8] = {{1, 0}, {-1, 0}, {0, 1},  {0, -1},
                                           {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    bool found = false;
    while (!open.empty()) {
        const OpenNode node = open.top();
        open.pop();
        const std::size_t index = node.index;
        if (closed[index]) {
            continue;  // a stale duplicate: this cell was reached cheaper
        }
        closed[index] = 1;
        if (node.index == goal_index) {
            found = true;
            break;
        }
        const NavCell current = grid.cell_at_index(node.index);
        const auto visit = [&](NavCell next, float distance) {
            const std::size_t next_index = grid.index_of(next);
            if (closed[next_index]) {
                return;
            }
            const float weight = !busy.empty() && busy[next_index] ? 2.0f : 1.0f;
            // Charge once on entry, not once per half-metre cell. An
            // unblocked lane wins a short detour, a lone doorway still works.
            const auto door = grid.closed_door(next);
            const float opening = door && door != grid.closed_door(current) ? 2.0f : 0.0f;
            const float next_cost = cost[index] + distance * weight + opening;
            if (next_cost < cost[next_index]) {
                cost[next_index] = next_cost;
                parent[next_index] = node.index;
                const float h = grid.estimate_cost(next, goal);
                open.push({next_cost + h, h, next_index});
            }
        };
        if (const auto* link = grid.link_from(current)) {
            visit(link->destination, grid.crossing_cost(*link, cost[index]));
            if (link->kind == NavLinkKind::Trigger)
                continue;
        }
        for (const glm::ivec2& offset : kNeighbours) {
            if (const auto next = grid.neighbour(current, offset)) {
                const bool diagonal = offset.x != 0 && offset.y != 0;
                visit(*next, (diagonal ? kSqrt2 : 1.0f) * cell);
            }
        }
    }
    if (!found) {
        return {};
    }
    std::vector<NavCell> cells;
    for (std::size_t at = goal_index; at != kNoParent; at = parent[at]) {
        cells.push_back(grid.cell_at_index(at));
    }
    std::reverse(cells.begin(), cells.end());
    return cells;
}

}  // namespace

bool straight_walk_clear(const NavGrid& grid, NavCell from, NavCell to) {
    return clear_leg(grid, from, to, {});
}

std::vector<glm::vec3> find_path(const NavGrid& grid, const glm::vec3& from, const glm::vec3& to,
                                 std::span<const glm::vec3> teammates) {
    const auto start = nearest_walkable(grid, from);
    const auto goal = nearest_walkable(grid, to);
    if (!start || !goal) {
        return {};
    }
    if (*start == *goal) {
        return {grid.center_of(*goal)};
    }
    // Without links different patches never meet, and the search would prove it
    // only by visiting every cell of the start's patch -- every half second,
    // for as long as an enemy stands on top of a crate.
    if (!grid.has_links() && grid.region(*start) != grid.region(*goal)) {
        return {};
    }
    const auto busy = teammate_cells(grid, teammates);
    const std::vector<NavCell> cells = astar(grid, *start, *goal, busy);
    if (cells.empty()) {
        return {};
    }
    // String pulling: from each anchor, keep extending the leg while the
    // straight line to the cell after it is still walkable, then emit the
    // furthest cell reached. Greedy, so a concave bend costs one extra
    // waypoint, which is nothing against walking 0.5 m cell to cell.
    // A walk past the foot of a ladder need not use the ladder. Preserve
    // only links that A* actually took.
    const auto crossing = [&](std::size_t at) -> const NavLink* {
        const auto* link = grid.link_from(cells[at]);
        return link && at + 1 < cells.size() && link->destination == cells[at + 1] ? link : nullptr;
    };
    std::vector<glm::vec3> points;
    std::size_t anchor = 0;
    while (anchor + 1 < cells.size()) {
        // Pull the walking stretches independently. Even if there is a
        // clear line all the way to the goal, the bot needs the trigger.
        if (const auto* link = crossing(anchor)) {
            points.push_back(link->entry);
            points.push_back(link->exit);
            ++anchor;
            continue;
        }
        std::size_t far = anchor + 1;
        while (far + 1 < cells.size() && !crossing(far) &&
               clear_leg(grid, cells[anchor], cells[far + 1], busy)) {
            ++far;
        }
        if (far + 1 == cells.size() || !crossing(far)) {
            points.push_back(grid.center_of(cells[far]));
        }
        anchor = far;
    }
    return points;
}

std::optional<glm::vec3> find_cover(const NavGrid& grid, glm::vec3 position, glm::vec3 threat_eye,
                                    const std::function<bool(glm::vec3, glm::vec3)>& blocked) {
    const auto start = nearest_walkable(grid, position);
    if (!start) {
        return std::nullopt;
    }
    // Sample three successively larger squares, out to just under six
    // metres at the far corners. Reject cells across walls and on crate
    // tops before spending a sight ray. A long route round a wall would
    // keep the bot exposed for the whole reload.
    constexpr glm::vec2 kOffsets[] = {{2, 0},  {-2, 0},  {0, 2},  {0, -2}, {2, 1},  {2, -1},
                                      {-2, 1}, {-2, -1}, {1, 2},  {-1, 2}, {1, -2}, {-1, -2},
                                      {2, 2},  {-2, 2},  {2, -2}, {-2, -2}};
    for (const float scale : {0.75f, 1.25f, 2.0f}) {
        for (const auto offset : kOffsets) {
            const auto cell = grid.cell_of(position + glm::vec3{offset.x, 0.0f, offset.y} * scale);
            if (!cell || *cell == *start || !straight_walk_clear(grid, *start, *cell)) {
                continue;
            }
            const glm::vec3 candidate = grid.center_of(*cell);
            if (blocked(threat_eye, candidate + glm::vec3{0.0f, 1.1f, 0.0f})) {
                return candidate;
            }
        }
    }
    return std::nullopt;
}

std::optional<glm::vec3> random_walkable_point(const NavGrid& grid, std::uint32_t seed,
                                               const glm::vec3& near) {
    const auto origin = nearest_walkable(grid, near);
    if (!origin) {
        return std::nullopt;
    }
    const auto cells = grid.region_cells(grid.region(*origin));
    if (cells.empty()) {
        return std::nullopt;
    }
    const std::size_t pick = static_cast<std::size_t>(hash_u32(seed)) % cells.size();
    return grid.center_of(grid.cell_at_index(cells[pick]));
}

}  // namespace game
