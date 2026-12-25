#include "game/shared/nav.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/bot.h"
#include "game/shared/breakables.h"
#include "game/shared/door_collision.h"
#include "game/shared/hitscan.h"
#include "game/shared/input_command.h"
#include "game/shared/lift_motion.h"
#include "game/shared/map_geometry.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/traversal.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

// The navigation grid and the search over it, on maps built here out of a
// few boxes (tests/game/boxes.h) -- the same (unit cube, transform) pairs the
// server builds its physics world from, so what these tests call a wall is
// what the controller would collide with.
namespace {

using Catch::Approx;
using test::box;
using test::floor;
using Meshes = test::BoxMeshes;

float horizontal(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

float route_length(const glm::vec3& from, const std::vector<glm::vec3>& points) {
    float length = 0.0f;
    glm::vec3 previous = from;
    for (const glm::vec3& point : points) {
        length += horizontal(previous, point);
        previous = point;
    }
    return length;
}

// Every leg of the route, from `from` through each point, is walkable in a
// straight line -- which is what makes it a route and not a list of places.
void require_legs_walkable(const game::NavGrid& grid, const glm::vec3& from,
                           const std::vector<glm::vec3>& points) {
    auto previous = game::nearest_walkable(grid, from);
    REQUIRE(previous);
    for (const glm::vec3& point : points) {
        const auto cell = grid.cell_of(point);
        REQUIRE(cell);
        CHECK(grid.walkable(*cell));
        CHECK(game::straight_walk_clear(grid, *previous, *cell));
        previous = cell;
    }
}

TEST_CASE("an empty mesh list gives a grid with nothing on it", "[nav]") {
    const game::NavGrid grid = game::build_nav_grid(Meshes{});
    CHECK(grid.empty());
    CHECK(grid.walkable_count() == 0);
    CHECK_FALSE(grid.cell_of({0.0f, 0.0f, 0.0f}));
    CHECK_FALSE(game::nearest_walkable(grid, {0.0f, 0.0f, 0.0f}));
    CHECK(game::find_path(grid, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}).empty());
    CHECK_FALSE(game::random_walkable_point(grid, 1, {0.0f, 0.0f, 0.0f}));
}

TEST_CASE("a flat floor is walkable wherever a cell centre is on it", "[nav]") {
    const game::NavGrid grid = game::build_nav_grid(floor(10.0f));
    REQUIRE_FALSE(grid.empty());

    // Inside the floor: walkable, at floor height. Past its edge: not.
    for (const float x : {-9.75f, -4.25f, 0.25f, 6.75f, 9.75f}) {
        const auto cell = grid.cell_of({x, 0.0f, x});
        REQUIRE(cell);
        CHECK(grid.walkable(*cell));
        CHECK(grid.floor_height(*cell) == Approx(0.0f).margin(1e-4f));
    }
    const auto beyond = grid.cell_of({10.25f, 0.0f, 0.0f});
    REQUIRE(beyond);  // the margin cell exists
    CHECK_FALSE(grid.walkable(*beyond));
    CHECK_FALSE(grid.cell_of({50.0f, 0.0f, 0.0f}));

    // One floor, one region.
    std::uint32_t region = 0;
    for (const std::size_t index : grid.walkable_cells()) {
        const std::uint32_t r = grid.region(grid.cell_at_index(index));
        if (region == 0) {
            region = r;
        }
        CHECK(r == region);
    }

    // Nothing in the way: a route is one leg, ending at the goal's cell.
    const glm::vec3 from{-8.0f, 0.0f, -8.0f};
    const glm::vec3 to{8.0f, 0.0f, 8.0f};
    const auto path = game::find_path(grid, from, to);
    REQUIRE(path.size() == 1);
    CHECK(horizontal(path.back(), to) < grid.cell_size());
    CHECK(path.back().y == Approx(0.0f).margin(1e-4f));
}

TEST_CASE("teammates can share a goal without following the same line across open floor",
          "[nav][bot]") {
    const auto grid = game::build_nav_grid(floor(10.0f));
    const glm::vec3 from{-7.75f, 0.0f, 0.25f};
    const glm::vec3 to{7.25f, 0.0f, 0.25f};
    REQUIRE(game::find_path(grid, from, to).size() == 1);

    std::vector<glm::vec3> samples;
    for (float x = from.x; x <= to.x; x += 1.0f) {
        samples.emplace_back(x, 0.0f, from.z);
    }
    const auto path = game::find_path(grid, from, to, samples);
    REQUIRE_FALSE(path.empty());
    require_legs_walkable(grid, from, path);
    CHECK(path.back() == to);
    // A* splitting the routes is only useful if string pulling keeps them split.
    CHECK(std::any_of(path.begin(), path.end(),
                      [&](const glm::vec3& p) { return std::abs(p.z - from.z) > 1.25f; }));
    std::reverse(samples.begin(), samples.end());
    CHECK(game::find_path(grid, from, to, samples) == path);

    SECTION("routes share a lane when teammates are on different storeys") {
        auto meshes = floor(10.0f);
        meshes.push_back(box({0.0f, 2.75f, 0.0f}, {20.0f, 0.5f, 20.0f}));
        const auto stacked = game::build_nav_grid(meshes);
        const glm::vec3 up{0.0f, 3.0f, 0.0f};
        const auto above = game::find_path(stacked, from + up, to + up);
        REQUIRE(above.size() == 1);
        CHECK(game::find_path(stacked, from + up, to + up, samples) == above);
        // Reversing the example puts the route on the lower layer. It must
        // still split when a teammate is on that same layer.
        CHECK(game::find_path(stacked, from, to, samples) == path);
        for (auto& point : samples)
            point += up;
        CHECK(game::find_path(stacked, from, to, samples).size() == 1);
        CHECK(game::find_path(stacked, from + up, to + up, samples).size() > 1);
    }
}

TEST_CASE("a bot replans through a broken pane and around restored cover",
          "[nav][bot][breakables]") {
    auto grid = game::build_nav_grid(floor(8.0f));
    const auto open_count = grid.walkable_count();
    const game::Breakable pieces[] = {
        {game::BreakKind::Glass, {0, 1, 0}, {0.08f, 2, 8}},
        {game::BreakKind::Crate, {0, 0.5f, 4.5f}, {1, 1, 1}},
    };
    const glm::vec3 from{-5.75f, 0, 0.25f};
    const glm::vec3 goal{5.25f, 0, 0.25f};
    const auto beside = grid.cell_of({-0.25f, 0, 0.25f});
    REQUIRE(beside);
    game::BotState bot;
    const auto replan = [&](std::uint64_t broken) {
        grid.block_breakables(pieces, broken);
        bot.route = {};
        REQUIRE(game::navigate(bot, grid, from, goal, {}, game::kTickSeconds, 1));
        require_legs_walkable(grid, from, bot.route.points);
        return bot.route.points;
    };
    const auto detour = replan(0);
    CHECK(detour.size() > 1);
    CHECK_FALSE(grid.walkable(*beside));
    CHECK(replan(1).size() == 1);
    CHECK(grid.walkable(*beside));
    CHECK(grid.walkable_count() < open_count);
    CHECK(replan(3).size() == 1);
    CHECK(grid.walkable_count() == open_count);
    CHECK(replan(0) == detour);
}

TEST_CASE("a break joins walking regions and unblocks a teleporter landing",
          "[nav][bot][breakables][traversal]") {
    auto meshes = floor(8.0f);
    meshes.push_back(box({0, 2.75f, 0}, {16, 0.5f, 16}));
    auto grid = game::build_nav_grid(meshes);
    const auto lower = grid.cell_of({3, 0, 0});
    const auto upper = grid.cell_of({3, 3, 0});
    REQUIRE(lower);
    REQUIRE(upper);
    REQUIRE(lower->layer != upper->layer);
    const glm::vec3 from{-5.75f, 0, 0.25f};
    const glm::vec3 goal{5.25f, 0, 0.25f};
    const auto start = grid.cell_of(from);
    const auto end = grid.cell_of(goal);
    REQUIRE(start);
    REQUIRE(end);
    const game::Breakable pieces[] = {
        {game::BreakKind::Glass, {0, 1, 0}, {0.08f, 2, 16}},
        // Within a trigger radius of walkable floor, but the exact landing is blocked.
        {game::BreakKind::Glass, {3, 1, 0}, {0.08f, 2, 2}},
        // The crate directly above the landing blocks only the upper deck.
        {game::BreakKind::Crate, {3, 3.5f, 0}, {1, 1, 1}},
    };
    game::Traversal traversal;
    traversal.teleporters.push_back({{-4, 0, 0}, {3, 0, 0}});
    game::add_traversal_links(grid, traversal);
    grid.block_breakables(pieces, 0);
    CHECK(grid.region(*start) != grid.region(*end));
    CHECK_FALSE(grid.has_links());
    CHECK(game::find_path(grid, from, goal).empty());
    CHECK_FALSE(grid.walkable(*lower));
    CHECK_FALSE(grid.walkable(*upper));
    grid.block_breakables(pieces, 4);
    CHECK_FALSE(grid.has_links());
    CHECK_FALSE(grid.walkable(*lower));
    CHECK(grid.walkable(*upper));
    grid.block_breakables(pieces, 2);
    CHECK(grid.walkable(*lower));
    CHECK_FALSE(grid.walkable(*upper));
    CHECK(grid.region(*start) != grid.region(*end));
    CHECK(grid.has_links());
    const auto path = game::find_path(grid, from, goal);
    REQUIRE(path.size() == 3);
    CHECK(grid.is_link(path[0], path[1]));
    grid.block_breakables(pieces, 7);
    CHECK(grid.walkable(*lower));
    CHECK(grid.walkable(*upper));
    CHECK(grid.region(*start) == grid.region(*end));
    grid.block_breakables(pieces, 0);
    CHECK(game::find_path(grid, from, goal).empty());
}

TEST_CASE("a bot walks away from its goal to take a faster teleporter", "[nav][bot][traversal]") {
    auto grid = game::build_nav_grid(floor(10.0f));
    const glm::vec3 from{-3.75f, 0.0f, 0.25f};
    const glm::vec3 goal{8.25f, 0.0f, 0.25f};
    const game::Teleporter gate{{-6.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}};
    game::Traversal traversal;
    traversal.teleporters.push_back(gate);
    game::add_traversal_links(grid, traversal);

    // A direct walk across the open floor would fool a distance-to-goal
    // heuristic, and string pulling could straighten out the detour.
    game::BotState bot;
    game::BotConfig config;
    const auto next = [&](glm::vec3 position) {
        return game::navigate(bot, grid, position, goal, config, game::kTickSeconds, 1);
    };
    REQUIRE(next(from) == gate.entry);
    REQUIRE(bot.route.points.size() == 3);
    CHECK(bot.route.points[1] == gate.exit);
    CHECK(bot.route.points.back() == goal);
    // Never consider a link crossed just because its entrance is near.
    config.route_waypoint_radius = 1.5f;
    CHECK(next(gate.entry + glm::vec3{1.0f, 0.0f, 0.0f}) == gate.entry);
    CHECK(next(gate.exit) == goal);
    const auto reverse = game::find_path(grid, goal, from);
    REQUIRE(reverse.size() == 1);
    CHECK(reverse.front() == from);

    SECTION("a portal beneath a bridge leaves the upper lane open") {
        auto meshes = floor(10.0f);
        meshes.push_back(box({0.0f, 2.75f, 0.0f}, {20.0f, 0.5f, 20.0f}));
        auto stacked = game::build_nav_grid(meshes);
        game::add_traversal_links(stacked, traversal);
        CHECK(game::find_path(stacked, from, goal) == bot.route.points);
        const glm::vec3 up{0.0f, 3.0f, 0.0f};
        const auto above = game::find_path(stacked, from + up, goal + up);
        REQUIRE(above.size() == 1);
        CHECK(above.front() == goal + up);
        CHECK(game::find_path(stacked, from, goal + up).empty());
    }
}

TEST_CASE("a pad connects two walking regions only uphill", "[nav][bot][traversal]") {
    Meshes meshes = floor(10.0f);
    meshes.push_back(box({5.0f, 2.0f, 0.0f}, {4.0f, 4.0f, 4.0f}));
    auto grid = game::build_nav_grid(meshes);
    const glm::vec3 from{-7.75f, 0.0f, 0.25f};
    const glm::vec3 goal{5.25f, 4.0f, 0.25f};
    REQUIRE(game::find_path(grid, from, goal).empty());
    const auto pad = game::make_jump_pad({-3.0f, 0.0f, 0.0f}, goal);
    game::Traversal traversal;
    traversal.pads.push_back(pad);
    game::add_traversal_links(grid, traversal);
    const auto path = game::find_path(grid, from, goal);
    REQUIRE(path.size() == 2);
    CHECK(path[0] == pad.position);
    CHECK(path[1] == pad.target);
    CHECK(game::find_path(grid, goal, from).empty());
}

TEST_CASE("the view ray picks the closest leaf in reach up to the first wall",
          "[nav][traversal][moving]") {
    const std::array<game::Door, 2> doors{{
        {{0, 1.5f, -1.95f}, {2, 3, 0.1f}},
        {{0, 1.5f, -1}, {2, 3, 0.1f}},
    }};
    const glm::vec3 eye{0, 1.62f, 0};
    const glm::vec3 ahead{0, 0, -1};
    CHECK(game::door_in_reach(doors, eye, ahead) == 1);
    CHECK(game::door_in_reach(doors, eye, ahead, 0.95f) == 1);
    CHECK_FALSE(game::door_in_reach(doors, eye, ahead, 0.8f));
    CHECK_FALSE(game::door_in_reach(doors, eye, -ahead));
    CHECK_FALSE(game::door_in_reach(doors, eye, {1, 0, 0}));
    CHECK_FALSE(game::door_in_reach(doors, eye - 1.2f * ahead, ahead));
}

TEST_CASE("a Twinspan bot opens each door once and walks through it",
          "[nav][bot][traversal][moving][assets]") {
    const auto arena = test::load_arena("twinspan.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    const auto& map = markers.traversal;
    REQUIRE(map.doors.size() == 4);
    auto grid = game::build_nav_grid(meshes);
    game::add_traversal_links(grid, map);
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    game::DoorCollision doors;
    doors.install(world, map.doors);
    for (std::size_t i = 0; i < map.doors.size(); ++i) {
        CAPTURE(i);
        const auto center = map.doors[i].center;
        const float approach = center.z > 0 ? 3.0f : -3.0f;
        const glm::vec3 goal{center.x, 0, center.z - approach};
        game::PlayerState state;
        state.position = {center.x, 0.05f, center.z + approach};
        eng::CharacterController controller{world, state.position};
        game::BotState bot;
        game::BotSenses senses;
        senses.objective = goal;
        senses.navigation = &grid;
        grid.set_open_doors(0);
        doors.apply(world, 0);
        int presses = 0;
        for (std::uint32_t tick = 1; tick < 120; ++tick) {
            senses.position = state.position;
            senses.on_ground = state.on_ground;
            const auto next =
                game::navigate(bot, grid, state.position, goal, {}, game::kTickSeconds, tick);
            senses.has_waypoint = next.has_value();
            if (next)
                senses.waypoint = *next;
            const auto command = game::decide(bot, senses, {}, game::kTickSeconds, tick);
            senses.used_last_tick = game::has_button(command, game::Button::Use);
            if (senses.used_last_tick) {
                ++presses;
                const auto aim = game::view_direction(command.yaw, command.pitch);
                const auto eye = state.position + glm::vec3{0, senses.eye_height, 0};
                const auto hit = world.raycast(eye, aim, game::kDoorUseRange);
                REQUIRE(hit);
                REQUIRE(game::door_in_reach(map.doors, eye, aim, hit->distance) == i);
                grid.set_open_doors(std::uint32_t{1} << i);
                doors.apply(world, grid.open_doors());
                bot.route = {};
            }
            game::advance_player(state, command, game::kTickSeconds, controller, world, game::kMove,
                                 map, tick);
            if (glm::distance(goal, state.position) < 0.8f)
                break;
        }
        CHECK(presses == 1);
        CHECK(glm::distance(goal, state.position) < 0.8f);
    }
}

TEST_CASE("a closed door costs a detour but never disconnects its lane",
          "[nav][bot][traversal][moving]") {
    const glm::vec3 start{-4.75f, 0, 0.25f};
    const glm::vec3 goal{4.75f, 0, 0.25f};
    game::Traversal map;
    map.doors.push_back({{0, 1.5f, 0}, {0.1f, 3, 2}});
    SECTION("smoothing preserves the cheaper walk around a closed leaf") {
        auto grid = game::build_nav_grid(floor(6.0f));
        game::add_traversal_links(grid, map);
        const auto path = game::find_path(grid, start, goal);
        REQUIRE(path.size() > 1);
        for (const auto& point : path)
            CHECK(grid.closed_door(*grid.cell_of(point)) == 0);
        grid.set_open_doors(1);
        const auto direct = game::find_path(grid, start, goal);
        REQUIRE(direct.size() == 1);
        CHECK(direct.front() == goal);
        grid.set_open_doors(0);
        CHECK(game::find_path(grid, start, goal) == path);
    }
    SECTION("the only passage stays usable and receives a single Use edge") {
        const Meshes lane{box({0, -0.5f, 0}, {12, 1, 2})};
        auto grid = game::build_nav_grid(lane);
        game::add_traversal_links(grid, map);
        const auto path = game::find_path(grid, start, goal);
        REQUIRE_FALSE(path.empty());
        CHECK(path.back() == goal);

        game::BotState bot;
        game::BotSenses senses;
        senses.navigation = &grid;
        senses.objective = goal;
        senses.on_ground = true;
        const auto step = [&](glm::vec3 feet) {
            senses.position = feet;
            const auto point = game::navigate(bot, grid, feet, goal, {}, game::kTickSeconds, 1);
            REQUIRE(point);
            senses.has_waypoint = true;
            senses.waypoint = *point;
            return game::decide(bot, senses, {}, game::kTickSeconds, 1);
        };
        const glm::vec3 near{-1, 0, 0.25f};
        CHECK_FALSE(game::has_button(step(start), game::Button::Use));
        const auto press = step(near);
        CHECK(game::has_button(press, game::Button::Use));
        CHECK_FALSE(game::has_button(press, game::Button::Forward));
        CHECK(game::door_in_reach(map.doors, near + glm::vec3{0, senses.eye_height, 0},
                                  game::view_direction(press.yaw, press.pitch)) == 0);
        senses.used_last_tick = true;
        CHECK_FALSE(game::has_button(step(near), game::Button::Use));
        senses.used_last_tick = false;
        grid.set_open_doors(1);
        CHECK_FALSE(game::has_button(step(near), game::Button::Use));
        senses.interact = true;
        CHECK(game::has_button(step(near), game::Button::Use));
    }
}

TEST_CASE("ladder and lift links preserve a walk past the foot", "[nav][bot][traversal][moving]") {
    auto meshes = floor(10.0f);
    meshes.push_back(box({0, 1.5f, -3}, {8, 3, 6}));
    auto grid = game::build_nav_grid(meshes);
    const glm::vec3 start{0.25f, 0, 6.25f};
    const glm::vec3 goal{0.25f, 3, -3.25f};
    REQUIRE(game::find_path(grid, start, goal).empty());
    game::Traversal map;
    SECTION("ladder") {
        map.ladders.push_back({{0, 1.5f, 0.75f}, {1.5f, 3, 1}});
    }
    SECTION("lift") {
        map.lifts.push_back({{0, -0.1f, 1.5f}, {2.4f, 0.2f, 2.4f}, {0, 2.9f, 1.5f}});
    }
    game::add_traversal_links(grid, map);
    const auto path = game::find_path(grid, start, goal);
    REQUIRE(path.size() >= 2);
    const auto* link = grid.link_between(path[0], path[1]);
    REQUIRE(link);
    const auto reverse = game::find_path(grid, goal, start);
    if (map.lifts.empty()) {
        CHECK(link->kind == game::NavLinkKind::Ladder);
        CHECK(reverse.empty());
    } else {
        CHECK(link->kind == game::NavLinkKind::Lift);
        REQUIRE(reverse.size() >= 2);
        CHECK(reverse[0] == link->exit);
        CHECK(reverse[1] == link->entry);
    }
    const glm::vec3 across{3.75f, 0, link->entry.z};
    const auto walk = game::find_path(grid, {-3.75f, 0, link->entry.z}, across);
    REQUIRE(walk.size() == 1);
    CHECK(walk.front() == across);
}

TEST_CASE("Twinspan routes take the lift at boarding time and the ramp just after",
          "[nav][bot][traversal][moving][assets]") {
    const auto arena = test::load_arena("twinspan.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    auto grid = game::build_nav_grid(meshes);
    game::add_traversal_links(grid, markers.traversal);
    std::size_t directions = 0;
    for (const auto index : grid.walkable_cells()) {
        const auto* link = grid.link_from(grid.cell_at_index(index));
        if (!link || link->kind != game::NavLinkKind::Lift)
            continue;
        ++directions;
        const auto offset = link->entry.y < link->exit.y ? 0u : game::kLiftCycleTicks / 2;
        const auto last = offset + game::kLiftDwellTicks - game::kLiftBoardTicks;
        grid.set_lift_tick(last);
        const auto boarding = game::find_path(grid, link->entry, link->exit);
        REQUIRE(boarding.size() == 2);
        CHECK(grid.is_link(boarding[0], boarding[1]));
        grid.set_lift_tick(last + 1);
        const auto ramp = game::find_path(grid, link->entry, link->exit);
        REQUIRE_FALSE(ramp.empty());
        CHECK(ramp.front() != link->entry);
    }
    CHECK(directions == 4);
}

TEST_CASE("a bot climbs or waits for the lift, rides it and walks off",
          "[nav][bot][traversal][moving]") {
    auto meshes = floor(10.0f);
    meshes.push_back(box({0, 1.5f, -3}, {8, 3, 6}));
    game::Traversal map;
    glm::vec3 start{0.25f, 0, 6.25f};
    glm::vec3 goal{0.25f, 3, -3.25f};
    std::uint32_t begin = 0;
    bool last_chance = false;
    SECTION("climb and mantle") {
        map.ladders.push_back({{0, 1.5f, 0.75f}, {1.5f, 3, 1}});
    }
    SECTION("lift up") {
        map.lifts.push_back({{0, -0.1f, 1.5f}, {2.4f, 0.2f, 2.4f}, {0, 2.9f, 1.5f}});
        begin = game::kLiftCycleTicks / 2;
    }
    SECTION("start on the last safe boarding tick and catch this trip") {
        map.lifts.push_back({{0, -0.1f, 1.5f}, {2.4f, 0.2f, 2.4f}, {0, 2.9f, 1.5f}});
        begin = game::kLiftDwellTicks - game::kLiftBoardTicks - 1;
        last_chance = true;
    }
    SECTION("lift down") {
        map.lifts.push_back({{0, -0.1f, 1.5f}, {2.4f, 0.2f, 2.4f}, {0, 2.9f, 1.5f}});
        std::swap(start, goal);
    }
    auto grid = game::build_nav_grid(meshes);
    game::add_traversal_links(grid, map);
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    game::install_lifts(world, map);
    if (last_chance) {
        const auto path = game::find_path(grid, start, goal);
        REQUIRE(path.size() >= 2);
        REQUIRE(grid.is_link(path[0], path[1]));
        start = path[0];
    }
    game::PlayerState state;
    state.position = start + glm::vec3{0, 0.05f, 0};
    eng::CharacterController controller{world, state.position};
    game::BotState bot;
    game::BotSenses senses;
    senses.navigation = &grid;
    senses.objective = goal;
    bool waited = false;
    bool rode = false;
    for (std::uint32_t tick = begin + 1; tick < begin + 2 * game::kLiftCycleTicks; ++tick) {
        senses.position = state.position;
        senses.on_ground = state.on_ground;
        grid.set_lift_tick(tick);
        const auto point =
            game::navigate(bot, grid, state.position, goal, {}, game::kTickSeconds, tick);
        senses.has_waypoint = point.has_value();
        if (point)
            senses.waypoint = *point;
        const auto command = game::decide(bot, senses, {}, game::kTickSeconds, tick);
        game::advance_player(state, command, game::kTickSeconds, controller, world, game::kMove,
                             map, tick);
        if (bot.route.crossing && !game::has_button(command, game::Button::Forward)) {
            waited |= std::abs(state.position.y - start.y) < 0.1f;
            rode |= state.position.y > 1 && state.position.y < 2;
        }
        if (glm::distance(state.position, goal) < 0.75f) {
            if (!map.lifts.empty()) {
                if (last_chance) {
                    CHECK(tick < game::kLiftCycleTicks / 2 + game::kLiftDwellTicks);
                } else {
                    CHECK(waited);
                }
                CHECK(rode);
            }
            return;
        }
    }
    CAPTURE(state.position.x, state.position.y, state.position.z);
    FAIL("bot did not reach the other floor");
}

TEST_CASE("a walk around an unwanted launch stays clear of the pad after smoothing",
          "[nav][bot][traversal]") {
    auto grid = game::build_nav_grid(floor(10.0f));
    const glm::vec3 from{-7.75f, 0.0f, 0.25f};
    const glm::vec3 goal{7.25f, 0.0f, 0.25f};
    game::Traversal traversal;
    traversal.pads.push_back(game::make_jump_pad({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 8.0f}));
    game::add_traversal_links(grid, traversal);
    const auto path = game::find_path(grid, from, goal);
    REQUIRE(path.size() > 1);
    require_legs_walkable(grid, from, path);
    CHECK(path.back() == goal);
}

TEST_CASE("bot commands reach each arena03 entrance and land at its exit",
          "[nav][bot][traversal][assets]") {
    const auto arena = test::load_arena("arena03.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    const auto& traversal = markers.traversal;
    auto grid = game::build_nav_grid(meshes);
    game::add_traversal_links(grid, traversal);
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    const auto run = [&](glm::vec3 entry, glm::vec3 goal, bool pad) {
        CAPTURE(entry.x, entry.z);
        game::PlayerState state;
        state.position = {entry.x, 0.1f, entry.z > 0.0f ? 13.0f : -13.0f};
        eng::CharacterController controller{world, state.position};
        game::BotState bot;
        game::BotConfig config;
        game::BotSenses senses;
        senses.objective = goal;
        bool launched = false;
        for (std::uint32_t tick = 0; tick < 180; ++tick) {
            senses.position = state.position;
            senses.on_ground = state.on_ground;
            const auto waypoint =
                game::navigate(bot, grid, state.position, goal, config, game::kTickSeconds, tick);
            senses.has_waypoint = waypoint.has_value();
            if (waypoint)
                senses.waypoint = *waypoint;
            const auto command = game::decide(bot, senses, config, game::kTickSeconds, tick);
            const auto event = game::advance_player(state, command, game::kTickSeconds, controller,
                                                    world, game::kMove, traversal);
            if (event.launched) {
                bot.pad_flight = true;
                launched = true;
            }
            if (event.exit_yaw || (launched && state.on_ground)) {
                CHECK(launched == pad);
                CHECK(glm::distance(state.position, goal) < 0.5f);
                return;
            }
        }
        FAIL("bot did not complete its shortcut");
    };
    REQUIRE(traversal.pads.size() == 2);
    for (const auto& pad : traversal.pads)
        run(pad.position, pad.target, true);
    REQUIRE(traversal.teleporters.size() == 1);
    const auto& gate = traversal.teleporters.front();
    run(gate.entry, gate.exit, false);
}

TEST_CASE("a teammate in one lane sends the next bot round the other side of the wall",
          "[nav][bot]") {
    Meshes meshes = floor(12.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 8.0f}));
    const auto grid = game::build_nav_grid(meshes);
    const glm::vec3 from{-7.75f, 0.0f, 0.25f};
    const glm::vec3 to{7.25f, 0.0f, 0.25f};
    const auto lead = game::find_path(grid, from, to);
    REQUIRE(lead.size() > 1);
    CHECK(lead.front().z > 4.0f);
    const auto flank = game::find_path(grid, from, to, lead);
    REQUIRE(flank.size() > 1);
    require_legs_walkable(grid, from, flank);
    CHECK(flank.front().z < -4.0f);
    CHECK(flank.back() == to);
}

TEST_CASE("cover is a short walk to a chest position hidden from the shooter's eye", "[nav][bot]") {
    Meshes meshes = floor(12.0f);
    meshes.push_back(box({2.0f, 2.0f, -2.0f}, {2.0f, 4.0f, 0.5f}));
    const auto grid = game::build_nav_grid(meshes);
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    const auto blocked = [&](glm::vec3 eye, glm::vec3 chest) {
        return world.raycast(eye, glm::normalize(chest - eye), glm::distance(eye, chest))
            .has_value();
    };
    const glm::vec3 threat{0.0f, 1.62f, -8.0f};
    const glm::vec3 position{0.0f};
    const glm::vec3 chest_offset{0.0f, 1.1f, 0.0f};
    REQUIRE_FALSE(blocked(threat, position + chest_offset));
    const auto cover = game::find_cover(grid, position, threat, blocked);
    REQUIRE(cover);
    CHECK(blocked(threat, *cover + chest_offset));
    CHECK(horizontal(position, *cover) <= 6.0f);
    require_legs_walkable(grid, position, {*cover});
}

TEST_CASE("cover search skips unreachable hiding places and stops on open ground", "[nav][bot]") {
    const glm::vec3 position{-2.0f, 0.0f, 0.0f};
    const glm::vec3 threat{-6.0f, 1.62f, 0.0f};
    Meshes meshes = floor(12.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 24.0f}));
    const auto grid = game::build_nav_grid(meshes);
    CHECK_FALSE(game::find_cover(grid, position, threat,
                                 [](glm::vec3, glm::vec3 chest) { return chest.x > 0.5f; }));
    int rays = 0;
    const auto exposed = [&](glm::vec3, glm::vec3) {
        ++rays;
        return false;
    };
    CHECK_FALSE(game::find_cover({}, position, threat, exposed));
    CHECK(rays == 0);
    CHECK_FALSE(game::find_cover(game::build_nav_grid(floor(20.0f)), position, threat, exposed));
    CHECK(rays > 0);
    CHECK(rays <= 48);
}

