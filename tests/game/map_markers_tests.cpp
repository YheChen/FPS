#include "game/shared/map_markers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "engine/assets/gltf_loader.h"
#include "engine/assets/paths.h"
#include "game/shared/box_map.h"
#include "game/shared/map_geometry.h"
#include "game/shared/nav.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "tests/game/arena_markers.h"
#include "tests/server/temp_dir.h"

namespace {

TEST_CASE("glTF materials read only the top-level surface tag with or without textures",
          "[assets][gltf]") {
    const test::TempDir dir;
    const auto path = dir.file("surfaces.gltf");
    std::ofstream{path} << R"({"asset":{"version":"2.0"},"materials":[
        {"name":"mat_pillar","pbrMetallicRoughness":{"metallicFactor":1}},
        {"extras":{"nested":{"surface":"unknown"}}},
        {"extras":[{"surface":"unknown"}]},
        {"extras":{"surface":"default","tread":"wood"}},
        {"extras":{"other":123,"surface":"metal"}},
        {"extras":{"surface":"concrete"}},
        {"extras":{"surface":"brick"}},
        {"extras":{"surface":"wo\u006fd"}},
        {"extras":{"surface":"glass"}},
        {"extras":{"surface":"dirt"}}
    ]})";
    using eng::Surface;
    constexpr std::array expected{
        Surface::Default,  Surface::Default, Surface::Default, Surface::Default, Surface::Metal,
        Surface::Concrete, Surface::Brick,   Surface::Wood,    Surface::Glass,   Surface::Dirt};
    for (bool decode_images : {false, true}) {
        const auto model = eng::load_gltf(path, decode_images);
        REQUIRE(model);
        REQUIRE(model->materials.size() == expected.size());
        CHECK(model->materials[0].tread == Surface::Default);
        CHECK(model->materials[3].tread == Surface::Wood);
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CAPTURE(i);
            CHECK(model->materials[i].surface == expected[i]);
        }
    }
}

TEST_CASE("glTF rejects unknown, malformed and duplicate material surfaces", "[assets][gltf]") {
    const test::TempDir dir;
    const auto path = dir.file("invalid.gltf");
    for (const auto* tag : {R"("stone")", R"("Metal")", R"("metal\u0000x")", "null", "42",
                            R"(["wood"])", R"("metal","surface":"dirt")"}) {
        CAPTURE(tag);
        std::ofstream out{path};
        out << R"({"asset":{"version":"2.0"},"materials":[{"extras":{"surface":)" << tag << "}}]}";
        out.close();
        REQUIRE(out.good());
        CHECK_FALSE(eng::load_gltf(path, false));
    }
    std::ofstream{path} << R"({"asset":{"version":"2.0"},"materials":[
        {"extras":{"tread":"wood","tread":"metal"}}]})";
    CHECK_FALSE(eng::load_gltf(path, false));
}

TEST_CASE("shipped map markers exactly match the expected arena layouts", "[markers][assets]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto check = [&](const char* name, const game::MapMarkers& expected) {
        INFO(name);
        const auto model = eng::load_gltf(*root / "maps" / name, false);
        REQUIRE(model);
        std::string error;
        const auto parsed = game::parse_map_markers(model->nodes, error);
        INFO(error);
        REQUIRE(parsed);
        CHECK(parsed->spawns == expected.spawns);
        CHECK(parsed->flags_present.all());
        CHECK(parsed->points_present.all());
        CHECK(parsed->sites_present.all());
        CHECK(parsed->objectives.bases == expected.objectives.bases);
        CHECK(parsed->objectives.points == expected.objectives.points);
        CHECK(parsed->objectives.hills == expected.objectives.hills);
        CHECK(parsed->sites == expected.sites);
        CHECK(parsed->traversal.pads.empty());
        CHECK(parsed->traversal.teleporters.empty());
        REQUIRE(parsed->pickups.size() == expected.pickups.size());
        for (std::size_t i = 0; i < expected.pickups.size(); ++i) {
            CAPTURE(i);
            CHECK(parsed->pickups[i].kind == expected.pickups[i].kind);
            CHECK(parsed->pickups[i].position == expected.pickups[i].position);
            CHECK(parsed->pickups[i].respawn_ticks == expected.pickups[i].respawn_ticks);
        }
    };
    check("arena01.glb", test::arena01_markers());
    check("arena02.glb", test::arena02_markers());
}

TEST_CASE("Breakwater has markers for every match mode and its own kill height",
          "[markers][assets][arena]") {
    const auto arena = test::load_arena("breakwater.glb");
    REQUIRE(arena);
    const auto& markers = arena->second;
    CHECK(markers.objectives.kill_height == -6.0f);
    // The spawn-to-objective routes must include the roof at point B.
    CHECK(markers.objectives.points[1] == glm::vec3(0.0f, 4.2f, 0.0f));
    using enum game::MatchMode;
    for (const auto mode :
         {Ffa, Tdm, Ctf, Domination, Search, GunGame, KillConfirmed, Hardpoint, Survival}) {
        CAPTURE(mode);
        CHECK_FALSE(game::marker_error(markers, mode));
    }
}

TEST_CASE("Twinspan mirrors the two teams' spawns, flags and control points",
          "[markers][assets][arena][ctf][dom]") {
    const auto arena = test::load_arena("twinspan.glb");
    REQUIRE(arena);
    const auto& markers = arena->second;
    using enum game::MatchMode;
    for (const auto mode :
         {Ffa, Tdm, Ctf, Domination, GunGame, KillConfirmed, Hardpoint, Survival}) {
        CAPTURE(mode);
        CHECK_FALSE(game::marker_error(markers, mode));
    }
    CHECK(game::marker_error(markers, Search));
    const auto mirror = [](glm::vec3 p) { return glm::vec3{-p.x, p.y, p.z}; };
    const auto& [west, east] = markers.objectives.bases;
    CHECK(west.x < 0.0f);
    CHECK(mirror(west) == east);
    const auto& points = markers.objectives.points;
    const auto& routes = markers.traversal;
    REQUIRE(routes.doors.size() == 4);
    REQUIRE(routes.ladders.size() == 2);
    REQUIRE(routes.lifts.size() == 2);
    CHECK(routes.doors[0].center == glm::vec3(-12, 1.75f, 6));
    CHECK(routes.doors[0].size == glm::vec3(1.8f, 3.5f, 0.1f));
    CHECK(routes.doors[1].center == glm::vec3(-12, 1.75f, -6));
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK(mirror(routes.doors[i].center) == routes.doors[i + 2].center);
        CHECK_FALSE(routes.doors[2 * i].metal);
        CHECK(routes.doors[2 * i + 1].metal);
        const auto& climb = routes.ladders[i];
        CHECK(climb.outward == glm::vec3(0, 0, 1));
        CHECK(climb.center.y - climb.size.y * 0.5f == 0.0f);
        CHECK(climb.center.y + climb.size.y * 0.5f == points[0].y);
        const auto& lift = routes.lifts[i];
        CHECK(lift.center.y + lift.size.y * 0.5f == 0.0f);
        CHECK(lift.top.y + lift.size.y * 0.5f == Catch::Approx(points[0].y));
    }
    CHECK(mirror(routes.ladders[0].center) == routes.ladders[1].center);
    CHECK(mirror(routes.lifts[0].center) == routes.lifts[1].center);

    // Only the switchable leaf should block the gap. The static frame
    // stays solid beside it and neither vertical route may have a ceiling.
    eng::PhysicsWorld world;
    game::add_map_collision(world, arena->first);
    for (const auto& door : routes.doors) {
        const auto start = door.center + glm::vec3{0, 0, 1};
        CHECK_FALSE(world.movement_raycast(start, {0, 0, -1}, 2));
        for (float offset : {-1.2f, 1.2f})
            CHECK(world.movement_raycast(start + glm::vec3{offset, 0, 0}, {0, 0, -1}, 2));
    }
    const auto clear = [&](glm::vec3 center) {
        return !world.movement_raycast({center.x, 0.1f, center.z}, {0, 1, 0},
                                       points[0].y + game::kMove.stand_height);
    };
    for (const auto& ladder : routes.ladders)
        CHECK(clear(ladder.center));
    for (const auto& lift : routes.lifts)
        CHECK(clear(lift.center));
    CHECK(mirror(points[0]) == points[2]);
    CHECK(points[1].x == 0.0f);
    for (const auto& spawn : markers.spawns) {
        CAPTURE(spawn.x, spawn.z);
        CHECK(spawn.x != 0.0f);
        CHECK(std::ranges::find(markers.spawns, mirror(spawn)) != markers.spawns.end());
    }
}

