#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "engine/rendering/mesh_data.h"
#include "game/shared/map_geometry.h"
#include "game/shared/move_config.h"
#include "game/shared/traversal.h"

// Navigation (M58): a walkability grid built from the map's collision
// triangles, and A* over it.
//
// Bots used to steer by one ray: walk at the target, back off when something
// is within 2.2 m, wander on a random heading otherwise. That is enough to
// cross an open floor and not enough to go round a pillar, up a ramp, or
// through the lane behind a gallery -- and an enemy behind any of those was an
// enemy the bot slid along a wall toward forever.
//
// The grid comes from the same collision meshes as the controller. Each XZ
// column stores standing surfaces from top to bottom. Layer numbers are
// local to a column. Links follow the height of the floor, so a path can
// stay on the pavement as it goes under a bridge and back into the open.
namespace game {

// What counts as standing room. Defaults match eng::CharacterConfig and the
// controller's stair step, which is the point: a cell the grid calls walkable
// is one the controller can actually stand on.
struct NavParams {
    float cell_size = 0.5f;
    float agent_radius = 0.4f;
    float agent_height = 1.8f;
    // Largest rise between two adjacent cells the agent can walk up, and the
    // largest fall it is routed down. Symmetric on purpose: the cells beside
    // any ledge taller than this sit inside the band the agent radius erodes
    // (the ledge's face is within the radius of their centres), so a drop is
    // never between two walkable cells anyway. Bots take ramps.
    float step_height = 0.4f;
    float max_slope_degrees = 50.0f;
    float walk_speed = kMove.max_speed;  // convert jump pad flight times to path costs
};

struct NavCell {
    int x = 0;
    int y = 0;  // grid row, i.e. world Z
    std::size_t layer = 0;

    NavCell() = default;
    NavCell(int column, int row, std::size_t level = 0) : x(column), y(row), layer(level) {}
    NavCell(glm::ivec2 cell) : x(cell.x), y(cell.y) {}
    bool operator==(const NavCell&) const = default;
};

struct Breakable;

// Pads and gates fire on contact. A ladder or lift is an optional step.
enum class NavLinkKind { Trigger, Ladder, Lift };
inline constexpr std::uint32_t kLiftBoardTicks = 20;  // clear the edge before departure
struct NavLink {
    glm::vec3 entry;
    glm::vec3 exit;
    NavCell destination;
    float cost;  // travel time in equivalent metres of walking
    NavLinkKind kind = NavLinkKind::Trigger;
    std::size_t marker = 0;  // index in traversal().ladders or traversal().lifts
};

class NavGrid {
public:
    // An empty grid: nothing is walkable, every query says so. What a server
    // with no geometry gets, and what every bot falls back to its old steering
    // on.
    NavGrid() = default;

    int width() const { return width_; }
    int depth() const { return depth_; }
    float cell_size() const { return params_.cell_size; }
    std::size_t walkable_count() const { return walkable_cells_.size(); }
    bool empty() const { return walkable_cells_.empty(); }

    // A column always has a slot for its top surface, blocked if empty.
    std::size_t slot_count() const { return floor_.size(); }
    std::size_t storage_bytes() const;
    std::size_t layer_count(int x, int y) const {
        if (x < 0 || y < 0 || x >= width_ || y >= depth_)
            return 0;
        const auto column = static_cast<std::size_t>(y * width_ + x);
        return offsets_[column + 1] - offsets_[column];
    }
    bool in_bounds(NavCell cell) const { return cell.layer < layer_count(cell.x, cell.y); }
    bool walkable(NavCell cell) const { return in_bounds(cell) && walkable_[index_of(cell)] != 0; }
    // A blocked cell can still have a floor. Map validation distinguishes
    // a wall's clearance band from an exposed drop into empty space.
    bool has_floor(NavCell cell) const {
        return in_bounds(cell) && std::isfinite(floor_height(cell));
    }
    float floor_height(NavCell cell) const { return floor_[index_of(cell)]; }
    // Zero denotes an obstacle. Each connected patch has its own region.
    std::uint32_t region(NavCell cell) const {
        return walkable(cell) ? region_[index_of(cell)] : 0u;
    }

    // Prefer the supporting floor beneath the feet. An eroded cell can still
    // be returned here. Use nearest_walkable to snap route endpoints.
    std::optional<NavCell> cell_of(const glm::vec3& position) const;
    glm::vec3 center_of(NavCell cell) const;
    bool can_step(NavCell from, NavCell to) const;
    // A standing player fits between successive floors, so at most one
    // surface within a step can be a neighbour in this direction.
    std::optional<NavCell> neighbour(NavCell from, glm::ivec2 offset) const;

    // Intact cover blocks standing room on the affected storeys.
    // Reapply the complete mask on map load and whenever it changes.
    void block_breakables(std::span<const Breakable> pieces, std::uint64_t broken,
                          std::span<const Breakable> closed_barriers = {});

    // Closed doors cost time but leave the path connected. Door ids here
    // are one-based so zero can mean "no need to open a door".
    void set_open_doors(std::uint32_t open) { open_doors_ = open; }
    std::uint32_t open_doors() const { return open_doors_; }
    std::uint8_t closed_door(NavCell cell) const;