TEST_CASE("a wall is not walkable, nor is the agent's radius around it", "[nav]") {
    Meshes meshes = floor(10.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 10.0f}));  // faces at x = +-0.5
    const game::NavGrid grid = game::build_nav_grid(meshes);

    // Within 0.4 m of its face: not walkable.
    for (const float x : {0.75f, -0.75f}) {
        const auto cell = grid.cell_of({x, 0.0f, 0.0f});
        REQUIRE(cell);
        CHECK_FALSE(grid.walkable(*cell));
    }
    // Under it, the only floor is its top, four metres up.
    for (const float x : {0.25f, -0.25f}) {
        const auto cell = grid.cell_of({x, 0.0f, 0.0f});
        REQUIRE(cell);
        if (grid.walkable(*cell)) {
            CHECK(grid.floor_height(*cell) == Approx(4.0f).margin(1e-4f));
        }
    }
    // A radius and a bit away: walkable, and on the floor rather than the
    // wall's top.
    for (const float x : {1.25f, -1.25f}) {
        const auto cell = grid.cell_of({x, 0.0f, 0.0f});
        REQUIRE(cell);
        CHECK(grid.walkable(*cell));
        CHECK(grid.floor_height(*cell) == Approx(0.0f).margin(1e-4f));
    }
    // The wall's top is a floor of its own, metres above its neighbours and
    // in a region of its own: nothing routes onto it.
    const auto top = grid.cell_of({0.25f, 4.0f, 3.25f});
    REQUIRE(top);
    const auto beside = grid.cell_of({1.25f, 0.0f, 3.25f});
    REQUIRE(beside);
    if (grid.walkable(*top)) {
        CHECK(grid.floor_height(*top) == Approx(4.0f).margin(1e-4f));
        CHECK(grid.region(*top) != grid.region(*beside));
    }
}

