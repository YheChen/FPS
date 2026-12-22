#include "game/shared/zombies.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/shared/map_geometry.h"
#include "game/shared/nav.h"
#include "game/shared/protocol.h"
#include "tests/game/boxes.h"

namespace {

using Horde = std::array<std::optional<game::Zombie>, game::kMaxZombies>;

constexpr float kDt = 1.0f / 60.0f;

float flat(glm::vec3 a, glm::vec3 b) {
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

// A 30 m floor with a 16 m wall across the middle, x = 0, z in [-8, 8].
game::NavGrid walled_grid() {
    auto meshes = test::floor(15.0f);
    meshes.push_back(test::box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 16.0f}));
    return game::build_nav_grid(meshes);
}

std::vector<game::NavCell> goals_at(const game::NavGrid& grid, std::span<const glm::vec3> feet) {
    std::vector<game::NavCell> goals;
    for (const auto& at : feet)
        if (const auto cell = game::nearest_walkable(grid, at, 2.0f))
            goals.push_back(*cell);
    return goals;
}

// Every zombie stands on a walkable cell of the grid, at its floor.
void check_on_grid(const game::NavGrid& grid, const Horde& horde) {
    for (const auto& zombie : horde) {
        if (!zombie)
            continue;
        const auto cell = grid.cell_of(zombie->position);
        REQUIRE(cell);
        CHECK(grid.walkable(*cell));
    }
}

TEST_CASE("rounds grow in number, health and pace, and scale with the team", "[zombies]") {
    CHECK(game::zombie_round_total(0, 1) == 0);
    CHECK(game::zombie_round_total(1, 1) == 6);
    CHECK(game::zombie_round_total(2, 1) == 9);
    CHECK(game::zombie_round_total(10, 1) == 49);
    // Each extra player adds half a solo round, and the team is clamped.
    CHECK(game::zombie_round_total(10, 2) == 73);
    CHECK(game::zombie_round_total(10, 4) == 122);
    CHECK(game::zombie_round_total(10, 0) == game::zombie_round_total(10, 1));
    CHECK(game::zombie_round_total(10, 40) == game::zombie_round_total(10, 8));
    CHECK(game::zombie_round_total(game::kMaxZombieRound, 8) == game::kMaxZombieRoundSize);
    for (std::uint16_t round = 1; round < 60; ++round) {
        CAPTURE(round);
        CHECK(game::zombie_round_total(round + 1u, 1) > game::zombie_round_total(round, 1));
        CHECK(game::zombie_round_total(round, 3) > game::zombie_round_total(round, 2));
        CHECK(game::zombie_health(round + 1u) > game::zombie_health(round));
        CHECK(game::zombie_min_speed(round + 1u) >= game::zombie_min_speed(round));
        CHECK(game::zombie_max_speed(round + 1u) >= game::zombie_max_speed(round));
        CHECK(game::zombie_spawn_gap(round + 1u) <= game::zombie_spawn_gap(round));
    }
    CHECK(game::zombie_health(1) == 100.0f);
    CHECK(game::zombie_health(10) == 370.0f);
    CHECK(std::abs(game::zombie_health(11) - 370.0f * 1.07f) < 0.01f);
    CHECK(game::zombie_health(game::kMaxZombieRound) == 1'000'000.0f);
    CHECK(game::zombie_min_speed(1) == 1.2f);
    CHECK(game::zombie_max_speed(1) == 1.6f);
    CHECK(game::zombie_min_speed(80) == 3.2f);
    CHECK(game::zombie_max_speed(80) == 5.4f);
    CHECK(game::zombie_spawn_gap(1) == 120);
    CHECK(game::zombie_spawn_gap(200) == 15);
}