    // A trigger replaces the ordinary outgoing steps on its footprint.
    bool has_links() const { return !links_.empty(); }
    const NavLink* link_from(NavCell cell) const;
    const NavLink* link_between(glm::vec3 from, glm::vec3 to) const;
    bool is_link(glm::vec3 from, glm::vec3 to) const { return link_between(from, to) != nullptr; }
    const Traversal& traversal() const { return traversal_; }
    // Planning and command generation agree on the current lift phase.
    void set_lift_tick(std::uint32_t tick) { lift_tick_ = tick; }
    std::uint32_t lift_tick() const { return lift_tick_; }
    float crossing_cost(const NavLink& link, float approach) const;
    float estimate_cost(NavCell from, NavCell goal) const;

    std::span<const std::size_t> walkable_cells() const { return walkable_cells_; }
    std::span<const std::size_t> region_cells(std::uint32_t region) const;
    NavCell cell_at_index(std::size_t index) const {
        const auto column = columns_[index];
        const auto width = static_cast<std::uint32_t>(width_);
        return {static_cast<int>(column % width), static_cast<int>(column / width),
                index - offsets_[column]};
    }
    std::size_t index_of(NavCell cell) const {
        return offsets_[static_cast<std::size_t>(cell.y * width_ + cell.x)] + cell.layer;
    }

private:
    friend NavGrid build_nav_grid(std::span<const MapMesh> meshes, const NavParams& params);
    friend void add_traversal_links(NavGrid& grid, const Traversal& traversal);
    void rebuild_regions();
    void rebuild_links();
    void mark_box(glm::vec3 center, glm::vec3 size, std::span<std::uint8_t> cells,
                  std::uint8_t value) const;

    glm::vec2 origin_{0.0f};  // world X/Z of the corner of cell (0, 0)
    NavParams params_;
    int width_ = 0;
    int depth_ = 0;
    // Contiguous ranges keep single-storey storage proportional to the map
    // area, even if one building has many floors.
    std::vector<std::uint32_t> offsets_;
    std::vector<std::uint32_t> columns_;
    std::vector<float> floor_;
    std::vector<std::uint8_t> walkable_;
    std::vector<std::uint8_t> permanent_walkable_;
    std::vector<std::uint32_t> region_;
    std::vector<std::size_t> walkable_cells_;
    // region_cells_[r] is the cells of region r + 1 (region 0 is "none").
    std::vector<std::vector<std::size_t>> region_cells_;
    Traversal traversal_;
    std::uint32_t open_doors_ = 0;
    std::uint32_t lift_tick_ = 0;
    std::vector<std::uint8_t> doors_;
    std::vector<NavLink> links_;
    // Only allocated on maps with traversal. Zero means no trigger.
    std::vector<std::size_t> trigger_;
    std::vector<float> link_lower_bound_;
};

// Rasterizes the collision geometry into a grid. The grid covers the
// geometry's X/Z extent with one cell of margin, so a position off the edge
// of the map is simply off the grid.
//
// Geometry too large for the cell size (over a few million cells) produces an
// empty grid and a warning rather than a very long startup: the bots then
// steer the way they did before this existed.
NavGrid build_nav_grid(std::span<const MapMesh> meshes, const NavParams& params = {});

// Attach the map's directed routes after rasterizing the walking regions.
void add_traversal_links(NavGrid& grid, const Traversal& traversal);

// Separating-axis test between a triangle and an axis-aligned box. Public
// because it is the one piece of geometry in here worth testing on its own:
// a wrong answer makes a wall walkable or a floor an obstacle.
bool triangle_intersects_box(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                             const glm::vec3& box_center, const glm::vec3& box_half_extents);

// The walkable cell nearest to a world position, searching up to
// `max_distance` metres sideways and preferring a floor near the position's
// own height. A player hugging a wall stands inside the band the agent radius
// erodes, so "the cell under their feet" is routinely not walkable; this is
// how both ends of a route land on the grid.
std::optional<NavCell> nearest_walkable(const NavGrid& grid, const glm::vec3& position,
                                        float max_distance = 2.0f);

// Whether the straight line between two cell centres can be walked: every
// cell it crosses is steppable from the one before. The routes find_path
// returns are pulled straight with this, so a bot walks a few long legs
// rather than a staircase of half-metre cells.
bool straight_walk_clear(const NavGrid& grid, NavCell from, NavCell to);

// A* from `from` to `to`. Returns the points to walk through in order, not
// including where the bot already is and ending at `to`'s cell. A link
// contributes its exact entry and exit as consecutive points. Empty when
// either end is off the grid or there is no route. Pass samples along the
// remaining legs of teammates' routes (about a metre apart) to favour a
// different lane. A shared doorway or destination is still reachable.
std::vector<glm::vec3> find_path(const NavGrid& grid, const glm::vec3& from, const glm::vec3& to,
                                 std::span<const glm::vec3> teammates = {});

// A nearby floor point the bot can walk straight to while under fire.
// blocked(threat_eye, candidate_chest) tests the sight line in world space.
// At most 48 such tests, even when the entire floor is exposed.
std::optional<glm::vec3> find_cover(const NavGrid& grid, glm::vec3 position, glm::vec3 threat_eye,
                                    const std::function<bool(glm::vec3, glm::vec3)>& blocked);

// A walkable point chosen by `seed` from the region `near` stands in, for a
// bot with nowhere in particular to be. nullopt when `near` is nowhere near
// the grid, or the grid is empty.
std::optional<glm::vec3> random_walkable_point(const NavGrid& grid, std::uint32_t seed,
                                               const glm::vec3& near);

}  // namespace game