TEST_CASE("Drydock has two bomb sites and flag bases for the Search side swap",
          "[markers][assets][arena][ctf][search]") {
    const auto arena = test::load_arena("drydock.glb");
    REQUIRE(arena);
    const auto& markers = arena->second;
    using enum game::MatchMode;
    for (const auto mode : {Ffa, Tdm, Ctf, Search, GunGame, KillConfirmed, Hardpoint, Survival}) {
        CAPTURE(mode);
        CHECK_FALSE(game::marker_error(markers, mode));
    }
    CHECK(game::marker_error(markers, Domination));
    CHECK(markers.objectives.bases[0].x < 0.0f);
    CHECK(markers.objectives.bases[1].x > 0.0f);
    CHECK(markers.sites[0] != markers.sites[1]);
}

TEST_CASE("Dust II keeps attackers south and site A above site B",
          "[markers][assets][arena][search]") {
    const auto arena = test::load_arena("dust2.glb");
    REQUIRE(arena);
    const auto& markers = arena->second;
    using enum game::MatchMode;
    for (const auto mode : {Search, Tdm, Ffa, Hardpoint}) {
        CAPTURE(mode);
        CHECK_FALSE(game::marker_error(markers, mode));
    }
    CHECK(game::marker_error(markers, Domination));
    CHECK(markers.points_present.none());
    CHECK(markers.objectives.hills.size() == 3);
    REQUIRE(markers.flags_present.all());
    const auto& [attack, defence] = markers.objectives.bases;
    CHECK(attack.z > 0.0f);
    CHECK(defence.z < 0.0f);
    for (const auto& spawn : markers.spawns) {
        CAPTURE(spawn.x, spawn.z);
        if (glm::distance(spawn, attack) < glm::distance(spawn, defence))
            CHECK(spawn.z > 0.0f);
        else
            CHECK(spawn.z < 0.0f);
    }
    REQUIRE(markers.sites_present.all());
    const auto& [a, b] = markers.sites;
    CHECK(a.x > 0.0f);
    CHECK(b.x < 0.0f);
    CHECK(a.z < 0.0f);
    CHECK(b.z < 0.0f);
    CHECK(a.y == Catch::Approx(4.2f).margin(0.01f));
    CHECK(b.y == Catch::Approx(0.0f).margin(0.01f));
}

TEST_CASE("Nuketown supports every mode and rotates Hardpoint through both upstairs rooms",
          "[markers][assets][arena][hardpoint]") {
    const auto arena = test::load_arena("nuketown.glb");
    REQUIRE(arena);
    const auto& markers = arena->second;
    using enum game::MatchMode;
    for (const auto mode : {Ffa, Tdm, Ctf, Domination, Search, GunGame, KillConfirmed, Hardpoint,
                            Survival, Infected, Oitc, Duel}) {
        CAPTURE(mode);
        CHECK_FALSE(game::marker_error(markers, mode));
    }
    CHECK(markers.pickups.size() == 6);
    const auto& [west, east] = markers.objectives.bases;
    const auto& [a, b, c] = markers.objectives.points;
    CHECK(west.x < a.x);
    CHECK(a.x < b.x);
    CHECK(b.x < c.x);
    CHECK(c.x < east.x);
    CHECK(markers.sites[0].z < 0.0f);
    CHECK(markers.sites[1].z > 0.0f);

    // The spawn-to-objective nav test must visit the street and both upper floors.
    const auto& hills = markers.objectives.hills;
    REQUIRE(hills.size() == 3);
    CHECK(hills[0] == b);
    CHECK(hills[1] == glm::vec3(-17.22f, 3.6f, -4.2f));
    CHECK(hills[2] == glm::vec3(19.5f, 3.6f, 1.62f));
}

TEST_CASE("Mirage puts the attackers east of Mid, site A southeast and site B northwest",
          "[markers][assets][arena][search]") {
    const auto arena = test::load_arena("mirage.glb");
    REQUIRE(arena);
    const auto& markers = arena->second;
    using enum game::MatchMode;
    for (const auto mode : {Search, Tdm, Ffa, Ctf, Hardpoint}) {
        CAPTURE(mode);
        CHECK_FALSE(game::marker_error(markers, mode));
    }
    CHECK(game::marker_error(markers, Domination));
    REQUIRE(markers.flags_present.all());
    const auto& [attack, defence] = markers.objectives.bases;
    CHECK(attack.x > 0.0f);
    CHECK(defence.x < 0.0f);
    CHECK(attack.z < defence.z);
    REQUIRE(markers.sites_present.all());
    const auto& [a, b] = markers.sites;
    CHECK(a.x > 0.0f);
    CHECK(a.z > 0.0f);
    CHECK(b.x < 0.0f);
    CHECK(b.z < 0.0f);
    CHECK(a.y == Catch::Approx(0.0f).margin(0.01f));
    CHECK(b.y == Catch::Approx(0.0f).margin(0.01f));
    const auto& hills = markers.objectives.hills;
    REQUIRE(hills.size() == 3);
    CHECK(hills[1] == a);
    CHECK(hills[2] == b);
}

eng::GltfNode marker(std::string name, glm::vec3 position = {}) {
    eng::GltfNode node;
    node.name = std::move(name);
    node.transform[3] = glm::vec4{position, 1.0f};
    return node;
}

