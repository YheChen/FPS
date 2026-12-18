#include "game/shared/nav.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "tests/game/boxes.h"

namespace {

using test::box;

// The endpoints are cell centres directly above one another. Even after
// straightening the path, the turn at the foot of the stairs must survive.
void require_stair_route(const game::NavGrid& grid, glm::vec3 from, glm::vec3 to, float foot_x) {
    auto previous = grid.cell_of(from);
    const auto goal = grid.cell_of(to);
    REQUIRE(previous);
    REQUIRE(goal);
    CHECK(grid.region(*previous) == grid.region(*goal));
    CHECK_FALSE(game::straight_walk_clear(grid, *previous, *goal));

    const auto path = game::find_path(grid, from, to);
    REQUIRE_FALSE(path.empty());
    CHECK(path.back() == to);
    CHECK(std::any_of(path.begin(), path.end(), [foot_x](const auto& point) {
        return foot_x < 0.0f ? point.x <= foot_x : point.x >= foot_x;
    }));
    for (const auto& point : path) {
        const auto next = grid.cell_of(point);
        REQUIRE(next);
        CHECK(grid.center_of(*next) == point);
        CHECK(game::straight_walk_clear(grid, *previous, *next));
        previous = next;
    }
}

TEST_CASE("routes to the same spot on another storey take the stairs both ways", "[nav]") {
    const auto grid = game::build_nav_grid(test::two_storey_building());
    const glm::vec3 downstairs{3.25f, 0.0f, 1.25f};
    const glm::vec3 upstairs{3.25f, 3.0f, 1.25f};
    require_stair_route(grid, downstairs, upstairs, -5.75f);
    require_stair_route(grid, upstairs, downstairs, -5.75f);
}

TEST_CASE("a bridge and the corridor beneath it join only at the ends", "[nav]") {
    test::BoxMeshes bridge{box({0.0f, -0.5f, 0.0f}, {28.0f, 1.0f, 4.0f}),
                           box({0.0f, 2.75f, 0.0f}, {12.0f, 0.5f, 4.0f})};
    for (const float sign : {-1.0f, 1.0f}) {
        test::add_stairs(bridge, sign * 6.0f, sign);
    }
    const auto grid = game::build_nav_grid(bridge);

    // The corridor changes layer number twice, without changing elevation.
    const glm::vec3 east_exit{13.25f, 0.0f, -1.25f};
    const auto under = game::find_path(grid, {-13.25f, 0.0f, -1.25f}, east_exit);
    REQUIRE(under.size() == 1);
    CHECK(under.back() == east_exit);
    const glm::vec3 east_end{5.75f, 3.0f, -1.25f};
    const auto over = game::find_path(grid, {-5.75f, 3.0f, -1.25f}, east_end);
    REQUIRE(over.size() == 1);
    CHECK(over.back() == east_end);

    for (const float sign : {-1.0f, 1.0f}) {
        const float x = sign * 4.25f;
        require_stair_route(grid, {x, 0.0f, 1.25f}, {x, 3.0f, 1.25f}, sign * 11.75f);
    }
}

TEST_CASE("a post under a deck affects only ground-level steps and goals", "[nav]") {
    // A post occupies one cell under the deck. The wider spacing keeps
    // the neighbouring cell centres clear of the post's radius.
    auto meshes = test::floor(2.0f);
    meshes.push_back(box({0.0f, 2.75f, 0.0f}, {4.0f, 0.5f, 4.0f}));
    meshes.push_back(box({0.5f, 1.25f, -0.5f}, {1.0f, 2.5f, 1.0f}));
    game::NavParams params;
    params.cell_size = 1.0f;
    const auto grid = game::build_nav_grid(meshes, params);
    for (const float height : {0.0f, 3.0f}) {
        CAPTURE(height);
        // A low goal in the post has to snap sideways to a lower neighbour.
        const auto near_post = game::nearest_walkable(grid, {0.5f, height, -0.5f});
        REQUIRE(near_post);
        CHECK(grid.floor_height(*near_post) == height);
        const auto from = grid.cell_of({-0.5f, height, -0.5f});
        const auto to = grid.cell_of({0.5f, height, 0.5f});
        REQUIRE(from);
        REQUIRE(to);
        REQUIRE(grid.walkable(*from));
        REQUIRE(grid.walkable(*to));
        CHECK(grid.can_step(*from, *to) == (height == 3.0f));
        CHECK(grid.can_step(*to, *from) == (height == 3.0f));
        CHECK(grid.neighbour(*from, {1, 1}).has_value() == (height == 3.0f));
    }
}

TEST_CASE("three overlapping floors have independent goals and roaming regions", "[nav]") {
    auto decks = test::floor(2.0f);
    decks.push_back(box({0.0f, 5.75f, 0.0f}, {4.0f, 0.5f, 4.0f}));
    decks.push_back(box({0.0f, 2.75f, 0.0f}, {4.0f, 0.5f, 4.0f}));
    const auto grid = game::build_nav_grid(decks);
    // Shared triangle edges must not create duplicate floors.
    CHECK(grid.walkable_count() == 3 * 8 * 8);
    for (const float height : {0.0f, 3.0f, 6.0f}) {
        CAPTURE(height);
        const glm::vec3 feet{0.25f, height, 0.25f};
        const auto cell = grid.cell_of(feet);
        REQUIRE(cell);
        REQUIRE(grid.walkable(*cell));
        CHECK(grid.layer_count(cell->x, cell->y) == 3);
        CHECK(grid.center_of(*cell) == feet);
        CHECK(grid.cell_at_index(grid.index_of(*cell)) == *cell);
        CHECK(grid.region_cells(grid.region(*cell)).size() == 8 * 8);
        // In mid-air the ceiling can be closer than the floor underfoot.
        const glm::vec3 airborne{feet.x, height + 1.6f, feet.z};
        CHECK(grid.cell_of(airborne) == cell);
        CHECK(game::nearest_walkable(grid, airborne) == cell);
        for (std::uint32_t seed = 0; seed < 8; ++seed) {
            const auto roam = game::random_walkable_point(grid, seed, feet);
            REQUIRE(roam);
            CHECK(roam->y == height);
        }
        for (const float other : {0.0f, 3.0f, 6.0f}) {
            if (other == height) {
                continue;
            }
            const glm::vec3 goal{feet.x, other, feet.z};
            const auto target = grid.cell_of(goal);
            REQUIRE(target);
            CHECK(grid.region(*target) != grid.region(*cell));
            CHECK_FALSE(game::straight_walk_clear(grid, *cell, *target));
            CHECK(game::find_path(grid, feet, goal).empty());
        }
    }
}

TEST_CASE("one mesh can contain a solid floor and a separate open walkway", "[nav]") {
    auto decks = test::floor(2.0f);
    auto& mesh = decks.front().mesh;
    const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
    // The base slab's transform is centred at -0.5 m and scales X/Z by four.
    for (const glm::vec3 point : {glm::vec3{-0.5f, 3.5f, -0.5f}, glm::vec3{-0.5f, 3.5f, 0.5f},
                                  glm::vec3{0.5f, 3.5f, 0.5f}, glm::vec3{0.5f, 3.5f, -0.5f}})
        mesh.vertices.emplace_back().position = point;
    for (const auto offset : {0u, 1u, 2u, 0u, 2u, 3u})
        mesh.indices.push_back(base + offset);
    const auto grid = game::build_nav_grid(decks);
    CHECK(grid.walkable_count() == 2 * 8 * 8);
}

TEST_CASE("standing room under a slab depends on its underside and the agent's height", "[nav]") {
    auto meshes = test::floor(2.0f);
    meshes.push_back(box({0.0f, 2.0f, 0.0f}, {4.0f, 0.5f, 4.0f}));  // 1.75 m clearance
    const auto grid = game::build_nav_grid(meshes);
    CHECK(grid.walkable_count() == 8 * 8);
    CHECK_FALSE(game::nearest_walkable(grid, {0.25f, 0.0f, 0.25f}));
    CHECK(game::nearest_walkable(grid, {0.25f, 2.25f, 0.25f}));

    game::NavParams params;
    params.agent_height = 1.75f;
    const auto shorter = game::build_nav_grid(meshes, params);
    CHECK(shorter.walkable_count() == 2 * 8 * 8);
    const auto under = game::nearest_walkable(shorter, {0.25f, 0.0f, 0.25f});
    REQUIRE(under);
    CHECK(shorter.floor_height(*under) == 0.0f);
}

}  // namespace
