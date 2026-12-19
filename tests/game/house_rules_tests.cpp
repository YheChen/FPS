#include "game/shared/house_rules.h"

#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/move_config.h"
#include "game/shared/protocol.h"

TEST_CASE("default rules preserve each mode's limits, movement and equipment", "[game][rules]") {
    const game::HouseRules rules;
    for (std::uint8_t mode = 0; mode <= static_cast<std::uint8_t>(game::kLastMatchMode); ++mode)
        CHECK(game::valid_rules(rules, static_cast<game::MatchMode>(mode)));
    CHECK(rules.time_limit == 300);
    CHECK(rules.score_limit == 0);
    CHECK(rules.health_scale == 1.0f);
    CHECK(rules.damage_scale == 1.0f);
    CHECK(rules.weapons == 0xff);
    CHECK(rules.grenades);
    CHECK(rules.killstreaks);
    CHECK_FALSE(rules.headshots_only);
    CHECK_FALSE(rules.hardcore);
    const auto config = game::move_config(rules);
    CHECK(config.gravity == game::kMove.gravity);
    CHECK(config.max_speed == game::kMove.max_speed);
    CHECK(config.jump_speed == game::kMove.jump_speed);
}

TEST_CASE("house rules reject invalid scales, incompatible equipment and goals", "[game][rules]") {
    using Mode = game::MatchMode;
    CHECK(game::valid_rules({10, 1, 0.5f, 0.5f, 0.5f, 0.1f, 0.25f, 1}, Mode::Tdm));
    CHECK(game::valid_rules({1800, 1000, 2.0f, 2.0f, 2.0f, 1.5f, 10.0f, 128}, Mode::Ctf));
    CHECK_FALSE(game::valid_rules({}, static_cast<Mode>(255)));
    for (const auto mode : {Mode::GunGame, Mode::Infected, Mode::Oitc}) {
        CHECK_FALSE(game::valid_rules({.weapons = 1}, mode));
        CHECK_FALSE(game::valid_rules({.time_limit = 90}, mode));
    }
    CHECK_FALSE(game::valid_rules({.headshots_only = true}, Mode::GunGame));
    CHECK_FALSE(game::valid_rules({.headshots_only = true}, Mode::Zombies));
    CHECK_FALSE(game::valid_rules({.time_limit = 90}, Mode::Zombies));
    CHECK_FALSE(game::valid_rules({.score_limit = 1}, Mode::Zombies));
    CHECK(game::valid_rules({.damage_scale = 2.0f}, Mode::Zombies));
    CHECK_FALSE(game::valid_rules({.weapons = 128, .headshots_only = true}, Mode::Tdm));
    CHECK_FALSE(game::valid_rules({.score_limit = 1}, Mode::Survival));
    CHECK_FALSE(game::valid_rules({.weapons = 136, .headshots_only = true}, Mode::Duel));
    CHECK(game::valid_rules({.weapons = 168, .headshots_only = true}, Mode::Duel));
    CHECK(game::valid_rules({.score_limit = 15}, Mode::Search));
    CHECK_FALSE(game::valid_rules({.score_limit = 16}, Mode::Search));
    CHECK_FALSE(game::valid_rules({.gravity_scale = 0.49f}, Mode::Tdm));
    CHECK_FALSE(game::valid_rules({.jump_scale = 2.01f}, Mode::Ffa));
    CHECK_FALSE(
        game::valid_rules({.speed_scale = std::numeric_limits<float>::quiet_NaN()}, Mode::Tdm));
    CHECK_FALSE(
        game::valid_rules({.damage_scale = std::numeric_limits<float>::infinity()}, Mode::Ctf));
    CHECK_FALSE(game::valid_rules({.health_scale = 0}, Mode::Duel));
}