TEST_CASE("Depot has two working windows and its first two starts face an affordable SMG",
          "[markers][assets][arena][zombies]") {
    const auto arena = test::load_arena("depot.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    CHECK_FALSE(game::marker_error(map, game::MatchMode::Zombies));
    REQUIRE(map.spawns.size() == 8);
    REQUIRE(map.wallguns.size() == 3);
    CHECK(map.wallguns[0].weapon == game::kSmgSlot);
    CHECK(map.wallguns[0].price == 400);
    CHECK(map.wallguns[0].ammo_price == 200);
    CHECK(map.wallguns[0].inward.z == Catch::Approx(1.0f));
    CHECK(map.wallguns[2].weapon == game::kLmgSlot);
    CHECK(map.wallguns[2].inward.z == Catch::Approx(-1.0f));
    REQUIRE(map.barriers.size() == 1);
    CHECK(map.barriers[0].price == 500);
    CHECK(map.barriers[0].size == glm::vec3(0.32f, 4, 4));
    REQUIRE(map.windows.size() == 2);
    REQUIRE(map.zombie_spawns.size() == 4);
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    const game::ZombieEconomy economy;
    for (std::size_t i = 0; i < 2; ++i) {
        const auto target = game::zombie_target(map, economy, map.spawns[i], {0, 0, -1});
        CHECK(target.kind == game::ZombieUse::WallGun);
        CHECK(target.index == 0);
        CHECK(game::zombie_sight(world, map.spawns[i], target));
        const auto& window = map.windows[i];
        CHECK(window.area == i);
        CHECK(window.inward.z == Catch::Approx(1.0f));
        // A player clip covers the opening. Shots travel through.
        const auto eye = window.position + window.inward + glm::vec3{0, 1.6f, 0};
        CHECK(world.movement_raycast(eye, -window.inward, 2.0f));
        CHECK_FALSE(world.raycast(eye, -window.inward, 2.0f));
    }
    for (const auto& spawn : map.zombie_spawns) {
        REQUIRE(spawn.window < map.windows.size());
        const auto& window = map.windows[spawn.window];
        CHECK(spawn.area == window.area);
        const auto chest = spawn.position + glm::vec3{0, 1, 0};
        const auto lane = window.position - 0.55f * window.inward + glm::vec3{0, 1, 0} - chest;
        CHECK_FALSE(world.raycast(chest, glm::normalize(lane), glm::length(lane)));
        for (const auto& start : map.spawns) {
            const auto eye = start + glm::vec3{0, game::kMove.eye_height, 0};
            const auto ray = chest - eye;
            CHECK(world.raycast(eye, glm::normalize(ray), glm::length(ray)));
        }
    }
}

TEST_CASE("Cold Store has a starting weapon, four paid rooms and screened exterior spawns",
          "[markers][arena][assets][zombies][coldstore]") {
    const auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    REQUIRE_FALSE(game::marker_error(map, game::MatchMode::Zombies));
    REQUIRE_FALSE(map.spawns.empty());
    REQUIRE(map.barriers.size() == 4);
    CHECK(map.barriers.front().price == game::kZombieStartPoints);
    for (std::size_t i = 1; i < map.barriers.size(); ++i)
        CHECK(map.barriers[i].price > map.barriers[i - 1].price);

    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    auto grid = game::build_nav_grid(meshes);
    game::block_zombie_routes(grid, map, 0, 0);
    const auto start = grid.cell_of(map.spawns.front());
    REQUIRE(start);
    const auto dispatch = grid.region(*start);
    REQUIRE(dispatch != 0);
    game::ZombieEconomy initial;
    initial.boards.fill(game::kWindowBoards);
    CHECK(std::any_of(map.wallguns.begin(), map.wallguns.end(), [&](const auto& gun) {
        if (gun.price > game::kZombieStartPoints)
            return false;
        const auto feet = gun.position + 1.5f * gun.inward;
        const auto cell = grid.cell_of(feet);
        if (!cell || grid.region(*cell) != dispatch)
            return false;
        const auto at = grid.center_of(*cell);
        const auto target = game::zombie_target(map, initial, at, -gun.inward);
        return target.kind == game::ZombieUse::WallGun && &map.wallguns[target.index] == &gun &&
               game::zombie_sight(world, at, target);
    }));

    std::array<int, 5> windows{};
    bool upstairs = false;
    for (std::size_t i = 0; i < map.windows.size(); ++i) {
        const auto& window = map.windows[i];
        CAPTURE(i, window.area);
        REQUIRE(window.area < windows.size());
        ++windows[window.area];
        if (window.position.y > 4.0f)
            upstairs = true;
        REQUIRE(std::any_of(map.zombie_spawns.begin(), map.zombie_spawns.end(),
                            [i](const auto& spawn) { return spawn.window == i; }));
        const auto eye = window.position + window.inward + glm::vec3{0, 1.6f, 0};
        CHECK(world.movement_raycast(eye, -window.inward, 2.0f));
        CHECK_FALSE(world.raycast(eye, -window.inward, 2.0f));
    }
    CHECK(windows[0] == 2);
    CHECK(std::all_of(windows.begin(), windows.end(), [](int count) { return count > 0; }));
    CHECK(upstairs);

    for (const auto& spawn : map.zombie_spawns) {
        CAPTURE(spawn.area, spawn.window, spawn.position.x, spawn.position.y, spawn.position.z);
        REQUIRE(spawn.window < map.windows.size());
        const auto& window = map.windows[spawn.window];
        CHECK(spawn.area == window.area);
        CHECK(glm::dot(spawn.position - window.position, window.inward) < 0.0f);
        const auto outside = grid.cell_of(spawn.position);
        REQUIRE(outside);
        CHECK(grid.walkable(*outside));
        CHECK(grid.floor_height(*outside) == Catch::Approx(window.position.y).margin(0.01f));
        const auto chest = spawn.position + glm::vec3{0, 1, 0};
        const auto lane = window.position - 0.55f * window.inward + glm::vec3{0, 1, 0} - chest;
        CHECK_FALSE(world.raycast(chest, glm::normalize(lane), glm::length(lane)));

        // The server defers a visible spawn. Test its chest ray from every
        // walkable cell on the room side, including the sides of the opening.
        const auto landing = grid.cell_of(window.position + 1.25f * window.inward);
        REQUIRE(landing);
        const auto room = grid.region(*landing);
        REQUIRE(room != 0);
        CHECK(grid.region(*outside) != room);
        for (const auto index : grid.region_cells(room)) {
            const auto at = grid.center_of(grid.cell_at_index(index));
            const auto eye = at + glm::vec3{0, game::kMove.eye_height, 0};
            const auto ray = chest - eye;
            CAPTURE(eye.x, eye.y, eye.z);
            REQUIRE(world.raycast(eye, glm::normalize(ray), glm::length(ray)));
        }
    }
}

TEST_CASE("Cold Store has a reachable switch, bench, five perks and four crate docks",
          "[markers][arena][assets][zombies][coldstore]") {
    const auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    REQUIRE(map.power);
    REQUIRE(map.bench);
    CHECK(map.power->y > 4.2f);
    REQUIRE(map.perk_machines.size() == 5);
    REQUIRE(map.random_crates.size() == 4);
    REQUIRE(map.crate_rooms.size() == map.random_crates.size());
    CHECK(map.crate_rooms.front() == "Dispatch");
    for (const auto& gun : map.wallguns)
        CHECK(gun.weapon != game::kRocketSlot);

    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    auto grid = game::build_nav_grid(meshes);
    game::ZombieEconomy state;
    state.opened = 15;
    state.boards.fill(game::kWindowBoards);
    game::block_zombie_routes(grid, map, 0, state.opened);
    REQUIRE_FALSE(map.spawns.empty());
    const auto start = grid.cell_of(map.spawns.front());
    REQUIRE(start);
    const auto check = [&](glm::vec3 point, glm::vec3 forward, game::ZombieUse kind,
                           std::size_t index) {
        CAPTURE(index, point.x, point.y, point.z);
        const auto feet = point - forward * 1.65f - glm::vec3{0, 1.36f, 0};
        const auto cell = grid.cell_of(feet);
        REQUIRE(cell);
        REQUIRE(grid.walkable(*cell));
        CHECK(grid.region(*cell) == grid.region(*start));
        const auto at = grid.center_of(*cell);
        const auto target = game::zombie_target(map, state, at, forward);
        REQUIRE(target.kind == kind);
        CHECK(target.index == index);
        CHECK(game::zombie_sight(world, at, target));
    };
    check(*map.power, {1, 0, 0}, game::ZombieUse::Power, 0);
    state.power = true;
    check(*map.bench, {1, 0, 0}, game::ZombieUse::Bench, 0);
    for (std::size_t i = 0; i < map.perk_machines.size(); ++i)
        check(map.perk_machines[i].position, {0, 0, -1}, game::ZombieUse::Perk, i);
    for (std::size_t i = 0; i < map.random_crates.size(); ++i) {
        state.crate = static_cast<std::uint8_t>(i);
        CHECK_FALSE(map.crate_rooms[i].empty());
        check(map.random_crates[i], {0, 0, -1}, game::ZombieUse::Crate, i);
    }
}

TEST_CASE("Cold Store has safe lever approaches and an unobstructed pickup in Dispatch",
          "[markers][arena][assets][zombies][coldstore][exfil]") {
    const auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    const auto& [meshes, map] = *arena;
    REQUIRE(map.traps.size() == 2);
    REQUIRE(map.beacon);
    REQUIRE(map.exfil);
    REQUIRE_FALSE(map.spawns.empty());
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    auto grid = game::build_nav_grid(meshes);
    game::ZombieEconomy state;
    state.boards.fill(game::kWindowBoards);
    game::block_zombie_routes(grid, map, 0, state.opened);
    const auto start = grid.cell_of(map.spawns.front());
    REQUIRE(start);
    const auto cell_at = [&](glm::vec3 point) {
        const auto cell = grid.cell_of(point);
        REQUIRE(cell);
        REQUIRE(grid.walkable(*cell));
        REQUIRE(grid.region(*cell) == grid.region(*start));
        return *cell;
    };
    const auto control = [&](glm::vec3 feet, glm::vec3 point, game::ZombieUse kind,
                             std::size_t index) {
        const auto aim = point - feet - glm::vec3{0, game::kMove.eye_height, 0};
        const auto target = game::zombie_target(map, state, feet, aim);
        CHECK(target.kind == kind);
        CHECK(target.index == index);
        CHECK(game::zombie_sight(world, feet, target));
    };

    // A run with all four gates closed can still call and reach the lift.
    const auto& zone = *map.exfil;
    const glm::vec3 caller{-10.5f, 0, 6.5f};
    control(caller, *map.beacon, game::ZombieUse::Beacon, 0);
    const auto pad = cell_at(zone.center);
    REQUIRE(game::straight_walk_clear(grid, cell_at(caller), pad));
    CHECK(zone.size == glm::vec3(6, 3.4f, 6));
    for (const auto x : {-2.5f, 0.0f, 2.5f}) {
        for (const auto z : {-2.5f, 0.0f, 2.5f}) {
            const auto cell = cell_at(zone.center + glm::vec3{x, 0, z});
            CHECK(game::zombie_inside(grid.center_of(cell), zone.center, zone.size));
        }
    }

    state.opened = 15;
    state.power = true;
    game::block_zombie_routes(grid, map, 0, state.opened);
    const std::array<glm::vec3, 2> approaches{{{2.4f, 0, 12}, {10, 0, 3}}};
    for (std::size_t i = 0; i < map.traps.size(); ++i) {
        CAPTURE(i);
        const auto& trap = map.traps[i];
        const auto at = grid.center_of(cell_at(approaches[i]));
        CHECK_FALSE(game::zombie_inside(at, trap.center, trap.size));
        CHECK(game::zombie_inside(grid.center_of(cell_at(trap.center)), trap.center, trap.size));
        control(at, trap.lever, game::ZombieUse::Trap, i);
    }
}

TEST_CASE("Zombies matches trap boxes with their numbered levers in either order",
          "[markers][zombies][traps]") {
    std::string error;
    std::vector nodes{marker("power"),
                      marker("lever_1", {0, 1, 3}),
                      marker("trap_0"),
                      marker("lever_0", {0, 1, 1}),
                      marker("trap_1", {2, 1, 3}),
                      marker("beacon"),
                      marker("exfil", {7, 1, 0})};
    nodes[4].transform[0].x = 6.0f;
    const auto map = game::parse_map_markers(nodes, error);
    REQUIRE(map);
    REQUIRE(map->traps.size() == 2);
    CHECK(map->traps[1].size == glm::vec3(6, 1, 1));
    CHECK(map->traps[1].center == glm::vec3(2, 1, 3));
    CHECK(map->traps[1].lever == glm::vec3(0, 1, 3));
    REQUIRE(map->beacon);
    CHECK(*map->beacon == glm::vec3(0));
    REQUIRE(map->exfil);
    CHECK(map->exfil->center == glm::vec3(7, 1, 0));

    for (const auto* name : {"beacon", "exfil", "trap_0", "lever_0", "lever_2", "trap_2", "trap_01",
                             "lever_4", "trap_4", "trap_door_2"}) {
        CAPTURE(name);
        nodes.push_back(marker(name));
        CHECK_FALSE(game::parse_map_markers(nodes, error));
        nodes.pop_back();
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        CAPTURE(nodes[i].name);
        auto missing = nodes;
        missing.erase(missing.begin() + static_cast<std::ptrdiff_t>(i));
        CHECK_FALSE(game::parse_map_markers(missing, error));
    }
    for (const std::size_t index : {2u, 6u}) {
        auto invalid = nodes;
        invalid[index].transform[2].z = 0;
        CHECK_FALSE(game::parse_map_markers(invalid, error));
        invalid = nodes;
        invalid[index].transform[0].y = 1;
        CHECK_FALSE(game::parse_map_markers(invalid, error));
        invalid = nodes;
        invalid[index].extras = R"({"price":1})";
        CHECK_FALSE(game::parse_map_markers(invalid, error));
    }
}

TEST_CASE("Zombies validates powered stations and indexed room labels", "[markers][zombies]") {
    std::string error;
    std::vector<eng::GltfNode> nodes{marker("spawn_0"), marker("perk_hush"), marker("bench")};
    CHECK_FALSE(game::parse_map_markers(nodes, error));
    nodes.push_back(marker("power"));
    nodes.push_back(marker("randomcrate_1", {1, 1, 0}));
    nodes.back().extras = R"({"room":"Loft"})";
    nodes.push_back(marker("randomcrate_0"));
    const auto valid = game::parse_map_markers(nodes, error);
    REQUIRE(valid);
    REQUIRE(valid->perk_machines.size() == 1);
    CHECK(valid->perk_machines[0].perk == game::ZombiePerk::Hush);
    REQUIRE(valid->crate_rooms.size() == 2);
    CHECK(valid->crate_rooms[0].empty());
    CHECK(valid->crate_rooms[1] == "Loft");
    CHECK(valid->random_crates[1] == glm::vec3(1, 1, 0));

    for (const auto* name : {"power", "bench", "perk_unknown", "perk_hush", "randomcrate_0",
                             "randomcrate_01", "randomcrate_3", "randomcrate_16"}) {
        CAPTURE(name);
        nodes.push_back(marker(name));
        CHECK_FALSE(game::parse_map_markers(nodes, error));
        nodes.pop_back();
    }
    for (const auto* bad : {"{}", R"({"room":1})", R"({"room":""})", R"({"room":"A\nB"})",
                            R"({"room":"123456789012345678901"})"}) {
        CAPTURE(bad);
        nodes.back().extras = bad;
        CHECK_FALSE(game::parse_map_markers(nodes, error));
    }
    nodes.pop_back();
    nodes.back().name = "randomcrate_0";
    CHECK_FALSE(game::parse_map_markers(nodes, error));
}

TEST_CASE("Zombies requires an active entrance and resolves area links in any node order",
          "[markers][zombies]") {
    std::string error;
    std::vector<eng::GltfNode> nodes{marker("spawn_0")};
    const auto base = game::parse_map_markers(nodes, error);
    REQUIRE(base);
    REQUIRE(game::marker_error(*base, game::MatchMode::Zombies));
    CHECK_FALSE(game::marker_error(*base, game::MatchMode::Survival));
    nodes.push_back(marker("zombie_spawn_0"));
    nodes.back().extras = R"({"area":1,"window":0})";
    nodes.push_back(marker("window_0"));
    nodes.back().extras = R"({"area":1})";
    CHECK_FALSE(game::parse_map_markers(nodes, error));  // missing barrier
    nodes.push_back(marker("barrier_0"));
    nodes.back().extras = R"({"price":90000})";
    const auto locked = game::parse_map_markers(nodes, error);
    REQUIRE(locked);
    CHECK(game::marker_error(*locked, game::MatchMode::Zombies));
    nodes.push_back(marker("zombie_spawn_1"));
    nodes.back().extras = R"({"area":0,"window":0})";
    CHECK_FALSE(game::parse_map_markers(nodes, error));  // wrong area
    nodes.back().extras = R"({"area":0,"window":1})";
    CHECK_FALSE(game::parse_map_markers(nodes, error));  // missing window
    nodes.push_back(marker("window_1"));
    nodes.back().extras = R"({"area":0})";
    nodes.back().transform[2] = {-4, 0, 0, 0};
    const auto parsed = game::parse_map_markers(nodes, error);
    REQUIRE(parsed);
    CHECK_FALSE(game::marker_error(*parsed, game::MatchMode::Zombies));
    CHECK(parsed->windows[1].inward == glm::vec3(1, 0, 0));
    CHECK(parsed->barriers.front().price == 90000);

    auto custom = *parsed;
    custom.beacon = glm::vec3{0};
    CHECK(game::marker_error(custom, game::MatchMode::Zombies));
    custom.exfil = game::ZombieZone{{0, 1, 0}, {6, 3, 6}};
    CHECK_FALSE(game::marker_error(custom, game::MatchMode::Zombies));
    custom.traps.push_back({{0, 1, 0}, {3, 3, 3}, {2, 1, 0}});
    CHECK(game::marker_error(custom, game::MatchMode::Zombies));
    custom.power = glm::vec3{2, 1, 0};
    CHECK_FALSE(game::marker_error(custom, game::MatchMode::Zombies));
    custom.traps.resize(game::kMaxZombieTraps + 1);
    CHECK(game::marker_error(custom, game::MatchMode::Zombies));
}

TEST_CASE("Zombies rejects malformed metadata, weapons, slot numbers and transforms",
          "[markers][zombies]") {
    std::string error;
    auto gun = marker("wallgun_smg_0");
    for (const auto* bad :
         {"", "null", "{}", R"({"price":1,"ammo_price":1})", R"({"price":25,"ammo_price":0})",
          R"({"price":2.5,"ammo_price":1})", R"({"price":20,"price":2,"ammo_price":1})",
          R"({"price":10000000,"ammo_price":5})"}) {
        CAPTURE(bad);
        gun.extras = bad;
        CHECK_FALSE(game::parse_map_markers(std::array{gun}, error));
    }
    gun.extras = R"({"price":75,"ammo_price":5})";
    for (const auto* name : {"wallgun_0", "wallgun_smg_1", "wallgun_knife_0", "wallgun_foo_0",
                             "wallgun_lmg_00", "wallgun_shotgun_32"}) {
        gun.name = name;
        CHECK_FALSE(game::parse_map_markers(std::array{gun}, error));
    }
    gun.name = "wallgun_rifle_0";
    REQUIRE(game::parse_map_markers(std::array{gun}, error));
    auto duplicate = gun;
    duplicate.name = "wallgun_pistol_0";
    CHECK_FALSE(game::parse_map_markers(std::array{gun, duplicate}, error));
    auto window = marker("window_0");
    window.extras = R"({"area":0})";
    window.transform[2] = {0, 1, 0, 0};
    CHECK_FALSE(game::parse_map_markers(std::array{window}, error));
    auto barrier = marker("barrier_0");
    barrier.extras = R"({"price":100})";
    barrier.transform[0].y = 0.25f;
    CHECK_FALSE(game::parse_map_markers(std::array{barrier}, error));
}

TEST_CASE("markers use world transforms and numeric indices, independent of node order",
          "[markers]") {
    const std::array nodes{marker("pickup_ammo_1", {4, 0, 0}),
                           marker("spawn_1", {1, 3, 6}),
                           marker("point_1"),
                           marker("wall_north"),
                           marker("kill_height", {9, -7.5f, 4}),
                           marker("flag_b", {2, 3, -1}),
                           marker("spawn_0", {0, 1, 2}),
                           marker("pickup_large_health_0"),
                           marker("site_a")};
    std::string error;
    const auto m = game::parse_map_markers(nodes, error);
    REQUIRE(m);
    REQUIRE(m->spawns.size() == 2);
    CHECK(m->spawns[0] == glm::vec3(0, 1, 2));
    CHECK(m->spawns[1] == glm::vec3(1, 3, 6));
    REQUIRE(m->pickups.size() == 2);
    CHECK(m->pickups[0].kind == game::PickupKind::LargeHealth);
    CHECK(m->pickups[1].position == glm::vec3(4, 0, 0));
    CHECK(m->objectives.bases[1] == glm::vec3(2, 3, -1));
    CHECK(m->objectives.kill_height == -7.5f);
    CHECK_FALSE(game::marker_error(*m, game::MatchMode::Ffa));
    CHECK_FALSE(game::marker_error(*m, game::MatchMode::Tdm));
    const auto ctf = game::marker_error(*m, game::MatchMode::Ctf);
    const auto dom = game::marker_error(*m, game::MatchMode::Domination);
    const auto search = game::marker_error(*m, game::MatchMode::Search);
    REQUIRE(ctf);
    REQUIRE(dom);
    REQUIRE(search);
    CHECK(ctf->contains("flag_a"));
    CHECK_FALSE(ctf->contains("flag_b"));
    CHECK(dom->contains("point_0"));
    CHECK(dom->contains("point_2"));
    CHECK_FALSE(dom->contains("point_1"));
    CHECK(search->contains("site_b"));
    CHECK_FALSE(search->contains("site_a"));
}

TEST_CASE("a map needs a spawn and only the objective markers used by its mode", "[markers]") {
    const std::array nodes{marker("spawn_0"), marker("site_b"), marker("site_a")};
    std::string error;
    const auto m = game::parse_map_markers(nodes, error);
    REQUIRE(m);
    CHECK_FALSE(game::marker_error(*m, game::MatchMode::Search));
    CHECK_FALSE(game::marker_error(*m, game::MatchMode::GunGame));
    CHECK_FALSE(game::marker_error(*m, game::MatchMode::KillConfirmed));
    CHECK(game::marker_error(*m, game::MatchMode::Hardpoint));
    CHECK(m->objectives.kill_height == -20.0f);
    CHECK(m->pickups.empty());
    CHECK(game::marker_error({}, game::MatchMode::Tdm));
    CHECK(game::marker_error(*m, game::MatchMode::Domination));
}

TEST_CASE("duplicate markers fail even when two different pickup kinds share an index",
          "[markers]") {
    for (const auto* name :
         {"spawn_0", "flag_a", "flag_b", "point_2", "hill_0", "site_b", "pickup_ammo_0",
          "kill_height", "jumppad_0", "jumppad_0_target", "teleport_0_in", "teleport_0_out",
          "door_0", "ladder_0", "lift_0", "lift_0_top"}) {
        CAPTURE(name);
        const std::array nodes{marker(name), marker(name, {2, 0, 0})};
        std::string error;
        CHECK_FALSE(game::parse_map_markers(nodes, error));
        CHECK(error.contains(name));
    }
    const std::array nodes{marker("pickup_armor_0"), marker("pickup_ammo_0")};
    std::string error;
    CHECK_FALSE(game::parse_map_markers(nodes, error));
}

TEST_CASE("malformed marker names, gaps, nonfinite positions and mesh markers fail", "[markers]") {
    const std::array gap{marker("spawn_0"), marker("spawn_2"), marker("wall")};
    std::string gap_error;
    CHECK_FALSE(game::parse_map_markers(gap, gap_error));
    CHECK(gap_error.contains("spawn_1"));

    std::vector<eng::GltfNode> bad{
        marker("kill_height", {0, std::numeric_limits<float>::quiet_NaN(), 0}),
        marker("flag_a", {0, std::numeric_limits<float>::infinity(), 0}),
        marker("spawn_0", {0, 0, std::numeric_limits<float>::quiet_NaN()})};
    for (const auto* name :
         {"site_a", "kill_height", "door_0", "ladder_0", "lift_0", "lift_0_top"}) {
        bad.push_back(marker(name));
        bad.back().mesh = 0;
    }
    for (const auto* name : {"flag_c",
                             "flag_A",
                             "point_3",
                             "point_-1",
                             "point_01",
                             "hill_",
                             "hill_-1",
                             "hill_00",
                             "hill_0x",
                             "site_",
                             "spawn_",
                             "spawn_1",
                             "spawn_0bad",
                             "spawn_00",
                             "spawn_999999999999999999999",
                             "jumppad_",
                             "jumppad_00",
                             "jumppad_0_targets",
                             "jumppad_9999999999999999999",
                             "teleport_0",
                             "teleport_-1_in",
                             "teleport_00_in",
                             "teleport_0_out_extra",
                             "door_a",
                             "door_00",
                             "door_-1",
                             "ladder_",
                             "ladder_00",
                             "lift_00",
                             "lift_0_end",
                             "lift_0_top_extra",
                             "pickup_ammo_1",
                             "pickup_small_health_",
                             "pickup_test_0",
                             "pickup_armor_-1",
                             "pickup_ammo_0foo"}) {
        bad.push_back(marker(name));
    }
    for (const auto& node : bad) {
        CAPTURE(node.name);
        std::string error;
        CHECK_FALSE(game::parse_map_markers(std::span{&node, 1}, error));
        CHECK_FALSE(error.empty());
    }
}

TEST_CASE("doors, ladders and lift stops have independent numbered slots", "[markers][traversal]") {
    auto metal = marker("door_1");
    metal.extras = R"({"metal":true})";
    auto ladder = marker("ladder_0");
    ladder.extras = R"({"outward":"-x"})";
    auto lift = marker("lift_0", {2, 0, 3});
    lift.transform[0].x = 2;
    lift.transform[1].y = 0.25f;
    const auto top = marker("lift_0_top", {2, 4, 3});
    std::vector nodes{metal, top, ladder, marker("door_0"), marker("ladder_1"), lift};
    for (std::size_t i = 2; i < game::kMaxDoors; ++i)
        nodes.push_back(marker("door_" + std::to_string(i)));
    std::string error;
    const auto map = game::parse_map_markers(nodes, error);
    REQUIRE(map);
    const auto& routes = map->traversal;
    REQUIRE(routes.doors.size() == game::kMaxDoors);
    CHECK_FALSE(routes.doors[0].metal);
    CHECK(routes.doors[1].metal);
    REQUIRE(routes.ladders.size() == 2);
    CHECK(routes.ladders[0].outward == glm::vec3(-1, 0, 0));
    CHECK(routes.ladders[1].outward == glm::vec3(0, 0, 1));
    REQUIRE(routes.lifts.size() == 1);
    CHECK(routes.lifts.front().center == glm::vec3(2, 0, 3));
    CHECK(routes.lifts.front().size == glm::vec3(2, 0.25f, 1));
    CHECK(routes.lifts.front().top == glm::vec3(2, 4, 3));
    nodes.push_back(marker("door_32"));
    CHECK_FALSE(game::parse_map_markers(nodes, error));
    CHECK(error.contains("door_32"));
}

TEST_CASE("traversal boxes reject gaps, invalid metadata and unsafe lift paths",
          "[markers][traversal]") {
    const auto reject = [](const std::vector<eng::GltfNode>& nodes) {
        std::string error;
        CHECK_FALSE(game::parse_map_markers(nodes, error));
        CHECK_FALSE(error.empty());
    };
    for (const auto* name : {"door_1", "ladder_1", "lift_0", "lift_0_top"})
        reject({marker(name), marker("spawn_0")});
    reject({marker("lift_1"), marker("lift_1_top", {0, 1, 0})});
    for (const auto* name : {"door_0", "ladder_0", "lift_0"}) {
        CAPTURE(name);
        std::vector nodes{marker(name)};
        if (nodes.front().name == "lift_0")
            nodes.push_back(marker("lift_0_top", {0, 4, 0}));
        auto& box = nodes.front();
        box.transform[0].x = -1;
        reject(nodes);
        box.transform[0].x = 1;
        box.extras = R"({"unknown":2})";
        reject(nodes);
    }
    auto door = marker("door_0");
    for (const auto* extras : {R"({"metal":1})", R"({"metal":true,"metal":false})", "{"}) {
        door.extras = extras;
        reject({door});
    }
    auto ladder = marker("ladder_0");
    for (const auto* extras : {R"({"outward":"+y"})", R"({"outward":1})"}) {
        ladder.extras = extras;
        reject({ladder});
    }
    for (glm::vec3 to : {glm::vec3{0, -1, 0}, glm::vec3{0, 0, 0}, glm::vec3{2, 4, 0},
                         glm::vec3{0, 4, 1}, glm::vec3{0, 127.75f, 0}})
        reject({marker("lift_0"), marker("lift_0_top", to)});
}

TEST_CASE("a closed door must clear each site by at least four metres", "[markers][traversal]") {
    auto door = marker("door_0", {5, 0, 0});
    door.transform[0].x = 2;
    std::string error;
    CHECK(game::parse_map_markers(std::array{door, marker("site_a")}, error));
    CHECK_FALSE(game::parse_map_markers(std::array{marker("site_b", {0.1f, 0, 0}), door}, error));
    CHECK(error.contains("site_b"));
}

TEST_CASE("traversal markers pair by number and use the exit's world facing",
          "[markers][traversal]") {
    auto east = marker("teleport_0_out", {7, 0, 1});
    east.transform[2] = {-3, 1, 0, 0};  // local -Z points east and down
    const std::array nodes{marker("jumppad_1_target", {6, 2, 7}),
                           east,
                           marker("jumppad_0"),
                           marker("teleport_1_in", {4, 0, 0}),
                           marker("jumppad_1", {2, 0, 0}),
                           marker("teleport_0_in", {-3, 0, 1}),
                           marker("teleport_1_out", {1, 0, 7}),
                           marker("jumppad_0_target", {-5, 2, 5})};
    std::string error;
    const auto parsed = game::parse_map_markers(nodes, error);
    INFO(error);
    REQUIRE(parsed);
    const auto& routes = parsed->traversal;
    REQUIRE(routes.pads.size() == 2);
    CHECK(routes.pads[0].position == glm::vec3(0));
    CHECK(routes.pads[0].target == glm::vec3(-5, 2, 5));
    CHECK(routes.pads[0].velocity.x < 0.0f);
    CHECK(routes.pads[1].position == glm::vec3(2, 0, 0));
    CHECK(routes.pads[1].target == glm::vec3(6, 2, 7));
    CHECK(routes.pads[1].velocity.x > 0.0f);
    REQUIRE(routes.teleporters.size() == 2);
    CHECK(routes.teleporters[0].entry == glm::vec3(-3, 0, 1));
    CHECK(routes.teleporters[0].exit == glm::vec3(7, 0, 1));
    CHECK(routes.teleporters[0].yaw == Catch::Approx(glm::radians(90.0f)));
    CHECK(routes.teleporters[1].yaw == 0.0f);
}

TEST_CASE("traversal pairs reject gaps, missing ends, invalid transforms and unreachable values",
          "[markers][traversal]") {
    const auto reject = [](const std::vector<eng::GltfNode>& nodes, const char* expected) {
        CAPTURE(expected);
        std::string error;
        CHECK_FALSE(game::parse_map_markers(nodes, error));
        CHECK(error.contains(expected));
    };
    reject({marker("jumppad_0")}, "jumppad_0_target");
    reject({marker("jumppad_0_target")}, "jumppad_0");
    reject({marker("teleport_0_in")}, "teleport_0_out");
    reject({marker("teleport_0_out")}, "teleport_0_in");
    reject({marker("jumppad_1"), marker("jumppad_1_target", {4, 2, 0})}, "jumppad_0");
    reject({marker("teleport_1_in"), marker("teleport_1_out", {4, 0, 0})}, "teleport_0_in");
    reject({marker("jumppad_0"), marker("jumppad_0_target")}, "overlaps");
    reject({marker("teleport_0_in"), marker("teleport_0_out", {0, 1, 0})}, "overlaps");
    reject({marker("teleport_0_in"), marker("teleport_0_out", {128, 0, 0})}, "teleport_0_out");
    reject({marker("jumppad_0", {-100, 0, 0}), marker("jumppad_0_target", {100, 0, 0})},
           "velocity");
    auto exit = marker("teleport_0_out", {6, 0, 0});
    exit.transform[2] = {0, 1, 0, 0};
    reject({marker("teleport_0_in"), exit}, "facing");
    exit.transform[2].x = std::numeric_limits<float>::quiet_NaN();
    reject({marker("teleport_0_in"), exit}, "facing");
}

TEST_CASE("arena03 has two routes to B and a walk-through portal between the outside lanes",
          "[markers][assets][traversal]") {
    const auto arena = test::load_arena("arena03.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    const auto& routes = markers.traversal;
    REQUIRE(routes.pads.size() == 2);
    CHECK(routes.pads[0].position == glm::vec3(-2.5f, 0.025f, -16.5f));
    CHECK(routes.pads[0].target == glm::vec3(-1.0f, 1.5f, -1.5f));
    CHECK(routes.pads[1].position == glm::vec3(2.5f, 0.025f, 16.5f));
    CHECK(routes.pads[1].target == glm::vec3(1.0f, 1.5f, 1.5f));
    REQUIRE(routes.teleporters.size() == 1);
    const auto& gate = routes.teleporters.front();
    CHECK(gate.entry == glm::vec3(0.0f, 0.025f, 16.5f));
    CHECK(gate.exit == glm::vec3(0.0f, 0.025f, -16.5f));

    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    game::PlayerState state;
    state.position = {0.0f, 0.0f, 14.0f};
    eng::CharacterController controller{world, state.position};
    game::InputCommand input;
    input.buttons = static_cast<std::uint16_t>(game::Button::Forward);
    input.yaw = glm::radians(180.0f);
    int crossings = 0;
    for (int i = 0; i < 60; ++i) {
        const auto event = game::advance_player(state, input, game::kTickSeconds, controller, world,
                                                game::kMove, routes);
        if (event.exit_yaw) {
            ++crossings;
            CHECK(state.position == gate.exit);
            input.yaw = *event.exit_yaw;
            CHECK(std::cos(input.yaw) == Catch::Approx(-1.0f));
        }
    }
    CHECK(crossings == 1);
    CHECK(state.on_ground);
    CHECK(state.position.z > gate.exit.z + 2.0f);
    CHECK(state.position.z < 0.0f);
}

TEST_CASE("Hardpoint requires at least two hills and rotates by consecutive numeric suffix",
          "[markers][hardpoint]") {
    std::string error;
    std::vector<eng::GltfNode> nodes{marker("spawn_0"), marker("hill_0")};
    const auto one = game::parse_map_markers(nodes, error);
    REQUIRE(one);
    const auto missing = game::marker_error(*one, game::MatchMode::Hardpoint);
    REQUIRE(missing);
    CHECK(missing->contains("hill_1"));
    nodes.push_back(marker("hill_2", {2, 0, 0}));
    REQUIRE_FALSE(game::parse_map_markers(nodes, error));
    CHECK(error.contains("hill_1"));
    nodes.push_back(marker("hill_1", {1, 0, 0}));
    for (std::size_t i = 3; i < game::kMaxHills; ++i)
        nodes.push_back(marker("hill_" + std::to_string(i), {static_cast<float>(i), 0, 0}));
    const auto parsed = game::parse_map_markers(nodes, error);
    REQUIRE(parsed);
    CHECK_FALSE(game::marker_error(*parsed, game::MatchMode::Hardpoint));
    REQUIRE(parsed->objectives.hills.size() == game::kMaxHills);
    for (std::size_t i = 0; i < game::kMaxHills; ++i)
        CHECK(parsed->objectives.hills[i].x == static_cast<float>(i));
    nodes.push_back(marker("hill_" + std::to_string(game::kMaxHills)));
    CHECK_FALSE(game::parse_map_markers(nodes, error));
}

TEST_CASE("a map supports sixteen numbered pickup slots and rejects a seventeenth", "[markers]") {
    std::vector<eng::GltfNode> nodes{marker("spawn_0")};
    for (std::size_t i = 0; i < 16; ++i)
        nodes.push_back(marker("pickup_small_health_" + std::to_string(i)));
    std::string error;
    const auto full = game::parse_map_markers(nodes, error);
    REQUIRE(full);
    CHECK(full->pickups.size() == 16);
    nodes.push_back(marker("pickup_armor_16"));
    CHECK_FALSE(game::parse_map_markers(nodes, error));
    CHECK(error.contains("pickup_armor_16"));
}

TEST_CASE("glass and crates share 64 consecutive slots in world space", "[markers][breakables]") {
    auto pane = marker("glass_0", {2, 3, 4});
    pane.transform[0].x = 0.1f;
    pane.transform[1].y = 2;
    pane.transform[2].z = 3;
    std::string error;
    std::vector<eng::GltfNode> nodes{marker("crate_1"), pane};
    for (std::size_t i = 2; i < game::kMaxBreakables; ++i)
        nodes.push_back(marker("crate_" + std::to_string(i)));
    const auto parsed = game::parse_map_markers(nodes, error);
    REQUIRE(parsed);
    REQUIRE(parsed->breakables.size() == 64);
    CHECK(parsed->breakables[0].kind == game::BreakKind::Glass);
    CHECK(parsed->breakables[0].center == glm::vec3(2, 3, 4));
    CHECK(parsed->breakables[0].size == glm::vec3(0.1f, 2, 3));
    CHECK(parsed->breakables[63].kind == game::BreakKind::Crate);
    nodes.push_back(marker("glass_64"));
    CHECK_FALSE(game::parse_map_markers(nodes, error));
    CHECK(error.contains("glass_64"));
}

TEST_CASE("breakable markers reject duplicate or missing slots and unusable boxes",
          "[markers][breakables]") {
    std::string error;
    const std::array duplicates{marker("glass_0"), marker("crate_0")};
    CHECK_FALSE(game::parse_map_markers(duplicates, error));
    CHECK(error.contains("duplicate"));
    for (const char* name : {"glass_1", "crate_", "glass_00", "crate_-1", "glass_1bad"}) {
        CAPTURE(name);
        CHECK_FALSE(game::parse_map_markers(std::array{marker(name)}, error));
    }
    auto piece = marker("crate_0");
    SECTION("permanent mesh") {
        piece.mesh = 0;
    }
    SECTION("rotation or shear") {
        piece.transform[1].x = 0.25f;
    }
    SECTION("zero") {
        piece.transform[2].z = 0;
    }
    SECTION("negative") {
        piece.transform[2].z = -1;
    }
    SECTION("non-finite") {
        piece.transform[0].x = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("corner outside pose range") {
        piece.transform[3].x = 127.75f;
    }
    CHECK_FALSE(game::parse_map_markers(std::array{piece}, error));
    CHECK(error.contains("crate_0"));
}

TEST_CASE("Arena04 exports the same removable cover in JSON and GLB",
          "[assets][markers][breakables]") {
    const auto arena = test::load_arena("arena04.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    REQUIRE(markers.breakables.size() == 4);
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto json = eng::read_text_file(*root / "maps" / "arena04.json");
    REQUIRE(json);
    std::string error;
    const auto map = game::read_box_map(*json, error);
    REQUIRE(map);
    const auto copy = game::read_box_map(game::write_box_map(*map), error);
    REQUIRE(copy);
    game::MapMarkers exported;
    const auto errors = game::validate_box_map(*copy, &exported);
    CAPTURE(errors);
    REQUIRE(errors.empty());
    REQUIRE(exported.breakables.size() == markers.breakables.size());
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    eng::PhysicsWorld boxes;
    game::add_box_collision(boxes, *copy);
    for (std::size_t i = 0; i < markers.breakables.size(); ++i) {
        CAPTURE(i);
        const auto& piece = markers.breakables[i];
        CHECK(piece.kind == (i < 2 ? game::BreakKind::Glass : game::BreakKind::Crate));
        CHECK(piece.kind == exported.breakables[i].kind);
        CHECK(piece.center == exported.breakables[i].center);
        CHECK(piece.size == exported.breakables[i].size);
        // No permanent copy should remain after the piece breaks.
        const auto start = piece.center + glm::vec3{0, 0, 2};
        CHECK_FALSE(world.raycast(start, {0, 0, -1}, 4));
        CHECK_FALSE(boxes.raycast(start, {0, 0, -1}, 4));
    }
}

TEST_CASE("editor validation checks routes with intact cover and enclosure without it",
          "[markers][breakables][box_map]") {
    auto map = game::starter_box_map();
    map.markers.push_back({"glass_0", {0, 1.5f, 4}, 0.0f, {4, 3, 0.1f}});
    auto& pane = map.markers.back();
    REQUIRE(game::validate_box_map(map).empty());
    SECTION("blocking a spawn") {
        pane.position = {-12, 1.5f, 11};
    }
    SECTION("sealing the west edge") {
        map.boxes.erase(map.boxes.begin() + 4);
        pane.position = {-16.5f, 2, 0};
        pane.size = {1, 4, 32};
    }
    SECTION("blocking every route between spawns") {
        pane.position = {0, 1.5f, 0};
        pane.size = {0.1f, 3, 32};
    }
    SECTION("rotated pane") {
        pane.yaw = 40;
    }
    SECTION("a permanent mesh with a marker name") {
        map.boxes.back().name = "crate_1";
    }
    CHECK_FALSE(game::validate_box_map(map).empty());
}

TEST_CASE("Surf starts and landings stand on safe decks inside the arena", "[markers][surf]") {
    for (const auto* file : {"surf_lab.glb", "surf_skyline.glb"}) {
        CAPTURE(file);
        const auto arena = test::load_arena(file);
        REQUIRE(arena);
        eng::PhysicsWorld world;
        game::add_map_collision(world, arena->first);
        const auto& markers = arena->second;
        REQUIRE_FALSE(markers.spawns.empty());
        const auto check_deck = [&](glm::vec3 feet) {
            CAPTURE(feet.x, feet.y, feet.z);
            const auto eye = feet + glm::vec3{0.0f, 1.6f, 0.0f};
            const auto floor = world.movement_raycast(eye, {0, -1, 0}, 2.0f);
            REQUIRE(floor);
            CHECK(floor->normal.y > 0.99f);
            CHECK(floor->position.y > markers.objectives.kill_height);
            CHECK_FALSE(world.movement_raycast(eye, {0, 1, 0}, 0.25f));
            for (const auto direction :
                 {glm::vec3{1, 0, 0}, glm::vec3{-1, 0, 0}, glm::vec3{0, 0, 1}, glm::vec3{0, 0, -1},
                  glm::vec3{0, 1, 0}}) {
                REQUIRE(world.movement_raycast(eye, direction, 1000.0f));
            }
        };
        for (const auto& start : markers.spawns)
            check_deck(start);
        for (const auto& gate : markers.surf_gates)
            check_deck(gate);
    }
}

TEST_CASE("Surf landings follow marker indices and accept feet on the deck", "[markers][surf]") {
    std::string error;
    const auto parsed = game::parse_map_markers(
        std::array{marker("surf_gate_1", {10, 2, -10}), marker("surf_gate_0", {0, 3, 0})}, error);
    REQUIRE(parsed);
    REQUIRE(parsed->surf_gates.size() == 2);
    const auto& finish = parsed->surf_gates.back();
    CHECK(finish == glm::vec3(10, 2, -10));
    CHECK(game::on_surf_gate({13, 2.1f, -6}, finish));
    CHECK_FALSE(game::on_surf_gate({14, 2.1f, -6}, finish));
    CHECK_FALSE(game::on_surf_gate({10, 3.1f, -10}, finish));
    CHECK_FALSE(game::on_surf_gate({10, 0, -10}, finish));
}

TEST_CASE("Surf gates reject gaps, duplicate indices and malformed markers", "[markers][surf]") {
    std::string error;
    for (const auto* name :
         {"surf_gate_1", "surf_gate_x", "surf_gate_0_1", "surf_gate_-1", "surf_gate_4294967295"}) {
        CHECK_FALSE(game::parse_map_markers(std::array{marker(name)}, error));
    }
    const auto first = marker("surf_gate_0");
    CHECK_FALSE(game::parse_map_markers(std::array{first, first}, error));
    auto mesh = first;
    mesh.mesh = 0;
    CHECK_FALSE(game::parse_map_markers(std::array{mesh}, error));
}

}  // namespace