TEST_CASE("a route goes round a wall, and every leg of it is walkable", "[nav]") {
    Meshes meshes = floor(15.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 16.0f}));  // z in [-8, 8]
    const game::NavGrid grid = game::build_nav_grid(meshes);

    const glm::vec3 from{-5.0f, 0.0f, 0.0f};
    const glm::vec3 to{5.0f, 0.0f, 0.0f};
    const auto path = game::find_path(grid, from, to);
    REQUIRE_FALSE(path.empty());
    CHECK(horizontal(path.back(), to) < grid.cell_size());
    require_legs_walkable(grid, from, path);

    // No point of it is inside the wall's band...
    for (const glm::vec3& point : path) {
        const bool in_band = std::abs(point.x) < 0.9f && std::abs(point.z) < 8.4f;
        CHECK_FALSE(in_band);
    }
    // ...and it is a real detour: round an end 8 m away, not through.
    CHECK(route_length(from, path) > 18.0f);
    // Pulled straight: a corner at the wall's end, not forty half-metre
    // steps.
    CHECK(path.size() <= 4);
}

TEST_CASE("the line between two cells knows about the wall between them", "[nav]") {
    Meshes meshes = floor(15.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 16.0f}));
    const game::NavGrid grid = game::build_nav_grid(meshes);

    const auto cell = [&](float x, float z) {
        const auto c = grid.cell_of({x, 0.0f, z});
        REQUIRE(c);
        REQUIRE(grid.walkable(*c));
        return *c;
    };
    CHECK_FALSE(game::straight_walk_clear(grid, cell(-3.0f, 0.0f), cell(3.0f, 0.0f)));
    CHECK_FALSE(game::straight_walk_clear(grid, cell(-3.0f, -5.0f), cell(3.0f, 5.0f)));
    CHECK(game::straight_walk_clear(grid, cell(-3.0f, 0.0f), cell(-3.0f, 9.0f)));
    CHECK(game::straight_walk_clear(grid, cell(-3.0f, -10.0f), cell(3.0f, -10.0f)));
    CHECK(game::straight_walk_clear(grid, cell(-3.0f, -10.0f), cell(3.0f, -12.0f)));
    // A cell is clear to itself, and a diagonal across open floor is clear.
    CHECK(game::straight_walk_clear(grid, cell(5.0f, 5.0f), cell(5.0f, 5.0f)));
    CHECK(game::straight_walk_clear(grid, cell(2.0f, 2.0f), cell(9.0f, 9.0f)));
}

