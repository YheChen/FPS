#include "game/shared/aim_review.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <string>

#include "game/shared/weapon.h"

TEST_CASE("instant perfect turns into hits stand out within two minutes", "[aim_review]") {
    game::AimReview player;
    // Hold fire throughout, isolating snaps from trigger timing.
    for (std::uint32_t tick = 1; tick <= 6 * 60; ++tick) {
        const bool visible = tick % 60 == 0;
        game::AimSample input{.tick = tick, .trigger = true};
        if (visible) {
            input.yaw = 1.25f;
            input.target = 1;
            input.visible_ticks = 1;
            input.fired = true;
            input.hit = true;
        }
        player.sample(input);
        if (tick == 5 * 60)
            CHECK_FALSE(player.report().flagged);
    }
    const auto report = player.report();
    CHECK(report.flagged);
    CHECK(report.hits == 6);
    CHECK(report.evidence.contains("snap=6/6 ticks=[239-240,299-300,359-360]"));
    CHECK(report.evidence.contains("instant=6/6"));
    CHECK(report.evidence.contains("trigger=0/0"));
}

TEST_CASE("a turn can explain one hit within two ticks and cannot cross a life or input gap",
          "[aim_review]") {
    game::AimReview player;
    player.sample({.tick = 1});
    for (std::uint32_t tick = 2; tick <= 5; ++tick)
        player.sample({.tick = tick, .yaw = 1.0f, .fired = tick >= 4, .hit = tick >= 4});
    player.sample({.tick = 6});
    player.sample({.tick = 7});
    player.sample({.tick = 8});
    player.sample({.tick = 9, .fired = true, .hit = true});  // too late
    player.sample({.tick = 11, .yaw = 1.0f, .fired = true, .hit = true});
    player.sample({.tick = 12});
    player.reset_life();
    player.sample({.tick = 13, .yaw = 1.0f, .fired = true, .hit = true});
    CHECK(player.report().evidence.contains("snap=1/5 ticks=[1-4]"));
}

TEST_CASE("snap speed wraps yaw and adapts to a player's ordinary turn speed", "[aim_review]") {
    game::AimReview player;
    player.sample({.tick = 0, .yaw = 3.14f});
    player.sample({.tick = 1, .yaw = -3.14f, .fired = true, .hit = true});
    // Establish 0.16 rad/tick as normal. A 0.55 rad turn clears the
    // absolute floor but falls short of four times this player's normal.
    for (std::uint32_t tick = 2; tick <= 600; ++tick)
        player.sample({.tick = tick, .yaw = tick % 2 == 0 ? 0.0f : 0.16f});
    player.sample({.tick = 601, .yaw = 0.55f, .fired = true, .hit = true});
    CHECK(player.report().evidence.contains("snap=0/2"));
}

TEST_CASE("first-tick pulls on moving targets flag even with a stationary view", "[aim_review]") {
    game::AimReview player;
    for (std::uint32_t tick = 1; tick <= 1200; ++tick) {
        const bool enter = tick % 12 == 0;
        game::AimSample input{.tick = tick, .trigger = enter, .fired = enter, .hit = enter};
        if (enter) {
            input.target = 1;
            input.visible_ticks = tick;
        }
        player.sample(input);
        if (tick == 11 * 12)
            CHECK_FALSE(player.report().flagged);
        if (tick == 12 * 12)
            CHECK(player.report().flagged);
    }
    const auto report = player.report();
    CHECK(report.flagged);
    CHECK(report.evidence.contains("trigger=100/100 ticks=[1175-1176,1187-1188,1199-1200]"));
    CHECK(report.evidence.contains("instant=0/1 mean_reaction_ticks=11"));
}

TEST_CASE("held fire, cooldown and late pulls are not entry decisions", "[aim_review]") {
    game::AimReview player;
    for (std::uint32_t tick = 1; tick <= 300; ++tick) {
        const auto phase = tick % 10;
        game::AimSample input{.tick = tick};
        if (phase == 2 || phase == 4 || phase == 6 || phase == 7)
            input.target = 1;
        input.trigger = phase == 1 || phase == 2 || phase == 4 || phase == 7;
        input.fired = phase == 2 || phase == 7;
        player.sample(input);
    }
    CHECK(player.report().evidence.contains("trigger=0/30"));
    CHECK_FALSE(player.report().flagged);
}

TEST_CASE("only the exact inverse of the rifle's two-axis kick repeats", "[aim_review]") {
    game::Arsenal arsenal;
    arsenal.weapons.emplace_back();
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    game::AimReview exact;
    game::AimReview approximate;
    game::AimSample input{.trigger = true};
    for (std::uint32_t tick = 1; tick <= 120; ++tick) {
        input.tick = tick;
        const auto before = loadout.recoil;
        const auto shot = game::update_loadout(loadout, arsenal, 0, true, false, 1.0f / 60.0f);
        input.fired = shot.fired;
        input.yaw = -before.yaw;
        input.pitch = -before.pitch;
        exact.sample(input);
        input.yaw *= 0.5f;
        approximate.sample(input);
        input.recoil_yaw = loadout.recoil.yaw - before.yaw;
        input.recoil_pitch = loadout.recoil.pitch - before.pitch;
    }
    CHECK(exact.report().flagged);
    CHECK_FALSE(approximate.report().flagged);
    CHECK(approximate.report().evidence.contains("recoil=0/"));
}

TEST_CASE("each visible enemy contributes one reaction until hidden", "[aim_review]") {
    game::AimReview player;
    player.sample({.tick = 1, .target = 0, .visible_ticks = 1});
    for (std::uint32_t tick = 2; tick <= 7; ++tick)
        player.sample({.tick = tick});
    player.sample({.tick = 8, .target = 1, .visible_ticks = 7});
    player.sample({.tick = 9, .target = 0, .visible_ticks = 9});
    player.sample({.tick = 10});
    player.sample({.tick = 11, .target = 0, .visible_ticks = 1});
    CHECK(player.report().evidence.contains("instant=2/3 mean_reaction_ticks=2"));
}

TEST_CASE("range-specific accuracy, headshots and instant reactions alone cannot flag",
          "[aim_review]") {
    std::array<game::AimReview, 3> players;
    auto& player = players[0];
    for (std::uint32_t tick = 1; tick <= 240; ++tick) {
        const bool shot = tick % 10 == 0;
        game::AimSample input{.tick = tick, .yaw = tick % 2 ? 0.13f : 0.0f, .trigger = true};
        if (shot) {
            input.target = 1;
            input.visible_ticks = 1;
            input.fired = true;
            input.hit = true;
            input.head = true;
            input.distance = 25.0f;
        }
        player.sample(input);
        players[1].sample({.tick = tick, .fired = shot, .hit = tick % 20 == 0, .distance = 25.0f});
        players[2].sample({.tick = tick, .fired = shot, .hit = shot, .distance = 24.9f});
    }
    CHECK(player.report().score == 10);
    const auto report = player.report(players);
    CHECK(report.score == 20);
    CHECK_FALSE(report.flagged);
    CHECK(report.evidence.contains("25+m hits=24/24 head=24/24 peers=12/24,0/12"));
}