TEST_CASE("each round has a repeatable team mix and every fifth opens with exactly one boss",
          "[zombies][specials]") {
    using Kind = game::ZombieKind;
    CHECK(game::zombie_round_kind(0, 1, 0) == Kind::Walker);
    bool team_matters = false;
    for (const std::size_t team : std::array<std::size_t, 3>{1, 2, game::kMaxZombiePlayers}) {
        for (std::uint16_t wave = 1; wave <= 15; ++wave) {
            CAPTURE(team, wave);
            std::array<std::size_t, 6> counts{};
            for (std::size_t i = 0; i < game::zombie_round_total(wave, team); ++i) {
                const auto kind = game::zombie_round_kind(wave, team, i);
                CHECK(kind == game::zombie_round_kind(wave, team, i));
                if (kind != game::zombie_round_kind(wave, 1, i))
                    team_matters = true;
                ++counts.at(static_cast<std::size_t>(kind));
            }
            CHECK(counts[0] > 0);
            CHECK((counts[1] > 0) == (wave >= 2));
            CHECK((counts[2] > 0) == (wave >= 3));
            CHECK((counts[3] > 0) == (wave >= 4));
            CHECK((counts[4] > 0) == (wave >= 5));
            CHECK(counts[5] == (wave % 5 == 0 ? 1u : 0u));
            CHECK((game::zombie_round_kind(wave, team, 0) == Kind::Boss) == (wave % 5 == 0));
        }
    }
    CHECK(team_matters);
}

TEST_CASE("specials change pace, hit volumes and armour relative to a walker",
          "[zombies][specials]") {
    using Kind = game::ZombieKind;
    const game::NavGrid grid;
    const auto walker = game::make_zombie(grid, 3, 5, {});
    const auto runner = game::make_zombie(grid, 3, 5, {}, Kind::Runner);
    auto brute = game::make_zombie(grid, 3, 5, {}, Kind::Brute);
    REQUIRE(walker);
    REQUIRE(runner);
    REQUIRE(brute);
    CHECK(runner->health < walker->health);
    CHECK(runner->speed > walker->speed);
    CHECK(brute->speed < walker->speed);
    CHECK(game::zombie_radius(Kind::Brute) > game::zombie_radius(Kind::Runner));
    CHECK(game::zombie_height(Kind::Boss) > game::zombie_height(Kind::Walker));
    brute->yaw = 0.0f;
    CHECK(game::zombie_damage_scale(*brute, {0, 1, -2}) == 0.25f);
    CHECK(game::zombie_damage_scale(*brute, {0, 1, 2}) == 1.5f);
    brute->yaw = std::numbers::pi_v<float>;
    CHECK(game::zombie_damage_scale(*brute, {0, 1, 2}) == 0.25f);
    CHECK(game::zombie_boss_view(*brute) == game::ZombieBossView{});
}

TEST_CASE("spitters commit their aim and bloaters commit their blast at the warning",
          "[zombies][specials]") {
    using Kind = game::ZombieKind;
    const auto grid = game::build_nav_grid(test::floor(12.0f));
    const game::FlowField flow;
    for (const auto kind : {Kind::Bloater, Kind::Spitter}) {
        CAPTURE(kind);
        Horde horde;
        horde[2] = game::make_zombie(grid, 7, 5, {}, kind);
        REQUIRE(horde[2]);
        horde[2]->state = game::ZombieState::Chasing;
        const glm::vec3 original{0, 0, kind == Kind::Bloater ? -1.9f : -8.0f};
        std::array prey{game::ZombiePrey{0, original}};
        const auto step = [&] { return game::step_horde(horde, grid, flow, prey, kDt); };
        step();
        REQUIRE(horde[2]->state == game::ZombieState::WindUp);
        prey.front().feet.x = 6.0f;
        for (int tick = 1; tick < game::zombie_windup_ticks(kind); ++tick) {
            const auto events = step();
            CHECK(events.bursts.empty());
            CHECK(events.spits.empty());
        }
        const auto release = step();
        CHECK(release.strikes.empty());
        CHECK(horde[2]->aim == original);
        CHECK(horde[2]->state == game::ZombieState::Recover);
        if (kind == Kind::Bloater) {
            CHECK(release.bursts == std::vector<std::size_t>{2});
            CHECK(release.spits.empty());
        } else {
            CHECK(release.spits == std::vector<std::size_t>{2});
            CHECK(release.bursts.empty());
        }
    }
}