TEST_CASE("a sealed room has no route in, and its own region", "[nav]") {
    Meshes meshes = floor(20.0f);
    // Four walls, 0.5 m thick, enclosing x, z in [-3, 3].
    meshes.push_back(box({0.0f, 2.0f, -3.25f}, {7.0f, 4.0f, 0.5f}));
    meshes.push_back(box({0.0f, 2.0f, 3.25f}, {7.0f, 4.0f, 0.5f}));
    meshes.push_back(box({-3.25f, 2.0f, 0.0f}, {0.5f, 4.0f, 7.0f}));
    meshes.push_back(box({3.25f, 2.0f, 0.0f}, {0.5f, 4.0f, 7.0f}));
    const game::NavGrid grid = game::build_nav_grid(meshes);

    const glm::vec3 outside{10.0f, 0.0f, 10.0f};
    const glm::vec3 inside{0.0f, 0.0f, 0.0f};
    CHECK(game::find_path(grid, outside, inside).empty());
    CHECK(game::find_path(grid, inside, outside).empty());
    CHECK_FALSE(game::find_path(grid, inside, {1.5f, 0.0f, -1.5f}).empty());
    CHECK_FALSE(game::find_path(grid, outside, {-10.0f, 0.0f, 5.0f}).empty());

    const auto in = game::nearest_walkable(grid, inside);
    const auto out = game::nearest_walkable(grid, outside);
    REQUIRE(in);
    REQUIRE(out);
    CHECK(grid.region(*in) != grid.region(*out));

    // Roaming from either side stays on that side.
    for (std::uint32_t seed = 0; seed < 50; ++seed) {
        const auto from_outside = game::random_walkable_point(grid, seed, outside);
        REQUIRE(from_outside);
        CHECK(grid.region(*game::nearest_walkable(grid, *from_outside)) == grid.region(*out));
        const auto from_inside = game::random_walkable_point(grid, seed, inside);
        REQUIRE(from_inside);
        CHECK(grid.region(*game::nearest_walkable(grid, *from_inside)) == grid.region(*in));
        CHECK(std::abs(from_inside->x) < 3.0f);
        CHECK(std::abs(from_inside->z) < 3.0f);
    }
}

