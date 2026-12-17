#include "game/shared/survival.h"

#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/nav.h"
#include "game/shared/weapon.h"
#include "tests/game/boxes.h"

namespace {

using game::BotSkill;
using game::ReviveResult;
using Inputs = std::array<game::Interaction, game::kMaxPlayers>;

TEST_CASE("survival waves grow by two and add a rocket boss every fifth wave", "[survival]") {
    CHECK(game::survival_wave_size(0) == 0);
    CHECK(game::survival_wave_size(game::kMaxSurvivalWave) == 64005);
    for (std::uint16_t wave = 1; wave <= 15; ++wave) {
        CAPTURE(wave);
        const bool boss_wave = wave % 5 == 0;
        const auto count = game::survival_wave_size(wave);
        REQUIRE(count == 4 + 2 * wave + (boss_wave ? 1 : 0));
        for (std::uint16_t i = 0; i < count; ++i) {
            const auto enemy = game::survival_enemy(wave, i);
            CHECK(enemy.boss == (boss_wave && i == 0));
            CHECK((enemy.weapon == game::kRocketSlot) == enemy.boss);
            CHECK(enemy.weapon < game::kMaxWeapons);
            CHECK(enemy.weapon != game::kKnifeSlot);
            constexpr std::array curve{BotSkill::Easy, BotSkill::Normal, BotSkill::Hard,
                                       BotSkill::Deadly, BotSkill::Deadly};
            CHECK(enemy.skill == curve[(wave - 1u) / 3u]);
        }
    }
}

TEST_CASE("each enemy's gun depends on wave and ordinal, even when slots refill", "[survival]") {
    constexpr std::array opening{game::kSmgSlot,    game::kPistolSlot, game::kPistolSlot,
                                 game::kPistolSlot, game::kPistolSlot, game::kPistolSlot};
    for (std::uint16_t i = 0; i < opening.size(); ++i)
        CHECK(game::survival_enemy(1, i).weapon == opening[i]);
    CHECK(game::survival_enemy(2, 2).weapon == game::kSmgSlot);
    CHECK(game::survival_enemy(4, 3).weapon == game::kShotgunSlot);
    CHECK(game::survival_enemy(7, 17).weapon == game::kSniperSlot);
    CHECK(game::survival_enemy(7, 0).weapon == game::kLmgSlot);
    CHECK(game::survival_enemy(7, 17).weapon == game::kSniperSlot);
}

TEST_CASE("every human must be 15 metres away and have no sight of the spawn", "[survival]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 2, -7}, {2, 2, 0.1f});
    std::array humans{glm::vec3{0, 0, 0}, glm::vec3{0, 0, 1}};
    const glm::vec3 spawn{0, 0, -15};
    CHECK(game::safe_survival_spawn(world, spawn, humans));
    humans[1].z = -0.01f;
    CHECK_FALSE(game::safe_survival_spawn(world, spawn, humans));
    humans[1] = {15, 0, -15};
    CHECK_FALSE(game::safe_survival_spawn(world, spawn, humans));
}

TEST_CASE("partial cover never hides a survival spawn", "[survival]") {
    eng::PhysicsWorld world;
    const std::array humans{glm::vec3{0, 0, 0}};
    SECTION("a head over low cover") {
        world.add_static_box({0, 0.8f, -10}, {2, 0.8f, 0.1f});
    }
    SECTION("a shoulder past the edge of a pillar") {
        world.add_static_box({0, 2, -10}, {0.1f, 2, 0.1f});
    }
    SECTION("a gap at waist height") {
        world.add_static_box({0, 0.6f, -10}, {2, 0.6f, 0.1f});
        world.add_static_box({0, 2.3f, -10}, {2, 1.0f, 0.1f});
    }
    SECTION("feet visible only to a crouched human") {
        world.add_static_box({0, 2, -10}, {2, 1.3f, 0.1f});
    }
    CHECK_FALSE(game::safe_survival_spawn(world, {0, 0, -20}, humans));
}

TEST_CASE("survival uses free markers, then hidden walkable floor or waits", "[survival][nav]") {
    const std::array humans{glm::vec3{0, 0, 9}};
    const std::array markers{glm::vec3{0, 0, 8}, glm::vec3{0, 0, -9}};
    const std::array occupied{markers[1]};
    auto meshes = test::floor(12);
    meshes.push_back(test::box({0, 2, 0}, {14, 4, 0.5f}));
    eng::PhysicsWorld world;
    for (const auto& [mesh, transform] : meshes)
        world.add_static_mesh(mesh, transform);
    const auto nav = game::build_nav_grid(meshes);

    CHECK(game::survival_spawn(world, nav, markers, humans, {}, 0) == markers[1]);
    CHECK_FALSE(game::survival_spawn(world, {}, markers, humans, occupied, 0));
    CHECK_FALSE(game::survival_spawn(world, nav, markers, {}, {}, 0));
    const auto point = game::survival_spawn(world, nav, markers, humans, occupied, 0);
    REQUIRE(point);
    CHECK(glm::distance(*point, humans[0]) >= 15.0f);
    CHECK(glm::distance(*point, occupied[0]) >= 1.0f);
    CHECK(game::safe_survival_spawn(world, *point, humans));
    CHECK_FALSE(game::find_path(nav, *point, humans[0]).empty());
    CHECK(game::survival_spawn(world, nav, markers, humans, occupied, 0) == point);
    CHECK_FALSE(game::survival_spawn(eng::PhysicsWorld{}, nav, markers, humans, {}, 0));
}

TEST_CASE("a revive takes three uninterrupted seconds even on the last bleed tick", "[survival]") {
    game::Contestants players{};
    players[1] = {game::Team::A, {2.5f, 0, 0}, true};
    game::Downed down{game::kBleedTicks};
    Inputs inputs{};
    for (int tick = 1; tick <= 899; ++tick) {
        inputs[1].use = tick > 720;
        REQUIRE(game::advance_revive(down, {}, players, inputs) == ReviveResult::Waiting);
    }
    CHECK(down.bleed_ticks == 1);
    CHECK(down.revive_ticks == 179);
    SECTION("the last possible revive beats the clock") {
        inputs[1].use = true;
        CHECK(game::advance_revive(down, {}, players, inputs) == ReviveResult::Revived);
    }
    SECTION("one missed tick bleeds out at exactly fifteen seconds") {
        inputs[1].use = false;
        CHECK(game::advance_revive(down, {}, players, inputs) == ReviveResult::BledOut);
    }
    CHECK(down.bleed_ticks == 0);
    CHECK(down.revive_ticks == 0);
    CHECK(down.reviver == game::kNoPlayer);
    CHECK(game::advance_revive(down, {}, players, inputs) == ReviveResult::Waiting);
}

TEST_CASE("a broken hold loses revive progress without pausing bleed-out", "[survival]") {
    game::Contestants players{};
    players[1] = {game::Team::A, {2.5f, 0, 0}, true};
    game::Downed down{200, 179, 1};
    Inputs inputs{};
    inputs[1].use = true;
    SECTION("released Use") {
        inputs[1].use = false;
    }
    SECTION("moved") {
        inputs[1].moved = true;
    }
    SECTION("damaged") {
        inputs[1].damaged = true;
    }
    SECTION("out of range") {
        players[1].position.x = 2.51f;
    }
    SECTION("rescuer went down") {
        players[1].alive = false;
    }
    SECTION("slot now occupied by an enemy") {
        players[1].team = game::Team::B;
    }
    REQUIRE(game::advance_revive(down, {}, players, inputs) == ReviveResult::Waiting);
    CHECK(down.revive_ticks == 0);
    CHECK(down.reviver == game::kNoPlayer);
    CHECK(down.bleed_ticks == 199);
}

TEST_CASE("one rescuer keeps their own hold and can help only one ally at a time", "[survival]") {
    game::Contestants players{};
    players[1] = players[2] = {game::Team::A, {}, true};
    Inputs inputs{};
    game::Downed first{game::kBleedTicks}, second{game::kBleedTicks};
    inputs[2].use = true;
    game::advance_revive(first, {}, players, inputs);
    game::advance_revive(second, {}, players, inputs);
    CHECK(first.reviver == 2);
    CHECK(second.revive_ticks == 0);
    inputs[1].use = inputs[2].use = true;
    game::advance_revive(first, {}, players, inputs);
    CHECK(first.reviver == 2);
    CHECK(first.revive_ticks == 2);
    inputs = {};
    inputs[1].use = true;
    game::advance_revive(first, {}, players, inputs);
    CHECK(first.reviver == 1);
    CHECK(first.revive_ticks == 1);
}

}  // namespace