TEST_CASE("a boss charge commits to a lane, then exposes the boss even on a miss",
          "[zombies][specials][boss]") {
    using game::BossAction;
    using game::ZombieKind;
    using game::ZombieState;
    const auto grid = game::build_nav_grid(test::floor(14.0f));
    game::FlowField flow;
    Horde horde;
    auto& boss = horde[0];
    boss = game::make_zombie(grid, 9, 5, {}, ZombieKind::Boss, 2);
    const auto solo = game::make_zombie(grid, 9, 5, {}, ZombieKind::Boss, 1);
    REQUIRE(boss);
    REQUIRE(solo);
    CHECK(boss->health > solo->health);
    CHECK(game::zombie_boss_view(*boss).health == 1000);
    boss->health *= 0.5f;
    boss->state = ZombieState::Chasing;
    std::array prey{game::ZombiePrey{3, {0, 0, -6}}};
    const auto step = [&] { return game::step_horde(horde, grid, flow, prey, kDt); };
    step();
    REQUIRE(boss->state == ZombieState::WindUp);
    const auto warning = game::zombie_boss_view(*boss);
    CHECK(warning.health == 500);
    CHECK(warning.action == BossAction::Charge);
    CHECK(warning.ticks == game::kBossChargeWindUpTicks);
    CHECK(game::zombie_damage_scale(*boss, {}) == 0.25f);
    bool dodged = false;
    SECTION("sidestep during the warning") {
        prey.front().feet.x = 2.0f;
        dodged = true;
    }
    SECTION("remain in the lane") {}
    for (int tick = 0; tick < game::kBossChargeWindUpTicks; ++tick)
        CHECK(step().strikes.empty());
    REQUIRE(boss->state == ZombieState::Charging);
    int hits = 0;
    for (int tick = 0; tick < game::kBossChargeTicks && boss->state == ZombieState::Charging;
         ++tick) {
        const auto result = step();
        for (const auto& hit : result.strikes) {
            ++hits;
            CHECK(hit.player == 3);
            CHECK(hit.damage == 65.0f);
        }
    }
    CHECK(hits == (dodged ? 0 : 1));
    CHECK(std::abs(boss->position.x) < 0.001f);
    CHECK(boss->position.z < -4.9f);
    REQUIRE(boss->state == ZombieState::Recover);
    CHECK(game::zombie_boss_view(*boss).action == BossAction::Open);
    CHECK(game::zombie_damage_scale(*boss, {}) == 2.0f);
    for (int tick = 0; tick < game::kBossOpenTicks; ++tick)
        step();
    CHECK(game::zombie_boss_view(*boss).action == BossAction::None);
    CHECK(game::zombie_boss_view(*boss).ticks == 0);
    CHECK(game::zombie_damage_scale(*boss, {}) == 0.25f);
    boss->health = 0.01f;
    CHECK(game::zombie_boss_view(*boss).health == 1);
    boss->state = ZombieState::Dying;
    CHECK(game::zombie_boss_view(*boss) == game::ZombieBossView{});
}

TEST_CASE("a warned slam reaches the players still nearby on the same side of a wall",
          "[zombies][specials][boss]") {
    using game::ZombieState;
    const auto grid = walled_grid();
    game::FlowField flow;
    Horde horde;
    horde[0] = game::make_zombie(grid, 7, 5, {-1.5f, 0, 0}, game::ZombieKind::Boss);
    REQUIRE(horde[0]);
    horde[0]->state = ZombieState::Chasing;
    std::array prey{game::ZombiePrey{0, {-1.5f, 0, 1}}, game::ZombiePrey{1, {-1.5f, 0, -2}},
                    game::ZombiePrey{2, {1.5f, 0, 0}}, game::ZombiePrey{3, {-1.5f, 0, 2.5f}}};
    const auto step = [&] { return game::step_horde(horde, grid, flow, prey, kDt); };
    step();
    REQUIRE(horde[0]->state == ZombieState::WindUp);
    CHECK(game::zombie_boss_view(*horde[0]).action == game::BossAction::Slam);
    prey[3].feet.z = game::kBossSlamRadius + 0.1f;
    for (int tick = 1; tick < game::kBossSlamWindUpTicks; ++tick)
        CHECK(step().strikes.empty());
    const auto slam = step();
    REQUIRE(slam.strikes.size() == 2);
    CHECK(slam.strikes[0].player == 0);
    CHECK(slam.strikes[1].player == 1);
    CHECK(slam.strikes[0].damage == 55.0f);
    CHECK(game::zombie_boss_view(*horde[0]).action == game::BossAction::Open);
}