TEST_CASE("a ramp joins the floor to a platform", "[nav]") {
    // arena01's centre platform and east ramp, to the metre.
    Meshes meshes = floor(20.0f);
    meshes.push_back(box({0.0f, 0.75f, 0.0f}, {6.0f, 1.5f, 6.0f}));
    meshes.push_back(box({4.8f, 0.65f, 0.0f}, {4.2f, 0.3f, 3.0f}, -16.0f));
    const game::NavGrid grid = game::build_nav_grid(meshes);

    const glm::vec3 on_floor{12.0f, 0.0f, 0.0f};
    const glm::vec3 on_platform{0.0f, 1.5f, 0.0f};
    const auto up = game::find_path(grid, on_floor, on_platform);
    REQUIRE_FALSE(up.empty());
    require_legs_walkable(grid, on_floor, up);
    CHECK(up.back().y == Approx(1.5f).margin(0.05f));
    // It climbs: the cells along the way pass through ramp heights.
    bool climbed = false;
    auto previous = *game::nearest_walkable(grid, on_floor);
    for (const glm::vec3& point : up) {
        const auto cell = *grid.cell_of(point);
        // Walk the leg cell by cell and look at the heights.
        const int steps = std::max(std::abs(cell.x - previous.x), std::abs(cell.y - previous.y));
        for (int i = 1; i <= steps; ++i) {
            const glm::ivec2 at{previous.x + (cell.x - previous.x) * i / steps,
                                previous.y + (cell.y - previous.y) * i / steps};
            if (grid.walkable(at) && grid.floor_height(at) > 0.3f && grid.floor_height(at) < 1.3f) {
                climbed = true;
            }
        }
        previous = cell;
    }
    CHECK(climbed);
    // And back down the same way.
    const auto down = game::find_path(grid, on_platform, on_floor);
    REQUIRE_FALSE(down.empty());
    require_legs_walkable(grid, on_platform, down);
    CHECK(down.back().y == Approx(0.0f).margin(0.05f));

    // The platform's other sides are lips, not routes: a point just beyond
    // the west edge is reached by the ramp, not by stepping off.
    const glm::vec3 west_of_platform{-6.0f, 0.0f, 0.0f};
    const auto west = game::find_path(grid, on_platform, west_of_platform);
    REQUIRE_FALSE(west.empty());
    CHECK(route_length(on_platform, west) > 12.0f);
    // One region: the platform is part of the floor's world.
    CHECK(grid.region(*game::nearest_walkable(grid, on_platform)) ==
          grid.region(*game::nearest_walkable(grid, on_floor)));
}

TEST_CASE("a step within the controller's reach is walked over", "[nav]") {
    Meshes meshes = floor(10.0f);
    meshes.push_back(box({0.0f, 0.15f, 0.0f}, {4.0f, 0.3f, 4.0f}));  // 0.3 m high
    const game::NavGrid grid = game::build_nav_grid(meshes);
    const auto on_step = grid.cell_of({0.25f, 0.3f, 0.25f});
    REQUIRE(on_step);
    CHECK(grid.walkable(*on_step));
    CHECK(grid.floor_height(*on_step) == Approx(0.3f).margin(1e-4f));
    const auto path = game::find_path(grid, {-6.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f});
    REQUIRE(path.size() == 1);  // straight over it
    // A 1.2 m crate, the arenas' cover height, is not stepped onto.
    meshes.push_back(box({0.0f, 0.6f, -6.0f}, {2.0f, 1.2f, 2.0f}));
    const game::NavGrid with_crate = game::build_nav_grid(meshes);
    const auto crate_top = with_crate.cell_of({0.25f, 1.2f, -6.0f});
    REQUIRE(crate_top);
    const auto beside_crate = with_crate.cell_of({3.0f, 0.0f, -6.0f});
    REQUIRE(beside_crate);
    CHECK(with_crate.walkable(*beside_crate));
    if (with_crate.walkable(*crate_top)) {
        CHECK(with_crate.region(*crate_top) != with_crate.region(*beside_crate));
    }
}

TEST_CASE("nearest_walkable steps out of the wall band and keeps its height", "[nav]") {
    Meshes meshes = floor(20.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 10.0f}));
    meshes.push_back(box({10.0f, 0.75f, 0.0f}, {6.0f, 1.5f, 6.0f}));  // platform, x in [7, 13]
    const game::NavGrid grid = game::build_nav_grid(meshes);

    // Pressed against the wall: the nearest cell is off it, on the floor.
    const auto beside_wall = game::nearest_walkable(grid, {0.6f, 0.0f, 0.0f});
    REQUIRE(beside_wall);
    const glm::vec3 center = grid.center_of(*beside_wall);
    CHECK(center.x >= 0.9f);
    CHECK(center.y == Approx(0.0f).margin(1e-4f));
    CHECK(horizontal(center, {0.6f, 0.0f, 0.0f}) < 1.0f);

    // At the platform's edge: the platform, not the floor 1.5 m below that is
    // as close sideways.
    const auto at_edge = game::nearest_walkable(grid, {7.1f, 1.5f, 0.0f});
    REQUIRE(at_edge);
    CHECK(grid.floor_height(*at_edge) == Approx(1.5f).margin(1e-4f));

    // Off the grid altogether still finds the edge of the world.
    const auto far = game::nearest_walkable(grid, {100.0f, 0.0f, 0.0f});
    REQUIRE(far);
    CHECK(grid.center_of(*far).x > 19.0f);
    // Too far from anything walkable at its own height: nothing. The wall's
    // top is within reach sideways, and four metres up.
    CHECK_FALSE(game::nearest_walkable(grid, {0.0f, 0.0f, 0.0f}, 0.4f));
    CHECK_FALSE(game::nearest_walkable(grid, {0.0f, 0.0f, 0.0f}, 0.6f));
}

TEST_CASE("routes are a function of their inputs", "[nav]") {
    Meshes meshes = floor(15.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 16.0f}));
    meshes.push_back(box({6.0f, 1.5f, 6.0f}, {2.0f, 3.0f, 2.0f}));
    const game::NavGrid grid = game::build_nav_grid(meshes);
    const game::NavGrid again = game::build_nav_grid(meshes);
    const glm::vec3 from{-9.0f, 0.0f, 3.0f};
    const glm::vec3 to{9.0f, 0.0f, 9.0f};
    const auto a = game::find_path(grid, from, to);
    const auto b = game::find_path(again, from, to);
    REQUIRE_FALSE(a.empty());
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i] == b[i]);
    }
    // Different seeds roam to different places, the same seed to the same.
    const auto p1 = game::random_walkable_point(grid, 1, from);
    const auto p2 = game::random_walkable_point(grid, 2, from);
    const auto p1_again = game::random_walkable_point(grid, 1, from);
    REQUIRE(p1);
    REQUIRE(p2);
    CHECK(*p1 == *p1_again);
    CHECK(*p1 != *p2);
}

TEST_CASE("triangle_intersects_box", "[nav]") {
    const glm::vec3 center{0.0f, 0.0f, 0.0f};
    const glm::vec3 half{1.0f, 1.0f, 1.0f};
    // Through the middle.
    CHECK(game::triangle_intersects_box({-2.0f, 0.0f, -2.0f}, {2.0f, 0.0f, -2.0f},
                                        {0.0f, 0.0f, 2.0f}, center, half));
    // A huge triangle whose plane passes through the box: the box is well
    // inside the triangle's extent, so no vertex is in the box.
    CHECK(game::triangle_intersects_box({-50.0f, 0.3f, -50.0f}, {50.0f, 0.3f, -50.0f},
                                        {0.0f, 0.3f, 50.0f}, center, half));
    // The same plane, above the box.
    CHECK_FALSE(game::triangle_intersects_box({-50.0f, 1.5f, -50.0f}, {50.0f, 1.5f, -50.0f},
                                              {0.0f, 1.5f, 50.0f}, center, half));
    // Beside the box, overlapping in two axes but not the third.
    CHECK_FALSE(game::triangle_intersects_box({3.0f, -5.0f, -5.0f}, {3.0f, 5.0f, -5.0f},
                                              {3.0f, 0.0f, 5.0f}, center, half));
    // Clipping a corner: the triangle's plane cuts the corner off.
    CHECK(game::triangle_intersects_box({1.5f, 0.0f, 0.0f}, {0.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 1.5f},
                                        center, half));
    // Just missing that corner.
    CHECK_FALSE(game::triangle_intersects_box({3.2f, 0.0f, 0.0f}, {0.0f, 3.2f, 0.0f},
                                              {0.0f, 0.0f, 3.2f}, center, half));
}

constexpr const char* kArenas[] = {
    "arena01.glb", "arena02.glb", "arena03.glb",  "arena04.glb", "breakwater.glb", "twinspan.glb",
    "drydock.glb", "dust2.glb",   "nuketown.glb", "mirage.glb",  "pool.glb",       "coldstore.glb"};

