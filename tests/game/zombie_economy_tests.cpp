#include "game/shared/zombie_economy.h"

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/breakables.h"
#include "game/shared/nav.h"
#include "tests/game/boxes.h"

TEST_CASE("Zombie hit awards distinguish kills, headshots and knife kills", "[zombies]") {
    CHECK(game::zombie_award(false, true, true) == 10);
    CHECK(game::zombie_award(true, false, false) == 60);
    CHECK(game::zombie_award(true, true, false) == 100);
    CHECK(game::zombie_award(true, true, true) == 130);
}

TEST_CASE("Use chooses the nearest reachable object in front of the player", "[zombies]") {
    game::MapMarkers map;
    game::ZombieEconomy economy;
    using game::ZombieUse;
    const glm::vec3 front{0, 0, -1};
    map.wallguns.push_back({{0, 1.62f, -2.5f}, 1, 500, 100});
    CHECK(game::zombie_target(map, economy, {}, -front).kind == ZombieUse::None);
    CHECK(game::zombie_target(map, economy, {}, {}).kind == ZombieUse::None);
    CHECK(game::zombie_target(map, economy, {0, 0, 0.1f}, front).kind == ZombieUse::None);
    const auto wall = game::zombie_target(map, economy, {}, front);
    CHECK(wall.kind == ZombieUse::WallGun);
    map.barriers.push_back({{2, 1, -2}, {6, 2, 0.2f}, 500});
    const auto barrier = game::zombie_target(map, economy, {}, front);
    CHECK(barrier.kind == ZombieUse::Barrier);
    eng::PhysicsWorld world;
    game::ZombieBarrierCollision collision;
    collision.install(world, map);
    world.optimize();
    CHECK(game::zombie_sight(world, {}, barrier));
    CHECK_FALSE(game::zombie_sight(world, {}, wall));
    economy.opened = 1;
    collision.apply(world, economy.opened);
    CHECK(game::zombie_sight(world, {}, wall));
    map.windows.push_back({{0, 0, -1}, -front, 0});
    CHECK(game::zombie_target(map, economy, {}, front).kind == ZombieUse::Window);
    economy.boards.front() = game::kWindowBoards;
    CHECK(game::zombie_target(map, economy, {}, front).kind == ZombieUse::WallGun);
    collision.apply(world, 0);
    CHECK_FALSE(game::zombie_sight(world, {}, wall));
}

TEST_CASE("Broken panes and paid barriers independently block shared nav cells", "[zombies][nav]") {
    game::MapMarkers map;
    map.barriers.push_back({{0, 1, 0}, {0.2f, 2, 8}, 500});
    map.breakables.push_back({game::BreakKind::Glass, {0, 1, 0}, {0.2f, 2, 8}});
    auto grid = game::build_nav_grid(test::floor(8.0f));
    const auto cell = grid.cell_of({0.25f, 0, 0.25f});
    REQUIRE(cell);
    CHECK(grid.walkable(*cell));
    game::block_zombie_routes(grid, map, 1, 0);
    CHECK_FALSE(grid.walkable(*cell));
    game::block_zombie_routes(grid, map, 0, 1);
    CHECK_FALSE(grid.walkable(*cell));
    game::block_zombie_routes(grid, map, 1, 1);
    CHECK(grid.walkable(*cell));
    game::block_zombie_routes(grid, map, 0, 0);
    CHECK_FALSE(grid.walkable(*cell));
}