TEST_CASE("each zombie keeps its own pace inside the round's range", "[zombies]") {
    for (const std::uint16_t round : std::array<std::uint16_t, 3>{1, 5, 20}) {
        float slowest = 100.0f;
        float fastest = 0.0f;
        for (std::uint16_t serial = 1; serial <= 200; ++serial) {
            const float pace = game::zombie_speed(round, serial);
            CHECK(pace == game::zombie_speed(round, serial));  // a pure function of the serial
            CHECK(pace >= game::zombie_min_speed(round));
            CHECK(pace <= game::zombie_max_speed(round));
            slowest = std::min(slowest, pace);
            fastest = std::max(fastest, pace);
        }
        CHECK(fastest - slowest >
              0.5f * (game::zombie_max_speed(round) - game::zombie_min_speed(round)));
    }
}

TEST_CASE("the pool cap, regeneration and XP follow the team and the round", "[zombies]") {
    CHECK(game::zombie_live_cap(1) == 20);
    CHECK(game::zombie_live_cap(4) == 38);
    CHECK(game::zombie_live_cap(8) <= game::kMaxZombies);
    CHECK(game::zombie_live_cap(100) == game::zombie_live_cap(8));
    CHECK(game::zombie_regen(50.0f, 100.0f, game::kZombieRegenDelayTicks - 1) == 50.0f);
    CHECK(game::zombie_regen(50.0f, 100.0f, game::kZombieRegenDelayTicks) ==
          50.0f + game::kZombieRegenPerTick);
    CHECK(game::zombie_regen(99.9f, 100.0f, 10'000) == 100.0f);
    CHECK(game::zombie_regen(0.0f, 100.0f, 10'000) == 0.0f);  // the downed are not healed
    CHECK(game::zombies_xp(0, 0, 1) == 0);
    CHECK(game::zombies_xp(30, 2, 15, true) == game::zombies_xp(30, 2, 15, false) + 200);
    CHECK(game::zombies_xp(30, 2, 6) == 30 * 10 + 2 * 150 + 5 * 100);
    CHECK(game::zombies_xp(0xffffffffu, 0xffffffffu, game::kMaxZombieRound) == 1'000'000);
}

TEST_CASE("the wire form keeps zombies within a centimetre and the heading within a step",
          "[zombies]") {
    const auto grid = game::build_nav_grid(test::floor(20.0f));
    for (const float yaw : {0.0f, 1.0f, -2.5f, 3.1f, 6.0f}) {
        auto zombie = game::make_zombie(grid, 17, 3, {3.21f, 0.0f, -7.654f});
        REQUIRE(zombie);
        zombie->state = game::ZombieState::Chasing;
        zombie->yaw = yaw;
        const auto view = game::zombie_view(*zombie);
        CHECK(view.serial == 17);
        CHECK(flat(game::zombie_feet(view), zombie->position) < 0.01f);
        CHECK(std::abs(game::zombie_feet(view).y - zombie->position.y) < 0.01f);
        constexpr float tau = 2.0f * std::numbers::pi_v<float>;
        CHECK(std::abs(std::remainder(game::zombie_yaw(view) - yaw, tau)) <= tau / 512.0f + 1e-4f);
    }
}

TEST_CASE("a zombie rises out of the floor before it can walk", "[zombies]") {
    const auto grid = game::build_nav_grid(test::floor(20.0f));
    Horde horde;
    horde[0] = game::make_zombie(grid, 1, 1, {0.0f, 0.0f, 0.0f});
    REQUIRE(horde[0]);
    CHECK(horde[0]->state == game::ZombieState::Rising);
    // Its body starts a full height down and climbs as the timer runs.
    CHECK(game::zombie_body(*horde[0]).y == horde[0]->position.y - game::kZombieHeight);
    game::FlowField flow;
    const std::array prey_feet{glm::vec3{8.0f, 0.0f, 0.0f}};
    const auto goals = goals_at(grid, prey_feet);
    flow.build(grid, goals);
    const std::array prey{game::ZombiePrey{0, prey_feet[0]}};
    const auto start = horde[0]->position;
    float last = game::zombie_body(*horde[0]).y;
    for (int tick = 0; tick + 1 < game::kZombieRiseTicks; ++tick) {
        game::step_horde(horde, grid, flow, prey, kDt);
        CHECK(horde[0]->state == game::ZombieState::Rising);
        CHECK(horde[0]->position == start);
        CHECK(game::zombie_body(*horde[0]).y > last);
        last = game::zombie_body(*horde[0]).y;
    }
    game::step_horde(horde, grid, flow, prey, kDt);
    CHECK(horde[0]->state == game::ZombieState::Chasing);
    CHECK(game::zombie_body(*horde[0]) == horde[0]->position);
}

TEST_CASE("the flow field leads around a wall to the nearest player", "[zombies]") {
    const auto grid = walled_grid();
    const std::array prey_feet{glm::vec3{10.0f, 0.0f, 0.0f}};
    game::FlowField flow;
    flow.build(grid, goals_at(grid, prey_feet));
    REQUIRE_FALSE(flow.empty());
    const auto start = grid.cell_of({-10.0f, 0.0f, 0.0f});
    REQUIRE(start);
    const auto goal = grid.cell_of(prey_feet[0]);
    REQUIRE(goal);
    CHECK(flow.distance(grid, *goal) == 0);
    // Straight through is 20 m; around either end of the wall is longer.
    CHECK(flow.distance(grid, *start) > 20 * 2 * 10);
    // Following next() from the start reaches the goal without touching the wall.
    auto cell = *start;
    int steps = 0;
    while (flow.distance(grid, cell) != 0 && steps < 400) {
        const auto next = flow.next(grid, cell);
        REQUIRE(next);
        CHECK(flow.distance(grid, *next) < flow.distance(grid, cell));
        CHECK(grid.walkable(*next));
        cell = *next;
        ++steps;
    }
    CHECK(flow.distance(grid, cell) == 0);
    // A goal nobody can reach leaves the cell unreached.
    game::FlowField none;
    none.build(grid, {});
    CHECK(none.distance(grid, *start) == game::FlowField::kUnreached);
    CHECK_FALSE(none.next(grid, *start));
}

TEST_CASE("a search bounded to the horde's cells steers exactly as a full one", "[zombies]") {
    auto grid = walled_grid();
    const std::array prey_feet{glm::vec3{10.0f, 0.0f, 0.0f}};
    const auto goals = goals_at(grid, prey_feet);
    game::FlowField full;
    full.build(grid, goals);
    std::vector<game::NavCell> horde;
    for (const auto& at : {glm::vec3{-10.0f, 0.0f, 0.0f}, glm::vec3{6.0f, 0.0f, 3.0f},
                           glm::vec3{-4.0f, 0.0f, -12.0f}})
        horde.push_back(*game::nearest_walkable(grid, at));
    game::FlowField bounded;
    bounded.build(grid, goals, horde);
    for (const auto& cell : horde) {
        CHECK(bounded.distance(grid, cell) == full.distance(grid, cell));
        CHECK(bounded.next(grid, cell) == full.next(grid, cell));
        // Every step on the way stays the same.
        auto at = cell;
        while (full.distance(grid, at) != 0) {
            const auto step = full.next(grid, at);
            REQUIRE(step);
            CHECK(bounded.next(grid, at) == step);
            at = *step;
        }
    }
    // Farther cells were never needed, so the search stopped short of them.
    const auto far = game::nearest_walkable(grid, {-14.0f, 0.0f, 14.0f});
    REQUIRE(far);
    CHECK(full.distance(grid, *far) != game::FlowField::kUnreached);
    CHECK(bounded.distance(grid, *far) == game::FlowField::kUnreached);

    // A grid that changes is relinked: a new wall closes the north end.
    auto meshes = test::floor(15.0f);
    meshes.push_back(test::box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 16.0f}));
    meshes.push_back(test::box({0.0f, 2.0f, 11.5f}, {1.0f, 4.0f, 7.0f}));
    grid = game::build_nav_grid(meshes);
    full.unlink();
    full.build(grid, goals_at(grid, prey_feet));
    const auto start = game::nearest_walkable(grid, {-10.0f, 0.0f, 0.0f});
    REQUIRE(start);
    auto at = *start;
    while (full.distance(grid, at) != 0) {
        const auto step = full.next(grid, at);
        REQUIRE(step);
        CHECK(grid.center_of(*step).z < 8.0f);  // only round the open south end
        at = *step;
    }
}

TEST_CASE("zombies reach a player around obstacles, keep apart and never leave the grid",
          "[zombies]") {
    const auto grid = walled_grid();
    const glm::vec3 player{10.0f, 0.0f, 0.0f};
    const std::array prey_feet{player};
    const std::array prey{game::ZombiePrey{3, player}};
    game::FlowField flow;
    flow.build(grid, goals_at(grid, prey_feet));
    Horde horde;
    // Eight on the far side of the wall, spawned in a tight knot.
    for (std::uint16_t i = 0; i < 8; ++i) {
        const glm::vec3 at{-10.0f + 0.1f * static_cast<float>(i % 3), 0.0f,
                           0.1f * static_cast<float>(i / 3)};
        horde[i] = game::make_zombie(grid, static_cast<std::uint16_t>(i + 1), 6, at);
        REQUIRE(horde[i]);
    }
    std::optional<int> first_arrival;
    std::optional<int> first_swing;
    for (int tick = 0; tick < 60 * 40 && !first_swing; ++tick) {
        const auto result = game::step_horde(horde, grid, flow, prey, kDt);
        CHECK(result.lost.empty());
        check_on_grid(grid, horde);
        for (const auto& zombie : horde) {
            if (!zombie)
                continue;
            // The wall is solid: nobody is ever inside it.
            CHECK((std::abs(zombie->position.x) > 0.5f || std::abs(zombie->position.z) > 8.0f));
            if (!first_arrival && flat(zombie->position, player) < 2.0f)
                first_arrival = tick;
            if (zombie->state == game::ZombieState::WindUp && !first_swing)
                first_swing = tick;
        }
    }
    REQUIRE(first_arrival);
    REQUIRE(first_swing);
    // Rising takes a second; round 6 walks at 1.8-3.1 m/s and the way around
    // is about 25 m.
    CHECK(*first_arrival < 60 * 20);

    // Crowded at the player, they hold apart rather than stack.
    for (int tick = 0; tick < 60 * 3; ++tick)
        game::step_horde(horde, grid, flow, prey, kDt);
    check_on_grid(grid, horde);
    float closest = 100.0f;
    for (std::size_t a = 0; a < horde.size(); ++a)
        for (std::size_t b = a + 1; b < horde.size(); ++b)
            if (horde[a] && horde[b])
                closest = std::min(closest, flat(horde[a]->position, horde[b]->position));
    CHECK(closest > 0.3f);
}

TEST_CASE("a zombie never steps off the walkable cells, even pushed toward a wall", "[zombies]") {
    const auto grid = walled_grid();
    auto zombie = game::make_zombie(grid, 5, 1, {-1.5f, 0.0f, 2.0f});
    REQUIRE(zombie);
    for (int i = 0; i < 200; ++i) {
        game::slide_on_grid(grid, *zombie, {0.05f, 0.013f});
        const auto cell = grid.cell_of(zombie->position);
        REQUIRE(cell);
        CHECK(grid.walkable(*cell));
        CHECK(zombie->position.x < -0.5f);
    }
    // It slid along the wall rather than stopping dead.
    CHECK(zombie->position.z > 3.0f);
}

TEST_CASE("a swing lands only on a player still in reach when the wind-up ends", "[zombies]") {
    const auto grid = game::build_nav_grid(test::floor(20.0f));
    Horde horde;
    horde[0] = game::make_zombie(grid, 9, 1, {0.0f, 0.0f, 0.0f});
    REQUIRE(horde[0]);
    horde[0]->state = game::ZombieState::Chasing;
    horde[0]->state_ticks = 0;
    const glm::vec3 near{0.0f, 0.0f, -1.0f};
    game::FlowField flow;
    const std::array feet{near};
    flow.build(grid, goals_at(grid, feet));

    SECTION("standing still") {
        const std::array prey{game::ZombiePrey{2, near}};
        auto result = game::step_horde(horde, grid, flow, prey, kDt);
        REQUIRE(horde[0]->state == game::ZombieState::WindUp);
        CHECK(horde[0]->target == 2);
        int strikes = 0;
        for (int tick = 0; tick < game::kZombieWindUpTicks + 2; ++tick) {
            result = game::step_horde(horde, grid, flow, prey, kDt);
            for (const auto& strike : result.strikes) {
                CHECK(strike.zombie == 0);
                CHECK(strike.player == 2);
                ++strikes;
            }
        }
        CHECK(strikes == 1);
        CHECK(horde[0]->state == game::ZombieState::Recover);
    }
    SECTION("stepping back out of reach") {
        std::array prey{game::ZombiePrey{2, near}};
        game::step_horde(horde, grid, flow, prey, kDt);
        REQUIRE(horde[0]->state == game::ZombieState::WindUp);
        prey[0].feet = {0.0f, 0.0f, -(game::kZombieStrikeReach + 0.2f)};
        for (int tick = 0; tick < game::kZombieWindUpTicks + 2; ++tick)
            CHECK(game::step_horde(horde, grid, flow, prey, kDt).strikes.empty());
        CHECK(horde[0]->state != game::ZombieState::WindUp);
    }
    SECTION("zombies never hurt each other") {
        // A second zombie in reach is not prey.
        horde[1] = game::make_zombie(grid, 10, 1, {0.0f, 0.0f, -0.9f});
        REQUIRE(horde[1]);
        horde[1]->state = game::ZombieState::Chasing;
        const std::array<game::ZombiePrey, 0> nobody{};
        for (int tick = 0; tick < 120; ++tick)
            CHECK(game::step_horde(horde, grid, flow, nobody, kDt).strikes.empty());
        CHECK(horde[0]->state == game::ZombieState::Chasing);
    }
}

TEST_CASE("a dying zombie is removed when its fall ends, and lost ones are reported", "[zombies]") {
    const auto grid = walled_grid();
    Horde horde;
    horde[3] = game::make_zombie(grid, 4, 1, {-5.0f, 0.0f, 0.0f});
    REQUIRE(horde[3]);
    horde[3]->state = game::ZombieState::Dying;
    horde[3]->state_ticks = game::kZombieDyingTicks;
    game::FlowField flow;  // nothing to chase
    const std::array<game::ZombiePrey, 0> nobody{};
    for (int tick = 0; tick + 1 < game::kZombieDyingTicks; ++tick)
        game::step_horde(horde, grid, flow, nobody, kDt);
    CHECK(horde[3]);
    game::step_horde(horde, grid, flow, nobody, kDt);
    CHECK_FALSE(horde[3]);

    // With no way to anyone, a zombie gives up after kZombieLostTicks.
    horde[0] = game::make_zombie(grid, 6, 1, {-5.0f, 0.0f, 0.0f});
    REQUIRE(horde[0]);
    horde[0]->state = game::ZombieState::Chasing;
    std::size_t reported = 0;
    for (int tick = 0; tick < game::kZombieLostTicks + 1; ++tick)
        reported += game::step_horde(horde, grid, flow, nobody, kDt).lost.size();
    CHECK(reported >= 1);
}

TEST_CASE("the horde moves identically every run", "[zombies]") {
    const auto grid = walled_grid();
    const auto run = [&] {
        Horde horde;
        for (std::uint16_t i = 0; i < 12; ++i)
            horde[i] = game::make_zombie(grid, static_cast<std::uint16_t>(100 + i), 4,
                                         {-12.0f + static_cast<float>(i), 0.0f, -6.0f});
        const std::array feet{glm::vec3{9.0f, 0.0f, 5.0f}, glm::vec3{9.0f, 0.0f, -9.0f}};
        game::FlowField flow;
        flow.build(grid, goals_at(grid, feet));
        const std::array prey{game::ZombiePrey{0, feet[0]}, game::ZombiePrey{1, feet[1]}};
        for (int tick = 0; tick < 600; ++tick)
            game::step_horde(horde, grid, flow, prey, kDt);
        std::vector<game::ZombieView> views;
        for (const auto& zombie : horde)
            if (zombie)
                views.push_back(game::zombie_view(*zombie));
        return views;
    };
    const auto first = run();
    CHECK(first.size() == 12);
    CHECK(first == run());
}

}  // namespace