TEST_CASE("every shipped spawn has a floor and room for a standing player",
          "[nav][assets][arena][movement]") {
    for (const std::string name : kArenas) {
        INFO(name);
        const auto arena = test::load_arena(name);
        REQUIRE(arena);
        const auto& [meshes, markers] = *arena;
        REQUIRE_FALSE(markers.spawns.empty());
        eng::PhysicsWorld world;
        game::add_map_collision(world, meshes);
        const eng::CharacterController player{world, markers.spawns.front()};
        const auto grid = game::build_nav_grid(meshes);
        for (const auto& spawn : markers.spawns) {
            CAPTURE(spawn.x, spawn.y, spawn.z);
            // Pathfinding can snap out of a solid. Check the exact cell, then
            // sweep the standing capsule as the player drops onto the floor.
            const auto cell = grid.cell_of(spawn);
            REQUIRE(cell);
            REQUIRE(grid.walkable(*cell));
            const auto ground =
                world.movement_raycast(spawn, {0, -1, 0}, player.config().step_height);
            REQUIRE(ground);
            CHECK(grid.floor_height(*cell) == Approx(ground->position.y).margin(0.01f));
            CHECK(player.standing_path_clear(world, spawn, ground->position));
            CHECK(game::has_standing_headroom(spawn, world));
        }
    }
}

void require_enclosed_arena(const std::string& name, glm::vec2 half_extent) {
    INFO(name);
    auto arena = test::load_arena(name);
    REQUIRE(arena);
    auto& meshes = arena->first;
    const game::NavParams params;
    const auto grid = game::build_nav_grid(meshes, params);
    REQUIRE_FALSE(grid.empty());
    for (const auto index : grid.walkable_cells()) {
        const auto p = grid.center_of(grid.cell_at_index(index));
        REQUIRE(std::abs(p.x) + params.agent_radius <= half_extent.x);
        REQUIRE(std::abs(p.z) + params.agent_radius <= half_extent.y);
    }

    // A missing clip can be hidden by a wall or by the floor ending there.
    // Probe just the clips along all four edges at the grid's resolution.
    std::erase_if(meshes, [](const auto& mesh) { return !mesh.player_clip; });
    eng::PhysicsWorld clips;
    game::add_map_collision(clips, meshes);
    const float step = grid.cell_size();
    for (const float sign : {-1.0f, 1.0f}) {
        for (float z = -half_extent.y + step * 0.5f; z < half_extent.y; z += step) {
            CAPTURE(sign, z);
            REQUIRE(
                clips.movement_raycast({sign * (half_extent.x - 1.0f), 1, z}, {sign, 0, 0}, 2.0f));
        }
        for (float x = -half_extent.x + step * 0.5f; x < half_extent.x; x += step) {
            CAPTURE(sign, x);
            REQUIRE(
                clips.movement_raycast({x, 1, sign * (half_extent.y - 1.0f)}, {0, 0, sign}, 2.0f));
        }
    }
}

TEST_CASE("kit maps keep walkable cells behind a continuous perimeter of player clips",
          "[nav][assets][arena][movement]") {
    require_enclosed_arena("breakwater.glb", {34.0f, 26.0f});
    require_enclosed_arena("twinspan.glb", {38.0f, 30.0f});
    require_enclosed_arena("drydock.glb", {38.0f, 30.0f});
    require_enclosed_arena("dust2.glb", {42.0f, 40.32f});
    require_enclosed_arena("mirage.glb", {46.2f, 40.04f});
    require_enclosed_arena("depot.glb", {12.0f, 8.0f});
    require_enclosed_arena("coldstore.glb", {24.0f, 20.0f});
}

TEST_CASE("The Depot gate connects both window landings to the eight player starts",
          "[nav][assets][arena][zombies]") {
    const auto arena = test::load_arena("depot.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    auto grid = game::build_nav_grid(meshes);
    const auto standing = [&](glm::vec3 feet) {
        const auto cell = grid.cell_of(feet);
        REQUIRE(cell);
        CHECK(grid.walkable(*cell));
        CHECK(grid.floor_height(*cell) == Approx(0.0f).margin(0.01f));
    };
    for (const auto& spawn : map.zombie_spawns)
        standing(spawn.position);
    for (const auto& start : map.spawns)
        standing(start);
    for (const auto& window : map.windows) {
        const auto landing = window.position + 1.25f * window.inward;
        standing(landing);
        game::block_zombie_routes(grid, map, 0, 0);
        CHECK(game::find_path(grid, landing, map.spawns.front()).empty() == (window.area != 0));
        game::block_zombie_routes(grid, map, 0, 1);
        for (const auto& start : map.spawns) {
            const auto route = game::find_path(grid, landing, start);
            REQUIRE_FALSE(route.empty());
            require_legs_walkable(grid, landing, route);
        }
    }
}

TEST_CASE("each Cold Store window joins the start room only through its paid route",
          "[nav][assets][arena][zombies][coldstore]") {
    const auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    REQUIRE_FALSE(map.spawns.empty());
    REQUIRE(map.barriers.size() == 4);
    REQUIRE_FALSE(map.windows.empty());
    auto grid = game::build_nav_grid(meshes);
    const auto start = grid.cell_of(map.spawns.front());
    REQUIRE(start);

    // Dispatch opens into Sorter. Freight and Brine branch off Sorter
    // independently, and Brine leads to Plant and its upper storey.
    constexpr std::array<std::uint16_t, 5> needed{0, 1, 3, 5, 13};
    for (std::uint16_t mask = 0; mask < 16; ++mask) {
        CAPTURE(mask);
        game::block_zombie_routes(grid, map, 0, mask);
        const auto origin = grid.region(*start);
        REQUIRE(origin != 0);
        for (const auto& spawn : map.spawns) {
            const auto cell = grid.cell_of(spawn);
            REQUIRE(cell);
            REQUIRE(grid.region(*cell) == origin);
        }
        for (const auto& window : map.windows) {
            CAPTURE(window.area, window.position.x, window.position.y, window.position.z);
            REQUIRE(window.area < needed.size());
            const auto landing = window.position + 1.25f * window.inward;
            const auto cell = grid.cell_of(landing);
            REQUIRE(cell);
            REQUIRE(grid.walkable(*cell));
            CHECK(grid.floor_height(*cell) == Approx(landing.y).margin(0.01f));
            const auto gates = needed[window.area];
            const bool connected = (mask & gates) == gates;
            CHECK((grid.region(*cell) == origin) == connected);
            const auto route = game::find_path(grid, landing, map.spawns.front());
            REQUIRE(route.empty() == !connected);
            if (connected)
                require_legs_walkable(grid, landing, route);
        }
    }
}

TEST_CASE("Cold Store gates can be bought in sequence and both packing lines have loops",
          "[nav][assets][arena][zombies][coldstore]") {
    const auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    REQUIRE(map.barriers.size() == 4);
    REQUIRE_FALSE(map.spawns.empty());
    auto grid = game::build_nav_grid(meshes);
    const auto start = grid.cell_of(map.spawns.front());
    REQUIRE(start);

    eng::PhysicsWorld world;
    game::ZombieBarrierCollision gates;
    gates.install(world, map);
    game::add_map_collision(world, meshes);
    game::ZombieEconomy economy;
    economy.boards.fill(game::kWindowBoards);
    for (std::size_t i = 0; i < map.barriers.size(); ++i) {
        CAPTURE(i);
        game::block_zombie_routes(grid, map, 0, economy.opened);
        const auto reachable = grid.region_cells(grid.region(*start));
        REQUIRE(std::any_of(reachable.begin(), reachable.end(), [&](std::size_t index) {
            const auto at = grid.center_of(grid.cell_at_index(index));
            const auto target = game::zombie_target(map, economy, at, map.barriers[i].center - at);
            return target.kind == game::ZombieUse::Barrier && target.index == i &&
                   game::zombie_sight(world, at, target);
        }));
        economy.opened |= static_cast<std::uint16_t>(1u << i);
        gates.apply(world, economy.opened);
    }
    game::block_zombie_routes(grid, map, 0, economy.opened);

    // Four clear sides around a solid island give the horde two ways
    // around it, even if the player stops in the opposite corner.
    const auto loop = [&](float left, float right, float north, float south) {
        const glm::vec3 corners[] = {
            {left, 0, north}, {right, 0, north}, {right, 0, south}, {left, 0, south}};
        std::array<game::NavCell, 4> cells;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            const auto cell = grid.cell_of(corners[i]);
            REQUIRE(cell);
            REQUIRE(grid.region(*cell) == grid.region(*start));
            cells[i] = *cell;
        }
        for (std::size_t i = 0; i < cells.size(); ++i) {
            CHECK(game::straight_walk_clear(grid, cells[i], cells[(i + 1) % cells.size()]));
            CHECK_FALSE(game::straight_walk_clear(grid, cells[i], cells[(i + 2) % cells.size()]));
        }
    };
    loop(-5, 5, 4, 12);   // Sorter
    loop(10, 18, -8, 6);  // Freight
}

TEST_CASE("Nuketown clips follow the angled yards and the end of the street",
          "[nav][assets][arena][movement]") {
    auto arena = test::load_arena("nuketown.glb");
    REQUIRE(arena);
    auto& meshes = arena->first;
    std::erase_if(meshes, [](const auto& mesh) { return !mesh.player_clip; });
    eng::PhysicsWorld clips;
    game::add_map_collision(clips, meshes);

    // Clockwise corners in the supplied plan. A bounding rectangle would allow
    // players to walk around a fence via the space between the two yards.
    constexpr glm::vec2 outline[] = {
        {201, 1104},  {292, 850},  {343, 869},   {398, 716},   {776, 855},   {872, 790},
        {881, 811},   {1029, 746}, {1191, 815},  {1203, 790},  {1280, 822},  {1639, 726},
        {1701, 928},  {1757, 914}, {1829, 1127}, {1259, 1278}, {1248, 1239}, {1159, 1263},
        {1159, 1419}, {910, 1419}, {910, 1281},  {793, 1241},  {774, 1294}};
    const auto world = [](glm::vec2 pixel) {
        return glm::vec3{(pixel.x - 1024.0f) * 0.06f, 1.0f, (pixel.y - 1068.0f) * 0.06f};
    };
    auto start = world(outline[std::size(outline) - 1]);
    const float step = game::NavParams{}.cell_size;
    for (const auto corner : outline) {
        const auto end = world(corner);
        const auto along = glm::normalize(end - start);
        const glm::vec3 out{along.z, 0.0f, -along.x};
        for (float d = step * 0.5f; d < glm::distance(start, end); d += step) {
            const auto edge = start + d * along;
            CAPTURE(edge.x, edge.z);
            REQUIRE(clips.movement_raycast(edge - out, out, 2.0f));
        }
        start = end;
    }
}

TEST_CASE("Nuketown keeps the truck crossing, upstairs sightline and pickups accessible",
          "[nav][assets][arena]") {
    const auto arena = test::load_arena("nuketown.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    const auto grid = game::build_nav_grid(meshes);
    const auto west = grid.cell_of({-0.9f, 0, -2.16f});
    const auto east = grid.cell_of({4.9f, 0, -3.71f});
    REQUIRE(west);
    REQUIRE(east);
    CHECK(game::straight_walk_clear(grid, *west, *east));

    REQUIRE_FALSE(markers.spawns.empty());
    const auto spawn = grid.cell_of(markers.spawns.front());
    REQUIRE(spawn);
    const auto region = grid.region(*spawn);
    REQUIRE(region != 0);
    const auto check_floor = [&](glm::vec3 feet) {
        CAPTURE(feet.x, feet.y, feet.z);
        const auto cell = grid.cell_of(feet);
        REQUIRE(cell);
        CHECK(grid.region(*cell) == region);
        CHECK(grid.floor_height(*cell) == Approx(feet.y).margin(0.01f));
    };
    check_floor({2.01f, 0.2f, -2.94f});  // the truck bed
    for (const auto& item : markers.pickups)
        check_floor(item.position);
    for (const auto& hill : markers.objectives.hills) {
        check_floor(hill);
        if (hill.y > 0.0f)
            check_floor({hill.x, 0.0f, hill.z});  // ground floor beneath each upper room
    }

    // The bus provides hard cover at street level. The upstairs front windows
    // can still see each other over the vehicles.
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    CHECK(world.raycast({-5, game::kMove.eye_height, 8}, {1, 0, 0}, 6.0f));
    constexpr float eye = 3.6f + game::kMove.eye_height;
    const glm::vec3 yellow{-12, eye, -3.87f};
    const glm::vec3 aqua{15, eye, 4.35f};
    CHECK_FALSE(world.raycast(yellow, glm::normalize(aqua - yellow), glm::distance(yellow, aqua)));
}

TEST_CASE("Pool's solid perimeter follows the north bay and both locker rooms",
          "[nav][assets][arena][pool][movement]") {
    const auto arena = test::load_arena("pool.glb");
    REQUIRE(arena);
    eng::PhysicsWorld world;
    game::add_map_collision(world, arena->first);
    // A rocket jump cannot carry a player up through the open skylights.
    for (const auto x : {-18.0f, 0.0f, 18.0f})
        REQUIRE(world.movement_raycast({x, 4, 0}, {0, 1, 0}, 3.0f));
    // Probe the inside faces at standing and jumping height, including the
    // two short returns where the plunge pool projects past the locker rooms.
    const std::array<glm::vec2, 8> walls{{
        {-21, -13.5f},
        {-7, -13.5f},
        {-7, -18.5f},
        {7, -18.5f},
        {7, -13.5f},
        {21, -13.5f},
        {21, 18.5f},
        {-21, 18.5f},
    }};
    auto from = walls.back();
    for (const auto& to : walls) {
        const auto along = glm::normalize(to - from);
        const glm::vec3 out{along.y, 0.0f, -along.x};
        for (float d = 0.25f; d < glm::distance(from, to); d += 0.5f) {
            const auto p = from + d * along;
            for (const float height : {1.0f, 3.0f}) {
                CAPTURE(p.x, p.y, height);
                const glm::vec3 face{p.x, height, p.y};
                REQUIRE(world.movement_raycast(face - 0.25f * out, out, 0.5f));
            }
        }
        from = to;
    }
}

TEST_CASE("Pool connects both basins, locker rooms and the south passage",
          "[nav][assets][arena][pool][markers]") {
    const auto arena = test::load_arena("pool.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    REQUIRE(markers.flags_present.all());
    REQUIRE(markers.points_present.all());
    REQUIRE(markers.sites_present.all());
    REQUIRE_FALSE(markers.pickups.empty());
    REQUIRE_FALSE(markers.spawns.empty());
    const auto grid = game::build_nav_grid(meshes);
    const auto spawn = grid.cell_of(markers.spawns.front());
    REQUIRE(spawn);
    REQUIRE(grid.walkable(*spawn));
    // Inspect exact cells. A path to the nearest walkable tile could leave
    // an inaccessible pickup or a sealed basin on the other side of a wall.
    const auto reachable = [&](glm::vec3 p) {
        CAPTURE(p.x, p.y, p.z);
        const auto cell = grid.cell_of(p);
        REQUIRE(cell);
        REQUIRE(grid.region(*cell) == grid.region(*spawn));
        CHECK(grid.floor_height(*cell) == Approx(p.y).margin(0.01f));
        return *cell;
    };
    for (const auto& pickup : markers.pickups)
        reachable(pickup.position);
    CHECK(markers.objectives.points[1] == glm::vec3(-1.0f, -1.2f, 1.5f));
    reachable(markers.objectives.points[1]);
    reachable({-3.0f, -0.3f, -15.5f});
    for (const float x : {-12.0f, 12.0f}) {
        reachable({x, 0, -2});
        reachable({x, 0, 2});
    }
    const auto west = reachable({-12, 0, 17});
    const auto east = reachable({12, 0, 17});
    CHECK(game::straight_walk_clear(grid, west, east));
}

TEST_CASE("a player can walk out of either end of Pool's deep basin without jumping",
          "[assets][arena][pool][movement]") {
    const auto arena = test::load_arena("pool.glb");
    REQUIRE(arena);
    eng::PhysicsWorld world;
    game::add_map_collision(world, arena->first);
    for (const auto button : {game::Button::Forward, game::Button::Back}) {
        CAPTURE(button);
        game::PlayerState state;
        state.position = {-3.0f, -1.1f, 1.5f};
        eng::CharacterController controller{world, state.position};
        game::InputCommand command;
        game::set_button(command, button, true);
        for (int tick = 0; tick < 100; ++tick)
            game::advance_player(state, command, game::kTickSeconds, controller, world);
        CHECK(state.on_ground);
        CHECK(state.position.y == Approx(0.0f).margin(0.02f));
        CHECK(
            (button == game::Button::Forward ? state.position.z < -5.0f : state.position.z > 8.0f));
    }
}

TEST_CASE("both storeys are reachable where they overlap on the two-storey kit maps",
          "[nav][assets][arena]") {
    for (const std::string name : {"twinspan.glb", "drydock.glb", "dust2.glb", "coldstore.glb"}) {
        INFO(name);
        const auto arena = test::load_arena(name);
        REQUIRE(arena);
        const auto& [meshes, markers] = *arena;
        REQUIRE_FALSE(markers.spawns.empty());
        const auto grid = game::build_nav_grid(meshes);
        const auto spawn = grid.cell_of(markers.spawns.front());
        REQUIRE(spawn);
        const auto region = grid.region(*spawn);
        REQUIRE(region != 0);

        // Count only columns with two floors in the spawn region. A roof or
        // a prop with a flat top but no stairs doesn't count.
        std::size_t overlap = 0;
        for (const auto index : grid.region_cells(region)) {
            const auto p = grid.center_of(grid.cell_at_index(index));
            if (name == "twinspan.glb") {
                // Mirror every reachable surface, including the ramps.
                INFO("cell " << p.x << ", " << p.y << ", " << p.z);
                const auto opposite = grid.cell_of({-p.x, p.y, p.z});
                REQUIRE(opposite);
                REQUIRE(grid.region(*opposite) == region);
                REQUIRE(grid.floor_height(*opposite) == Approx(p.y).margin(0.01f));
            }
            if (std::abs(p.y - 4.2f) > 0.01f)
                continue;
            const auto below = grid.cell_of({p.x, 0.0f, p.z});
            if (below && grid.region(*below) == region &&
                std::abs(grid.floor_height(*below)) < 0.01f)
                ++overlap;
        }
        std::cout << name << " walkable on both storeys in " << overlap << " columns\n";
        CHECK(overlap > 0);
    }
}

void require_defender_lead(const std::string& name) {
    INFO(name);
    const auto arena = test::load_arena(name);
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    REQUIRE(markers.flags_present.all());
    REQUIRE(markers.sites_present.all());
    const auto grid = game::build_nav_grid(meshes);
    const auto& bases = markers.objectives.bases;
    for (std::size_t i = 0; i < markers.sites.size(); ++i) {
        const char site = i == 0 ? 'A' : 'B';
        CAPTURE(site);
        std::vector<float> attack;
        std::vector<float> defence;
        for (const auto& spawn : markers.spawns) {
            CAPTURE(spawn.x, spawn.z);
            // ServerGame::pick_spawn uses the nearer base. Attackers keep
            // flag_a after the side swap. A tie would allow either side.
            const float a = glm::distance(spawn, bases[0]);
            const float b = glm::distance(spawn, bases[1]);
            REQUIRE(a != b);
            const auto path = game::find_path(grid, spawn, markers.sites[i]);
            REQUIRE_FALSE(path.empty());
            (a < b ? attack : defence).push_back(route_length(spawn, path));
        }
        REQUIRE(attack.size() == game::kMaxPlayers / 2);
        REQUIRE(defence.size() == game::kMaxPlayers / 2);
        // Sustained sprint on the horizontal legs of the bot's nav route.
        const auto report = [&](const char* side, const std::vector<float>& distances) {
            constexpr float speed = game::kMove.max_speed * game::kMove.sprint_multiplier;
            const auto range = std::ranges::minmax(distances);
            std::cout << name << ' ' << site << ' ' << side << ": " << range.min << '-' << range.max
                      << " m, " << range.min / speed << '-' << range.max / speed << " s\n";
            return range;
        };
        const auto attackers = report("attackers", attack);
        const auto defenders = report("defenders", defence);
        CHECK(defenders.max < attackers.min);
    }
}

TEST_CASE("every Drydock defender can beat the fastest attacker to either bomb site",
          "[nav][assets][arena][search]") {
    require_defender_lead("drydock.glb");
}

TEST_CASE("every Dust II defender can beat the fastest attacker to either bomb site",
          "[nav][assets][arena][search]") {
    require_defender_lead("dust2.glb");
}

TEST_CASE("Dust II keeps two approaches to each site and a clear Long A sightline",
          "[nav][assets][arena][search]") {
    const auto arena = test::load_arena("dust2.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    auto grid = game::build_nav_grid(meshes);
    const auto start = markers.objectives.bases[0];
    // Temporary gates span the two ramps to A and the tunnel and Mid exits to B.
    // Close both first so a route around a misplaced gate cannot pass this test.
    const game::Breakable gates[] = {
        {game::BreakKind::Crate, {29.61f, 3, -23.73f}, {0.5f, 6, 6}},       // Long
        {game::BreakKind::Crate, {0.63f, 3, 7.56f}, {5, 6, 0.5f}},          // Short
        {game::BreakKind::Crate, {-32.55f, 1.5f, -7.56f}, {7, 3, 0.5f}},    // Upper Tunnels
        {game::BreakKind::Crate, {-19.74f, 1.5f, -25.83f}, {0.5f, 3, 14}},  // B Doors and Window
    };
    grid.block_breakables(gates, 0);
    for (const auto& site : markers.sites)
        CHECK(game::find_path(grid, start, site).empty());
    for (const auto open : {0b0101u, 0b1010u}) {
        grid.block_breakables(gates, open);
        for (const auto& site : markers.sites) {
            CAPTURE(open, site.x);
            const auto route = game::find_path(grid, start, site);
            REQUIRE_FALSE(route.empty());
            require_legs_walkable(grid, start, route);
            CHECK(glm::distance(route.back(), site) <= grid.cell_size());
        }
    }

    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    const glm::vec3 eye{33.39f, game::kMove.eye_height, 16.38f};
    CHECK_FALSE(world.raycast(eye, {0, 0, -1}, 40.74f));
}

TEST_CASE("every Nuketown defender can beat the fastest attacker to either bomb site",
          "[nav][assets][arena][search]") {
    require_defender_lead("nuketown.glb");
}

TEST_CASE("every Mirage defender can beat the fastest attacker to either bomb site",
          "[nav][assets][arena][search]") {
    require_defender_lead("mirage.glb");
}

TEST_CASE("Mirage connects Underpass below Short and the raised approaches to both sites",
          "[nav][assets][arena][search]") {
    const auto arena = test::load_arena("mirage.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    const auto grid = game::build_nav_grid(meshes);
    const auto start = markers.objectives.bases[0];
    // Probe the actual floors. A nearby walkable cell could be on the far side
    // of a wall, and a route to the surface above a tunnel doesn't test it.
    constexpr float upper = 3.6f;
    const glm::vec3 positions[] = {
        {-8.25f, 0, -24.2f},      {-8.25f, upper, -24.2f},   // Underpass and Short
        {-8.25f, 0, -14.85f},     {-8.25f, upper, -14.85f},  // Mid end of the crossing
        {-16.5f, upper, -35.53f},                            // Apartments
        {-12.1f, upper, -6.05f},                             // Window
        {25.3f, upper, 25.85f},                              // Palace
        {22, 0, 15.4f},                                      // A Ramp
    };
    for (const auto& p : positions) {
        CAPTURE(p.x, p.y, p.z);
        const auto cell = grid.cell_of(p);
        REQUIRE(cell);
        REQUIRE(grid.walkable(*cell));
        CHECK(grid.floor_height(*cell) == Approx(p.y).margin(0.01f));
        const auto path = game::find_path(grid, start, p);
        REQUIRE_FALSE(path.empty());
        require_legs_walkable(grid, start, path);
        CHECK(glm::distance(path.back(), p) <= grid.cell_size());
    }
}

TEST_CASE("every spawn can reach every objective on the shipped arenas",
          "[nav][assets][arena][ctf][dom][search][hardpoint]") {
    for (const std::string name : kArenas) {
        INFO(name);
        const auto arena = test::load_arena(name);
        REQUIRE(arena);
        const auto& [meshes, markers] = *arena;
        REQUIRE_FALSE(markers.spawns.empty());
        const game::NavGrid grid = game::build_nav_grid(meshes);
        const auto check_goal = [&](glm::vec3 goal) {
            INFO("goal " << goal.x << ", " << goal.y << ", " << goal.z);
            for (const auto& spawn : markers.spawns) {
                INFO("spawn " << spawn.x << ", " << spawn.y << ", " << spawn.z);
                const auto route = game::find_path(grid, spawn, goal);
                REQUIRE_FALSE(route.empty());
                require_legs_walkable(grid, spawn, route);
                CHECK(glm::distance(route.back(), goal) <= grid.cell_size());
            }
        };
        const auto check_goals = [&](const auto& goals, const auto& present) {
            for (std::size_t i = 0; i < goals.size(); ++i) {
                if (present[i])
                    check_goal(goals[i]);
            }
        };
        check_goals(markers.objectives.bases, markers.flags_present);
        check_goals(markers.objectives.points, markers.points_present);
        check_goals(markers.sites, markers.sites_present);
        if (name == "coldstore.glb")
            REQUIRE(markers.objectives.hills.empty());
        else
            REQUIRE(markers.objectives.hills.size() >= 2);
        for (const auto& hill : markers.objectives.hills)
            check_goal(hill);
    }
}

TEST_CASE("every spawn of every shipped arena can reach every other", "[nav][assets][arena]") {
    for (const std::string name : kArenas) {
        INFO(name);
        const auto arena = test::load_arena(name);
        REQUIRE(arena);
        const auto& [meshes, markers] = *arena;
        const auto& spawns = markers.spawns;
        const auto seats = name == "coldstore.glb" ? game::kMaxZombiePlayers : game::kMaxPlayers;
        REQUIRE(spawns.size() == seats);
        const game::NavGrid grid = game::build_nav_grid(meshes);
        REQUIRE_FALSE(grid.empty());
        // Most of the arena is floor: a grid that eroded it all away would
        // still "connect" spawns that all snapped to nothing.
        CHECK(grid.walkable_count() > 2000);
        for (std::size_t i = 0; i < spawns.size(); ++i) {
            CAPTURE(i);
            // Pathfinding can snap a bad start to nearby floor. Check the
            // actual cell and the clearance between players before routing.
            const auto cell = grid.cell_of(spawns[i]);
            REQUIRE(cell);
            REQUIRE(grid.walkable(*cell));
            CHECK(spawns[i].y == Approx(grid.floor_height(*cell) + 0.1f).margin(0.01f));
            for (std::size_t j = 0; j < spawns.size(); ++j) {
                if (i == j) {
                    continue;
                }
                INFO("spawn " << i << " -> spawn " << j);
                CHECK(horizontal(spawns[i], spawns[j]) >= 2.0f);
                const auto path = game::find_path(grid, spawns[i], spawns[j]);
                REQUIRE_FALSE(path.empty());
                require_legs_walkable(grid, spawns[i], path);
                CHECK(horizontal(path.back(), spawns[j]) < 2.0f);
                // A spawn on a gallery is reached up a ramp, so the route
                // ends at gallery height, not on the floor beneath it.
                CHECK(path.back().y == Approx(spawns[j].y - 0.1f).margin(0.25f));
            }
        }
    }
}

}  // namespace
