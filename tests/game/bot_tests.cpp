#include "game/shared/bot.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/bot_tactics.h"
#include "game/shared/grenade.h"
#include "game/shared/health.h"
#include "game/shared/hitscan.h"
#include "game/shared/map_geometry.h"
#include "game/shared/map_markers.h"
#include "game/shared/nav.h"
#include "game/shared/pickups.h"
#include "game/shared/player_class.h"
#include "game/shared/player_movement.h"
#include "game/shared/streaks.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_bot.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"
#include "tests/game/boxes.h"

namespace {

using Catch::Approx;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kDt = 1.0f / 60.0f;

game::BotSenses looking_at_enemy(float distance) {
    game::BotSenses senses;
    senses.position = {0.0f, 0.0f, 0.0f};
    senses.yaw = 0.0f;
    senses.on_ground = true;
    senses.has_target = true;
    senses.target_visible = true;
    // Straight ahead is -Z at yaw 0.
    senses.target_position = {0.0f, 0.0f, -distance};
    return senses;
}

// Runs `ticks` of decisions, returning the last command.
game::InputCommand run(game::BotState& state, const game::BotSenses& senses,
                       const game::BotConfig& config, int ticks, std::uint32_t seed_base = 0) {
    game::InputCommand command;
    for (int i = 0; i < ticks; ++i) {
        command =
            game::decide(state, senses, config, kDt, seed_base + static_cast<std::uint32_t>(i));
    }
    return command;
}

TEST_CASE("allies defend the pad away from active windows on either side",
          "[bot][zombies][exfil]") {
    using namespace game;
    const auto grid = build_nav_grid(test::floor(20.0f));
    const ZombieZone zone{{0, 1, 0}, {6, 3, 6}};
    MapMarkers map;
    map.windows = {
        {{-6, 0, 0}, {1, 0, 0}, 0}, {{0, 0, 6}, {0, 0, -1}, 0}, {{3, 0, -3}, {-1, 0, 0}, 1}};
    const auto closed = zombie_landing_goal(zone, map, grid, 0);
    CHECK(closed.x == 2.0f);
    CHECK(closed.z == -2.0f);
    const auto open = zombie_landing_goal(zone, map, grid, 1);
    CHECK(glm::distance(closed, open) > 1.0f);
    CHECK(zombie_inside(open, zone.center, zone.size));
}

TEST_CASE("horde priorities account for windups, speed, distance and a threatened human",
          "[bot][zombies][teammate]") {
    using namespace game;
    Zombie walker;
    walker.state = ZombieState::Chasing;
    Zombie runner = walker;
    runner.kind = ZombieKind::Runner;
    CHECK(zombie_threat(walker, 3, 8) < zombie_threat(runner, 5, 8));
    CHECK(zombie_threat(walker, 4, 8) > zombie_threat(runner, 5, 8));
    CHECK(zombie_threat(walker, 8, 1) < zombie_threat(runner, 5, 8));
    runner.state = ZombieState::WindUp;
    CHECK(zombie_threat(walker, 3, 8) > zombie_threat(runner, 5, 8));
    const glm::vec3 ally{8, 0, 0};
    const glm::vec3 helper{0, 0, 0};
    walker.position = {9, 0, 0};
    CHECK(zombie_blocks_revive(walker, helper, ally));
    walker.position.y = 4;
    CHECK_FALSE(zombie_blocks_revive(walker, helper, ally));
    walker.position = {1, 0, 0};
    CHECK(zombie_blocks_revive(walker, helper, ally));
    walker.state = ZombieState::Dying;
    CHECK_FALSE(zombie_blocks_revive(walker, helper, ally));
}

TEST_CASE("a teammate improves the backup gun and reloads the best gun between contacts",
          "[bot][zombies][teammate]") {
    using namespace game;
    Arsenal arsenal;
    arsenal.weapons.resize(kMaxWeapons);
    Loadout loadout;
    loadout.owned = class_weapons({});
    reset_loadout(loadout, arsenal);
    const WallGun smg{{0, 1, 0}, kSmgSlot, 400, 100};
    CHECK_FALSE(zombie_bot_wants_gun(smg, loadout, arsenal, 0xff, 399));
    CHECK_FALSE(zombie_bot_wants_gun(smg, loadout, arsenal, 1, 400));
    CHECK(zombie_bot_wants_gun(smg, loadout, arsenal, 0xff, 400));
    loadout.owned |= 1u << kSmgSlot;
    CHECK_FALSE(zombie_bot_wants_gun(smg, loadout, arsenal, 0xff, 400));
    CHECK(zombie_bot_weapon(loadout, true) == kRifleSlot);
    loadout.weapons[kRifleSlot].ammo = 0;
    CHECK(zombie_bot_weapon(loadout, true) == kSmgSlot);
    CHECK(zombie_bot_weapon(loadout, false) == kRifleSlot);
    loadout.weapons[kSmgSlot].ammo = 1;
    CHECK_FALSE(zombie_bot_wants_gun(smg, loadout, arsenal, 0xff, 99));
    CHECK(zombie_bot_wants_gun(smg, loadout, arsenal, 0xff, 100));
    const WallGun sniper{{0, 1, 0}, kSniperSlot, 350, 70};
    CHECK_FALSE(zombie_bot_wants_gun(sniper, loadout, arsenal, 0xff, 500));
}

TEST_CASE("yaw_towards matches the view direction convention", "[bot]") {
    // yaw 0 looks down -Z; positive yaw turns toward +X. If this disagrees
    // with view_direction(), bots aim at a mirror image of their target.
    CHECK(game::yaw_towards({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}) == Approx(0.0f));
    CHECK(game::yaw_towards({0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}) == Approx(kPi * 0.5f));
    CHECK(game::yaw_towards({0.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}) == Approx(-kPi * 0.5f));

    // Cross-check against the real thing rather than trusting the algebra.
    for (const float yaw : {0.0f, 0.7f, -1.4f, 2.9f, -3.0f}) {
        const glm::vec3 forward = game::view_direction(yaw, 0.0f);
        const float recovered = game::yaw_towards({0.0f, 0.0f, 0.0f}, forward);
        CHECK(std::abs(game::shortest_angle_delta(yaw, recovered)) < 1e-4f);
    }
}

TEST_CASE("shortest_angle_delta always takes the short way round", "[bot]") {
    CHECK(game::shortest_angle_delta(0.0f, 0.5f) == Approx(0.5f));
    CHECK(game::shortest_angle_delta(0.5f, 0.0f) == Approx(-0.5f));

    // Across the wrap: from just under +pi to just over -pi is a small step
    // forward, not a nearly-full turn back.
    const float delta = game::shortest_angle_delta(kPi - 0.1f, -kPi + 0.1f);
    CHECK(delta == Approx(0.2f).margin(1e-4f));
    CHECK(std::abs(delta) < kPi);

    // Never leaves (-pi, pi], whatever it is handed.
    for (int i = -20; i <= 20; ++i) {
        for (int j = -20; j <= 20; ++j) {
            const float d = game::shortest_angle_delta(static_cast<float>(i) * 0.5f,
                                                       static_cast<float>(j) * 0.5f);
            CHECK(d > -kPi - 1e-4f);
            CHECK(d <= kPi + 1e-4f);
        }
    }
}

TEST_CASE("a bot turns toward its target at a bounded rate", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    // Target 90 degrees to the right.
    game::BotSenses senses = looking_at_enemy(15.0f);
    senses.target_position = {15.0f, 0.0f, 0.0f};

    // Past the reaction delay, but only just.
    const int reaction_ticks = static_cast<int>(config.reaction_seconds / kDt) + 1;
    run(state, senses, config, reaction_ticks);
    const float before = state.aim_yaw;
    const game::InputCommand step = game::decide(state, senses, config, kDt, 999);
    // One tick must not snap all the way round: instant aim would make bots
    // unbeatable and would bypass the fire cone entirely.
    CHECK(std::abs(game::shortest_angle_delta(before, step.yaw)) <=
          config.turn_speed * kDt + 1e-5f);
    CHECK(std::abs(game::shortest_angle_delta(before, step.yaw)) > 0.0f);

    // Given time it arrives -- but only to within its aim error, never onto
    // the target exactly. That residual is the point of the whole mechanism.
    run(state, senses, config, 240);
    const float settled_error = std::abs(game::shortest_angle_delta(state.aim_yaw, kPi * 0.5f));
    CHECK(settled_error < config.aim_error_radians + 0.02f);
}

TEST_CASE("a bot holds fire until it is actually on target", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    game::BotSenses senses = looking_at_enemy(15.0f);
    senses.target_position = {15.0f, 0.0f, 0.0f};  // 90 degrees away

    const game::InputCommand first = game::decide(state, senses, config, kDt, 1);
    CHECK_FALSE(game::has_button(first, game::Button::Fire));

    // It gets there eventually. Checked over a window rather than on one
    // tick, because trigger discipline means a settled bot is deliberately
    // not firing much of the time.
    run(state, senses, config, 240);
    int firing = 0;
    for (int i = 0; i < 240; ++i) {
        if (game::has_button(
                game::decide(state, senses, config, kDt, 5000u + static_cast<std::uint32_t>(i)),
                game::Button::Fire)) {
            ++firing;
        }
    }
    CHECK(firing > 0);
}

// Reaction time is the most human-feeling of the three limits and the one a
// player notices most: it is the difference between rounding a corner and
// dying, and rounding a corner and getting to act first.
TEST_CASE("a bot does not react to a target instantly", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    const game::BotSenses senses = looking_at_enemy(15.0f);

    const int reaction_ticks = static_cast<int>(config.reaction_seconds / kDt);
    REQUIRE(reaction_ticks > 1);

    // Nothing at all for the whole delay: no shooting, and no turning either.
    const float initial_yaw = state.aim_yaw;
    for (int i = 0; i < reaction_ticks - 1; ++i) {
        const game::InputCommand command =
            game::decide(state, senses, config, kDt, static_cast<std::uint32_t>(i));
        CHECK_FALSE(game::has_button(command, game::Button::Fire));
    }
    CHECK(state.aim_yaw == Approx(initial_yaw));

    // And then it acts.
    int firing = 0;
    for (int i = 0; i < 240; ++i) {
        if (game::has_button(
                game::decide(state, senses, config, kDt, 900u + static_cast<std::uint32_t>(i)),
                game::Button::Fire)) {
            ++firing;
        }
    }
    CHECK(firing > 0);
}

TEST_CASE("gunfire behind a bot starts a bounded turn within its reaction time", "[bot][hearing]") {
    game::BotSenses senses;
    senses.heard = glm::vec3{0.0f, 0.0f, 12.0f};
    senses.has_grenade = true;
    for (const auto skill : {game::BotSkill::Easy, game::BotSkill::Normal, game::BotSkill::Hard,
                             game::BotSkill::Deadly}) {
        CAPTURE(game::bot_skill_name(skill));
        const auto config = game::bot_config_for(skill);
        const int deadline =
            std::max(1, static_cast<int>(std::ceil(config.reaction_seconds / kDt)));
        game::BotState state;
        auto command = run(state, senses, config, deadline);
        CHECK(std::abs(command.yaw) > 0.0f);
        CHECK(std::abs(command.yaw) <= config.turn_speed * kDt + 1e-5f);
        CHECK(game::has_button(command, game::Button::Back));
        command = run(state, senses, config, 140 - deadline);
        CHECK(std::abs(command.yaw) == Approx(kPi));
        CHECK(game::has_button(command, game::Button::Forward));
        CHECK_FALSE(game::has_button(command, game::Button::Fire));
        CHECK_FALSE(game::has_button(command, game::Button::Grenade));
        CHECK(state.target_seen_seconds == 0.0f);
    }
}

TEST_CASE("a sound guides the gaze while the feet follow the route or objective",
          "[bot][hearing]") {
    const auto config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    auto senses = looking_at_enemy(15.0f);
    senses.target_visible = false;  // the last sighting was straight ahead
    senses.heard = glm::vec3{10.0f, 0.0f, 0.0f};
    senses.has_waypoint = true;
    senses.waypoint = {0.0f, 0.0f, -5.0f};
    const auto around_corner = run(state, senses, config, 30);
    CHECK(around_corner.yaw == Approx(kPi * 0.5f));
    CHECK(game::has_button(around_corner, game::Button::Left));
    CHECK_FALSE(game::has_button(around_corner, game::Button::Fire));

    senses.has_waypoint = false;
    senses.objective = glm::vec3{0.0f, 0.0f, 6.0f};
    const auto to_flag = run(state, senses, config, 1);
    CHECK(to_flag.yaw == Approx(kPi * 0.5f));
    CHECK(game::has_button(to_flag, game::Button::Right));

    senses.target_visible = true;
    const auto fight = run(state, senses, config, 30);
    CHECK(fight.yaw == Approx(0.0f).margin(1e-4f));
    CHECK(game::has_button(fight, game::Button::Fire));
    CHECK(game::has_button(fight, game::Button::Back));
    CHECK(state.heard_seconds == 0.0f);
}

// The bug this guards: aim used to converge on the target and stay there
// exactly, so `turn_speed` bounded how fast a bot got on target and NOTHING
// bounded how well it held. Steady-state error was zero -- an opponent that
// cannot be outplayed, only outranged.
TEST_CASE("a bot's aim never settles exactly on its target", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    const game::BotSenses senses = looking_at_enemy(15.0f);  // dead ahead

    run(state, senses, config, 240);  // long past reaction and acquisition

    float peak = 0.0f;
    for (int i = 0; i < 600; ++i) {  // ten seconds, several sway cycles
        game::decide(state, senses, config, kDt, 7000u + static_cast<std::uint32_t>(i));
        peak = std::max(peak, std::abs(game::shortest_angle_delta(state.aim_yaw, 0.0f)));
    }
    // It genuinely wanders...
    CHECK(peak > 0.3f * config.aim_error_radians);
    // ...but stays bounded, so a bot never spins off somewhere absurd.
    CHECK(peak <= config.aim_error_radians + 1e-3f);
}

// Trigger discipline is what actually decides lethality: the rifle is 600 rpm
// for 25 damage against 100 health, so a held trigger kills in 0.4 s of hits
// and aim error only changes how long "a moment" lasts.
TEST_CASE("a bot releases the trigger between bursts", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    const game::BotSenses senses = looking_at_enemy(12.0f);  // dead ahead, in range

    run(state, senses, config, 240);

    int firing = 0;
    int holding = 0;
    for (int i = 0; i < 600; ++i) {
        if (game::has_button(
                game::decide(state, senses, config, kDt, 3000u + static_cast<std::uint32_t>(i)),
                game::Button::Fire)) {
            ++firing;
        } else {
            ++holding;
        }
    }
    // Both happen: a bot that never fires is broken, and one that never stops
    // is the thing being fixed.
    CHECK(firing > 0);
    CHECK(holding > 0);
    // And the gaps are a real share of the time, not a single dropped tick.
    CHECK(holding > 60);
}

// A preset ladder is only useful if it is ordered. This is cheap insurance
// against a future edit that makes `easy` the hardest by accident.
TEST_CASE("the bot skill ladder is monotonic", "[bot]") {
    const auto easy = game::bot_config_for(game::BotSkill::Easy);
    const auto normal = game::bot_config_for(game::BotSkill::Normal);
    const auto hard = game::bot_config_for(game::BotSkill::Hard);
    const auto deadly = game::bot_config_for(game::BotSkill::Deadly);

    // Slower to react, the easier it is.
    CHECK(easy.reaction_seconds > normal.reaction_seconds);
    CHECK(normal.reaction_seconds > hard.reaction_seconds);
    CHECK(hard.reaction_seconds > deadly.reaction_seconds);
    // Worse aim, the easier it is.
    CHECK(easy.aim_error_radians > normal.aim_error_radians);
    CHECK(normal.aim_error_radians > hard.aim_error_radians);
    CHECK(hard.aim_error_radians > deadly.aim_error_radians);
    // More time off the trigger, the easier it is.
    CHECK(easy.burst_pause_seconds > normal.burst_pause_seconds);
    CHECK(normal.burst_pause_seconds > hard.burst_pause_seconds);
    CHECK(hard.burst_pause_seconds > deadly.burst_pause_seconds);

    // Deadly is the control case: the exact pre-M31 behaviour, kept so a
    // change to movement or hit detection can be measured against something
    // with no deliberate handicap in it.
    CHECK(deadly.reaction_seconds == 0.0f);
    CHECK(deadly.aim_error_radians == 0.0f);

    CHECK(game::bot_skill_from_name("easy") == game::BotSkill::Easy);
    CHECK(game::bot_skill_from_name("deadly") == game::BotSkill::Deadly);
    CHECK_FALSE(game::bot_skill_from_name("nonsense").has_value());
    CHECK(std::string_view{game::bot_skill_name(game::BotSkill::Hard)} == "hard");
}

TEST_CASE("bot personalities vary fighting distance by id without changing skill", "[bot]") {
    const auto base = game::bot_config_for(game::BotSkill::Hard);
    bool saw_aggressive = false;
    bool saw_careful = false;
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        const auto config = game::bot_personality(base, id);
        const auto again = game::bot_personality(base, id);
        CHECK(config.preferred_range == again.preferred_range);
        CHECK(config.engage_range == again.engage_range);
        CHECK(config.reaction_seconds == base.reaction_seconds);
        CHECK(config.aim_error_radians == base.aim_error_radians);
        const bool aggressive = config.preferred_range < base.preferred_range;
        CHECK((config.engage_range < base.engage_range) == aggressive);
        game::BotState state;
        const auto command = run(state, looking_at_enemy(base.engage_range), config, 1);
        CHECK(game::has_button(command, game::Button::Forward) == aggressive);
        saw_aggressive = saw_aggressive || aggressive;
        saw_careful = saw_careful || config.preferred_range > base.preferred_range;
    }
    CHECK(saw_aggressive);
    CHECK(saw_careful);
}

TEST_CASE("a bot does not shoot through cover", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    game::BotSenses senses = looking_at_enemy(12.0f);
    senses.target_visible = false;  // known position, but behind a wall

    const game::InputCommand command = run(state, senses, config, 120);
    CHECK_FALSE(game::has_button(command, game::Button::Fire));
    // It still manoeuvres rather than freezing.
    CHECK(command.buttons != 0);
}

TEST_CASE("a bot ignores targets beyond its sight range", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    const game::BotSenses senses = looking_at_enemy(config.sight_range + 10.0f);

    const game::InputCommand command = run(state, senses, config, 60);
    CHECK_FALSE(game::has_button(command, game::Button::Fire));
}

TEST_CASE("a bot manages its range", "[bot]") {
    game::BotConfig config;

    // Too far: close the distance, sprinting.
    {
        game::BotState state;
        const game::BotSenses far = looking_at_enemy(config.engage_range + 8.0f);
        const game::InputCommand command = run(state, far, config, 10);
        CHECK(game::has_button(command, game::Button::Forward));
        CHECK(game::has_button(command, game::Button::Sprint));
        CHECK_FALSE(game::has_button(command, game::Button::Back));
    }
    // Too close: back off.
    {
        game::BotState state;
        const game::BotSenses close = looking_at_enemy(config.preferred_range - 5.0f);
        const game::InputCommand command = run(state, close, config, 10);
        CHECK(game::has_button(command, game::Button::Back));
        CHECK_FALSE(game::has_button(command, game::Button::Forward));
    }
    // In the pocket: hold range and strafe.
    {
        game::BotState state;
        const game::BotSenses mid =
            looking_at_enemy((config.preferred_range + config.engage_range) * 0.5f);
        const game::InputCommand command = run(state, mid, config, 10);
        CHECK_FALSE(game::has_button(command, game::Button::Forward));
        CHECK_FALSE(game::has_button(command, game::Button::Back));
        CHECK((game::has_button(command, game::Button::Left) ||
               game::has_button(command, game::Button::Right)));
    }
}

TEST_CASE("a bot strafes both ways over time", "[bot]") {
    // A bot that always strafes the same way circles predictably and, worse,
    // suggests the RNG is not being consumed at all.
    game::BotConfig config;
    game::BotState state;
    const game::BotSenses senses = looking_at_enemy(15.0f);

    bool saw_left = false;
    bool saw_right = false;
    for (int i = 0; i < 2000; ++i) {
        const game::InputCommand command =
            game::decide(state, senses, config, kDt, static_cast<std::uint32_t>(i));
        saw_left = saw_left || game::has_button(command, game::Button::Left);
        saw_right = saw_right || game::has_button(command, game::Button::Right);
    }
    CHECK(saw_left);
    CHECK(saw_right);
}

TEST_CASE("a bot backs away from a wall instead of grinding into it", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    game::BotSenses senses;
    senses.on_ground = true;
    senses.has_target = false;
    senses.forward_clearance = 0.5f;  // nose against a wall

    const game::InputCommand command = run(state, senses, config, 5);
    CHECK_FALSE(game::has_button(command, game::Button::Forward));
    CHECK(game::has_button(command, game::Button::Back));
}

TEST_CASE("wall avoidance overrides an engagement", "[bot]") {
    // Backing into a corner while chasing someone is the most visible way
    // this can look broken, so the wall check runs last and wins.
    game::BotConfig config;
    game::BotState state;
    game::BotSenses senses = looking_at_enemy(config.engage_range + 10.0f);
    senses.forward_clearance = 0.4f;

    const game::InputCommand command = run(state, senses, config, 5);
    CHECK_FALSE(game::has_button(command, game::Button::Forward));
    CHECK(game::has_button(command, game::Button::Back));
}

TEST_CASE("an idle bot wanders instead of standing still", "[bot]") {
    game::BotConfig config;
    game::BotState state;
    game::BotSenses senses;
    senses.on_ground = true;
    senses.has_target = false;

    const game::InputCommand command = run(state, senses, config, 30);
    CHECK(game::has_button(command, game::Button::Forward));
    CHECK_FALSE(game::has_button(command, game::Button::Fire));

    // And it changes heading over time rather than walking one line forever.
    const float first_heading = state.wander_yaw;
    run(state, senses, config, 600, 1000);
    CHECK(std::abs(game::shortest_angle_delta(first_heading, state.wander_yaw)) > 0.01f);
}

TEST_CASE("bot decisions are deterministic", "[bot]") {
    // Bots feed advance_player, so they are part of the simulation. If the
    // same seeds produced different commands, replays containing bots would
    // diverge -- which is exactly what M17's determinism guarantee forbids.
    game::BotConfig config;
    const game::BotSenses senses = looking_at_enemy(14.0f);

    game::BotState a;
    game::BotState b;
    for (std::uint32_t i = 0; i < 400; ++i) {
        const game::InputCommand ca = game::decide(a, senses, config, kDt, i);
        const game::InputCommand cb = game::decide(b, senses, config, kDt, i);
        REQUIRE(ca.buttons == cb.buttons);
        REQUIRE(ca.yaw == cb.yaw);
        REQUIRE(ca.pitch == cb.pitch);
        REQUIRE(ca.weapon_slot == cb.weapon_slot);
    }
}

TEST_CASE("bot commands are always well formed", "[bot]") {
    // Whatever it decides goes straight into advance_player and into replays,
    // so it must never be NaN or an illegal weapon slot.
    game::BotConfig config;
    game::BotState state;

    for (std::uint32_t i = 0; i < 500; ++i) {
        game::BotSenses senses;
        senses.on_ground = i % 3 == 0;
        senses.has_target = i % 2 == 0;
        senses.target_visible = i % 4 == 0;
        senses.position = {static_cast<float>(i % 7), 0.0f, static_cast<float>(i % 5)};
        senses.target_position = {static_cast<float>(i % 11) - 5.0f, 0.0f,
                                  static_cast<float>(i % 13) - 6.0f};
        senses.forward_clearance = static_cast<float>(i % 9) * 0.5f;

        const game::InputCommand command = game::decide(state, senses, config, kDt, i);
        CHECK(std::isfinite(command.yaw));
        CHECK(std::isfinite(command.pitch));
        CHECK(std::abs(command.pitch) <= 1.6f);
        CHECK(command.weapon_slot < game::kMaxWeapons);
    }
}

TEST_CASE("a bot on top of its target does not produce NaN aim", "[bot]") {
    // Exactly coincident positions make the horizontal distance zero, which
    // is where an atan2 or a normalize would blow up.
    game::BotConfig config;
    game::BotState state;
    game::BotSenses senses;
    senses.has_target = true;
    senses.target_visible = true;
    senses.position = {3.0f, 0.0f, 3.0f};
    senses.target_position = {3.0f, 0.0f, 3.0f};

    const game::InputCommand command = run(state, senses, config, 10);
    CHECK(std::isfinite(command.yaw));
    CHECK(std::isfinite(command.pitch));
}

TEST_CASE("targeting ignores teammates however close they are", "[bot][team]") {
    // The rule that was wrong for a whole milestone: the server took the
    // nearest living PLAYER while its own comment called it the nearest
    // "enemy". With one side those were the same sentence.
    //
    // Tested here rather than through a match because a match CANNOT tell the
    // two apart. A team-blind build still lands plenty of cross-team hits by
    // chance: measured damage counts came out 17 vs 16 over three seconds and
    // 79 vs 52 over twenty, and no threshold in between is a fact about the
    // rule rather than about this machine.
    const glm::vec3 me{0.0f, 0.0f, 0.0f};

    // A teammate at arm's length and an enemy across the map. The teammate is
    // a hundred times nearer, which is the point: a rule that merely PREFERRED
    // enemies would still pick the teammate here.
    const std::array<game::BotTarget, 2> mixed{{
        {{0.5f, 0.0f, 0.0f}, game::Team::A, true},
        {{50.0f, 0.0f, 0.0f}, game::Team::B, true},
    }};
    const auto picked = game::nearest_enemy(me, game::Team::A, mixed);
    REQUIRE(picked.has_value());
    CHECK(*picked == 1);

    // From the other side, the near one IS the enemy.
    const auto from_b = game::nearest_enemy(me, game::Team::B, mixed);
    REQUIRE(from_b.has_value());
    CHECK(*from_b == 0);

    // Nothing but teammates means NO target -- not "the closest teammate". A
    // bot holding a target it cannot hurt stands there shooting forever, which
    // is precisely what a full server looked like.
    const std::array<game::BotTarget, 2> friends{{
        {{0.5f, 0.0f, 0.0f}, game::Team::A, true},
        {{2.0f, 0.0f, 0.0f}, game::Team::A, true},
    }};
    CHECK_FALSE(game::nearest_enemy(me, game::Team::A, friends).has_value());

    // A dead enemy is not a target either, so the nearest LIVING one wins.
    const std::array<game::BotTarget, 2> corpse{{
        {{1.0f, 0.0f, 0.0f}, game::Team::B, false},
        {{9.0f, 0.0f, 0.0f}, game::Team::B, true},
    }};
    const auto living = game::nearest_enemy(me, game::Team::A, corpse);
    REQUIRE(living.has_value());
    CHECK(*living == 1);

    CHECK_FALSE(game::nearest_enemy(me, game::Team::A, {}).has_value());
}

TEST_CASE("bots carry the weapon the config names", "[bot]") {
    // Bots were pinned to slot 0, so no automated run could put the smg,
    // shotgun, sniper or knife into a real match -- verifying anything about
    // them meant editing a .cfg and remembering to revert it. The slot rides
    // every command a bot emits, so it has to survive whatever the bot is
    // doing that tick, not just the first one.
    game::BotConfig config = game::bot_config_for(game::BotSkill::Normal);
    config.weapon_slot = 3;

    game::BotState state;
    const game::BotSenses engaging = looking_at_enemy(15.0f);
    CHECK(game::decide(state, engaging, config, kDt, 0).weapon_slot == 3);
    CHECK(run(state, engaging, config, 120).weapon_slot == 3);

    // Idle, with nothing to shoot at, is a different path through decide().
    game::BotState idle_state;
    game::BotSenses idle;
    idle.position = {0.0f, 0.0f, 0.0f};
    idle.on_ground = true;
    idle.has_target = false;
    CHECK(run(idle_state, idle, config, 120).weapon_slot == 3);

    // The rifle remains the default for this medium-range target.
    game::BotConfig fallback = game::bot_config_for(game::BotSkill::Normal);
    game::BotState fallback_state;
    CHECK(run(fallback_state, engaging, fallback, 60).weapon_slot == 0);
}

TEST_CASE("bots choose by range and finish raising the chosen weapon", "[bot][weapon]") {
    const auto config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    const auto choose = [&](float distance) {
        return run(state, looking_at_enemy(distance), config, 1).weapon_slot;
    };
    CHECK(choose(2.0f) == game::kShotgunSlot);
    CHECK(choose(6.0f) == game::kSmgSlot);
    CHECK(choose(8.0f) == game::kRocketSlot);
    CHECK(choose(15.0f) == game::kRifleSlot);
    CHECK(choose(25.0f) == game::kLmgSlot);
    CHECK(choose(35.0f) == game::kSniperSlot);

    auto senses = looking_at_enemy(19.5f);
    senses.held_slot = game::kLmgSlot;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kLmgSlot);
    senses.target_visible = false;
    senses.held_slot = game::kSmgSlot;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kSmgSlot);
    senses = looking_at_enemy(8.0f);
    senses.weapon_count = 2;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kRifleSlot);
    senses.equipped = game::kSmgSlot;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kSmgSlot);
}

TEST_CASE("headshots-only bots hit standing and crouching heads instead of firing explosives",
          "[bot][rules]") {
    auto config = game::bot_config_for(game::BotSkill::Deadly);
    config.grenade_min_range = 1.0f;
    config.grenade_chance_per_second = 120.0f;
    const eng::CharacterConfig capsule;
    for (const bool crouching : {false, true}) {
        const float height = crouching ? capsule.crouch_height : capsule.height;
        game::BotState state;
        auto senses = looking_at_enemy(8.0f);  // normally launcher range
        senses.eye_height = game::kMove.eye_height;
        senses.target_head_height = game::bot_head_height(crouching, game::kMove);
        senses.has_grenade = true;
        senses.held_slot = game::kRocketSlot;
        const auto command = run(state, senses, config, 20);
        CHECK(command.weapon_slot == game::kRifleSlot);
        CHECK(game::has_button(command, game::Button::Fire));
        CHECK_FALSE(game::has_button(command, game::Button::Grenade));
        const auto eye = senses.position + glm::vec3{0, senses.eye_height, 0};
        const auto ray = game::view_direction(command.yaw, command.pitch);
        const auto hit =
            game::ray_vertical_capsule(eye, ray, senses.target_position, capsule.radius, height);
        REQUIRE(hit);
        CHECK(game::classify_hit_zone(eye + ray * *hit, eye, ray, senses.target_position,
                                      capsule.radius, height) == game::HitZone::Head);
    }
}

TEST_CASE("bots rank owned guns by range and fight at the chosen gun's distance", "[bot][weapon]") {
    const auto config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    auto senses = looking_at_enemy(5.0f);
    senses.owned = (1u << game::kRifleSlot) | (1u << game::kShotgunSlot) |
                   (1u << game::kSniperSlot) | (1u << game::kKnifeSlot);
    // No SMG. The shotgun is the best close-range purchase we have.
    const auto close = run(state, senses, config, 1);
    CHECK(close.weapon_slot == game::kShotgunSlot);
    CHECK_FALSE(game::has_button(close, game::Button::Back));
    senses.held_slot = close.weapon_slot;
    senses.target_position.z = -7.5f;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kShotgunSlot);
    senses.target_position.z = -12.0f;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kRifleSlot);
    senses.target_position.z = -35.0f;
    const auto far = run(state, senses, config, 1);
    CHECK(far.weapon_slot == game::kSniperSlot);
    CHECK_FALSE(game::has_button(far, game::Button::Forward));

    // A single-primary class can still switch at the wrong end of its range.
    senses.owned = game::class_weapons({game::kShotgunSlot, game::kPistolSlot});
    CHECK(run(state, senses, config, 1).weapon_slot == game::kPistolSlot);
    senses.owned = game::class_weapons({game::kSniperSlot, game::kPistolSlot});
    senses.held_slot = game::kSniperSlot;
    senses.target_position.z = -5.0f;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kPistolSlot);
}

TEST_CASE("bots select only owned weapons and put the launcher away at close range",
          "[bot][class]") {
    auto config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    auto senses = looking_at_enemy(8.0f);
    senses.held_slot = game::kSmgSlot;
    senses.owned = game::class_weapons({game::kSmgSlot, game::kPistolSlot});
    CHECK(run(state, senses, config, 1).weapon_slot == game::kSmgSlot);
    senses.owned = game::class_weapons({game::kSmgSlot, game::kRocketSlot});
    CHECK(run(state, senses, config, 1).weapon_slot == game::kRocketSlot);
    senses.held_slot = game::kRocketSlot;
    senses.target_position.z = -2.0f;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kSmgSlot);

    config.weapon_slot = game::kSniperSlot;
    senses.blind_ticks = 1;
    CHECK(run(state, senses, config, 1).weapon_slot == game::kSmgSlot);
}

TEST_CASE("bots withhold rockets inside five metres even with a pinned slot", "[bot][rocket]") {
    auto config = game::bot_config_for(game::BotSkill::Deadly);
    config.weapon_slot = game::kRocketSlot;
    game::BotState state;
    for (float distance : {2.0f, 4.99f, 5.0f}) {
        const auto command = run(state, looking_at_enemy(distance), config, 30);
        CHECK(command.weapon_slot == game::kRocketSlot);
        CHECK_FALSE(game::has_button(command, game::Button::Fire));
    }
    auto senses = looking_at_enemy(8.0f);
    senses.held_slot = game::kRocketSlot;
    REQUIRE(game::has_button(run(state, senses, config, 30), game::Button::Fire));
    senses.release_trigger = true;
    CHECK_FALSE(game::has_button(run(state, senses, config, 1), game::Button::Fire));

    // The distance closes mid-fight. Switch away without firing the old gun.
    config.weapon_slot.reset();
    senses.release_trigger = false;
    senses.target_position.z = -3.0f;
    const auto close = run(state, senses, config, 1);
    CHECK(close.weapon_slot != game::kRocketSlot);
    CHECK_FALSE(game::has_button(close, game::Button::Fire));
}

TEST_CASE("bots throw grenades, and do not always cook them", "[bot][grenade]") {
    // Two things are under test, and the second is the interesting one: a bot
    // that ALWAYS cooks is one behaviour repeated, and what makes a fuse you
    // control interesting is that the timing varies.
    game::BotConfig config = game::bot_config_for(game::BotSkill::Deadly);

    // Runs one bot until it commits to a throw, and returns how long it held
    // the button: the cook, measured the same way the server measures it.
    const auto cook_seconds_for = [&](std::uint32_t seed_base) -> std::optional<float> {
        game::BotState state;
        game::BotSenses senses = looking_at_enemy(8.0f);
        senses.has_grenade = true;
        bool held_before = false;
        float held_for = 0.0f;
        for (int i = 0; i < 600; ++i) {
            const game::InputCommand command =
                game::decide(state, senses, config, kDt, seed_base + static_cast<std::uint32_t>(i));
            const bool held = game::has_button(command, game::Button::Grenade);
            if (held) {
                held_before = true;
                held_for += kDt;
            } else if (held_before) {
                return held_for;  // released: that is the throw
            }
        }
        return std::nullopt;
    };

    std::vector<float> cooks;
    for (std::uint32_t seed = 0; seed < 40; ++seed) {
        if (const auto held = cook_seconds_for(seed * 7919u)) {
            cooks.push_back(*held);
        }
    }

    // It throws at all.
    REQUIRE(cooks.size() >= 20u);

    // An UNCOOKED throw is held only for the two ticks the server needs to see
    // the button go down and come back up. A cooked one is held for a rolled
    // duration on top of that.
    const auto uncooked =
        std::count_if(cooks.begin(), cooks.end(), [](float c) { return c <= 2.5f * kDt; });
    const auto cooked = std::count_if(cooks.begin(), cooks.end(), [](float c) { return c > 0.2f; });

    // BOTH have to be COMMON, and "common" is the load-bearing word. An
    // earlier version asserted only `uncooked > 0`, and a bot rigged to cook
    // every single throw still passed it -- a duration rolled uniformly is
    // occasionally near zero anyway. A fraction cannot be satisfied by an
    // accident of rounding, and it is what actually says "not always".
    CHECK(uncooked * 4 >= static_cast<int>(cooks.size()));
    CHECK(cooked * 4 >= static_cast<int>(cooks.size()));

    // And the cooked ones VARY rather than all landing on the cap, which is
    // what a per-throw roll buys over a constant.
    const float longest = *std::max_element(cooks.begin(), cooks.end());
    const float shortest = *std::min_element(cooks.begin(), cooks.end());
    CHECK(longest - shortest > 0.2f);

    // Never near the fuse. A bot that kills itself is funny once and then
    // hands over a free kill.
    CHECK(longest < game::kGrenadeFuseSeconds * 0.6f);
}

TEST_CASE("a bot with no grenade never pulls a pin", "[bot][grenade]") {
    // Without this the bot commits to a throw, holds the button, and waits
    // forever for a grenade the server already refused to give it -- which
    // would also stop it shooting, since the two are exclusive.
    game::BotConfig config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    game::BotSenses senses = looking_at_enemy(8.0f);
    senses.has_grenade = false;

    bool ever_held = false;
    for (int i = 0; i < 600; ++i) {
        const game::InputCommand command =
            game::decide(state, senses, config, kDt, static_cast<std::uint32_t>(i));
        ever_held = ever_held || game::has_button(command, game::Button::Grenade);
    }
    CHECK_FALSE(ever_held);
}

TEST_CASE("bots do not throw grenades at point blank", "[bot][grenade]") {
    // At two metres the blast covers the thrower: the radius is 5.5 m.
    game::BotConfig config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    game::BotSenses senses = looking_at_enemy(2.0f);
    senses.has_grenade = true;

    bool ever_held = false;
    for (int i = 0; i < 600; ++i) {
        const game::InputCommand command =
            game::decide(state, senses, config, kDt, static_cast<std::uint32_t>(i));
        ever_held = ever_held || game::has_button(command, game::Button::Grenade);
    }
    CHECK_FALSE(ever_held);
}

// --- routes (M58) ------------------------------------------------------------

float horizontal(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

// A floor with a 16 m wall across the middle of it, x = 0, z in [-8, 8].
game::NavGrid walled_grid() {
    auto meshes = test::floor(15.0f);
    meshes.push_back(test::box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 16.0f}));
    return game::build_nav_grid(meshes);
}

TEST_CASE("a route with nothing to shoot at is walked facing where it goes", "[bot][route]") {
    game::BotSenses senses;
    senses.on_ground = true;
    senses.has_waypoint = true;
    senses.waypoint = {10.0f, 0.0f, 0.0f};  // due +X: a quarter turn from yaw 0
    game::BotState state;
    const game::BotConfig config;

    const game::InputCommand command = run(state, senses, config, 120);
    CHECK(std::abs(game::shortest_angle_delta(command.yaw, kPi * 0.5f)) < 0.05f);
    CHECK(game::has_button(command, game::Button::Forward));
    CHECK_FALSE(game::has_button(command, game::Button::Back));
    CHECK_FALSE(game::has_button(command, game::Button::Left));
    CHECK_FALSE(game::has_button(command, game::Button::Right));

    // And keeps facing it. The idle heading change fires every 2.8 s with no
    // route; over a route it must never fire, or the bot glances at a wall
    // mid-leg and walks that way.
    for (int i = 0; i < 600; ++i) {
        const game::InputCommand later =
            game::decide(state, senses, config, kDt, 1000u + static_cast<std::uint32_t>(i));
        REQUIRE(std::abs(game::shortest_angle_delta(later.yaw, kPi * 0.5f)) < 0.05f);
    }
}

TEST_CASE("a route while hunting an unseen enemy moves the feet, not the gaze", "[bot][route]") {
    // Enemy straight ahead behind cover, 20 m off: not a fight, so the route
    // decides where the feet go while the gaze stays on where the enemy is.
    // Deadly, so no reaction delay muddies which way the bot is looking.
    const game::BotConfig config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotSenses senses = looking_at_enemy(20.0f);
    senses.target_visible = false;
    senses.has_waypoint = true;

    SECTION("a waypoint to the right is strafed to") {
        senses.waypoint = {5.0f, 0.0f, 0.0f};
        game::BotState state;
        const game::InputCommand command = run(state, senses, config, 30);
        CHECK(command.yaw == Approx(0.0f).margin(1e-4f));
        CHECK(game::has_button(command, game::Button::Right));
        CHECK_FALSE(game::has_button(command, game::Button::Left));
        CHECK_FALSE(game::has_button(command, game::Button::Forward));
        CHECK_FALSE(game::has_button(command, game::Button::Back));
        CHECK_FALSE(game::has_button(command, game::Button::Sprint));
        CHECK_FALSE(game::has_button(command, game::Button::Fire));
    }
    SECTION("a waypoint behind is backed toward") {
        senses.waypoint = {0.0f, 0.0f, 5.0f};
        game::BotState state;
        const game::InputCommand command = run(state, senses, config, 30);
        CHECK(command.yaw == Approx(0.0f).margin(1e-4f));
        CHECK(game::has_button(command, game::Button::Back));
        CHECK_FALSE(game::has_button(command, game::Button::Forward));
        CHECK_FALSE(game::has_button(command, game::Button::Sprint));
    }
    SECTION("a waypoint ahead and off to one side is run at") {
        senses.waypoint = {-3.0f, 0.0f, -5.0f};  // ~31 degrees left of the gaze
        game::BotState state;
        const game::InputCommand command = run(state, senses, config, 30);
        CHECK(game::has_button(command, game::Button::Forward));
        CHECK(game::has_button(command, game::Button::Left));
        CHECK_FALSE(game::has_button(command, game::Button::Right));
        CHECK(game::has_button(command, game::Button::Sprint));
    }
}

TEST_CASE("a visible enemy in range is fought, whatever the route says", "[bot][route]") {
    game::BotSenses senses = looking_at_enemy(15.0f);  // between preferred and engage range
    senses.has_waypoint = true;
    senses.waypoint = {0.0f, 0.0f, 10.0f};  // the route says: behind you
    game::BotState state;
    const game::InputCommand command =
        run(state, senses, game::bot_config_for(game::BotSkill::Deadly), 60);
    // Holding range: strafing, neither closing nor backing off, and certainly
    // not walking away from a target it can see.
    CHECK_FALSE(game::has_button(command, game::Button::Back));
    CHECK_FALSE(game::has_button(command, game::Button::Forward));
    CHECK((game::has_button(command, game::Button::Left) ||
           game::has_button(command, game::Button::Right)));
}

TEST_CASE("a wall ahead does not override a route", "[bot][route]") {
    game::BotSenses senses;
    senses.on_ground = true;
    senses.has_waypoint = true;
    senses.waypoint = {0.0f, 0.0f, -6.0f};  // straight ahead
    senses.forward_clearance = 1.0f;        // the ray sees a wall; the route knows better
    game::BotState state;
    const game::InputCommand command = run(state, senses, game::BotConfig{}, 10);
    CHECK(game::has_button(command, game::Button::Forward));
    CHECK_FALSE(game::has_button(command, game::Button::Back));

    // Steering blind, the same wall still turns the bot away.
    senses.has_waypoint = false;
    game::BotState blind;
    const game::InputCommand avoided = run(blind, senses, game::BotConfig{}, 10);
    CHECK(game::has_button(avoided, game::Button::Back));
    CHECK_FALSE(game::has_button(avoided, game::Button::Forward));
}

TEST_CASE("navigate routes a chase round a wall and keeps the route", "[bot][route]") {
    const game::NavGrid grid = walled_grid();
    game::BotState state;
    const game::BotConfig config;
    const glm::vec3 position{-5.0f, 0.0f, 0.0f};
    const glm::vec3 enemy{5.0f, 0.0f, 0.0f};

    const auto waypoint = game::navigate(state, grid, position, enemy, config, kDt, 1);
    REQUIRE(waypoint);
    // Not at the enemy -- that is through the wall -- but past one of its
    // ends, still on this side of it.
    CHECK(std::abs(waypoint->z) > 7.5f);
    CHECK(waypoint->x < 0.0f);
    CHECK_FALSE(state.route.roaming);
    CHECK(state.route.points.size() >= 2);

    // Next tick, the same answer from the same route: no search ran.
    const std::vector<glm::vec3> points = state.route.points;
    const auto again = game::navigate(state, grid, position, enemy, config, kDt, 2);
    REQUIRE(again);
    CHECK(*again == *waypoint);
    CHECK(state.route.points == points);

    // The enemy edges along: the route is kept until the timer runs out,
    // then refreshed toward where the enemy is now.
    const glm::vec3 edged{5.0f, 0.0f, 1.0f};
    int refreshed_at = -1;
    for (int tick = 0; tick < 60 && refreshed_at < 0; ++tick) {
        game::navigate(state, grid, position, edged, config, kDt,
                       10u + static_cast<std::uint32_t>(tick));
        if (horizontal(state.route.goal, edged) < 0.01f) {
            refreshed_at = tick;
        }
    }
    REQUIRE(refreshed_at >= 0);
    CHECK(refreshed_at > 20);   // not at once...
    CHECK(refreshed_at <= 31);  // ...but within the half-second repath interval

    // The enemy sprints off: that is a new chase, replanned at once.
    const glm::vec3 far{5.0f, 0.0f, 12.0f};
    game::navigate(state, grid, position, far, config, kDt, 99);
    CHECK(horizontal(state.route.goal, far) < 0.01f);
}

TEST_CASE("navigate walks the route down and says when it has arrived", "[bot][route]") {
    const game::NavGrid grid = game::build_nav_grid(test::floor(20.0f));
    game::BotState state;
    const game::BotConfig config;
    const glm::vec3 enemy{8.0f, 0.0f, 0.0f};

    const auto first = game::navigate(state, grid, {-8.0f, 0.0f, 0.0f}, enemy, config, kDt, 1);
    REQUIRE(first);
    CHECK(horizontal(*first, enemy) < grid.cell_size());  // open floor: one leg

    // Standing on it: the route is done, and the bot is told so.
    const auto arrived = game::navigate(state, grid, *first, enemy, config, kDt, 2);
    CHECK_FALSE(arrived);
    CHECK(state.route.next == state.route.points.size());
}

TEST_CASE("a pursuit remembers which floor an enemy was last seen on", "[bot][route]") {
    game::BotState state;
    const game::BotConfig config;
    game::BotSenses senses;
    senses.has_target = true;
    senses.target_id = 3;
    const glm::vec3 upstairs{0.0f, 3.0f, 0.0f};
    senses.target_position = upstairs;
    senses.target_visible = true;
    REQUIRE(game::pursuit_goal(state, senses, config) == upstairs);

    senses.target_visible = false;
    senses.target_position = {2.0f, 0.0f, 1.0f};
    // Directly underneath the last sighting is still a stairway away.
    CHECK(game::pursuit_goal(state, senses, config) == upstairs);
    SECTION("after visiting that floor the chase resumes") {
        senses.position = upstairs;
        CHECK(game::pursuit_goal(state, senses, config) == senses.target_position);
    }
    SECTION("new sightings replace the old position even while defending") {
        senses.objective = glm::vec3{8.0f, 0.0f, 0.0f};
        senses.target_visible = true;
        CHECK(game::pursuit_goal(state, senses, config) == senses.objective);
        senses.objective.reset();
        senses.target_visible = false;
        const auto seen = senses.target_position;
        senses.target_position = upstairs;
        CHECK(game::pursuit_goal(state, senses, config) == seen);
    }
    SECTION("a sound on a different floor takes priority over a hidden target") {
        senses.heard = glm::vec3{4.0f, 0.0f, 0.0f};
        CHECK(game::pursuit_goal(state, senses, config) == senses.heard);
        senses.has_target = false;
        CHECK(game::pursuit_goal(state, senses, config) == senses.heard);
        senses.objective = upstairs;
        CHECK(game::pursuit_goal(state, senses, config) == upstairs);
    }
    SECTION("different enemies never inherit the sighting") {
        senses.target_id = 4;
        CHECK(game::pursuit_goal(state, senses, config) == senses.target_position);
    }
    SECTION("losing the enemy clears the sighting") {
        senses.has_target = false;
        CHECK_FALSE(game::pursuit_goal(state, senses, config));
        senses.has_target = true;
        CHECK(game::pursuit_goal(state, senses, config) == senses.target_position);
    }
}

TEST_CASE("a change of floor invalidates an otherwise current chase", "[bot][route]") {
    auto meshes = test::floor(6.0f);
    meshes.push_back(test::box({0.0f, 2.75f, 0.0f}, {12.0f, 0.5f, 12.0f}));
    const auto grid = game::build_nav_grid(meshes);
    const glm::vec3 below{3.25f, 0.0f, 0.25f};
    const glm::vec3 above{3.25f, 3.0f, 0.25f};
    const glm::vec3 start{-3.25f, 0.0f, 0.25f};
    const game::BotConfig config;
    game::BotState state;
    REQUIRE(game::navigate(state, grid, start, below, config, kDt, 1) == below);
    SECTION("a goal upstairs cannot reuse the route to its downstairs twin") {
        // No stairs here. This must be unreachable immediately, before the timer expires.
        CHECK_FALSE(game::navigate(state, grid, start, above, config, kDt, 2));
        CHECK(state.route.goal == above);
        CHECK(game::navigate(state, grid, start, below, config, kDt, 3) == below);
    }
    SECTION("passing above a waypoint does not finish the route") {
        CHECK(game::navigate(state, grid, above, below, config, kDt, 2) == below);
        CHECK(state.route.next == 0);
    }
}

TEST_CASE("a bot takes the stairs to a pickup directly overhead and returns to base",
          "[bot][route][movement]") {
    const auto meshes = test::two_storey_building();
    const auto grid = game::build_nav_grid(meshes);
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    const glm::vec3 home{3.25f, 0.0f, 1.25f};
    const glm::vec3 upstairs{3.25f, 3.0f, 1.25f};
    game::PlayerState player;
    player.position = home;
    eng::CharacterController controller{world, player.position};
    game::BotState state;
    const game::BotConfig config;
    game::BotSenses senses;
    std::uint32_t tick = 0;
    const auto walk_to = [&](glm::vec3 goal) {
        senses.objective = goal;
        bool took_stairs = false;
        for (int i = 0; i < 600; ++i) {
            ++tick;
            senses.position = player.position;
            senses.on_ground = player.on_ground;
            const auto chase = game::pursuit_goal(state, senses, config);
            const auto point =
                game::navigate(state, grid, senses.position, chase, config, kDt, tick);
            senses.has_waypoint = point.has_value();
            senses.waypoint = point.value_or(goal);
            const auto command = game::decide(state, senses, config, kDt, tick);
            senses.yaw = command.yaw;
            game::advance_player(player, command, kDt, controller, world);
            if (player.position.x < 0.0f && player.position.y > 1.0f && player.position.y < 2.0f &&
                player.on_ground) {
                took_stairs = true;
            }
            if (player.on_ground && glm::distance(player.position, goal) <= 0.5f) {
                break;
            }
        }
        CAPTURE(goal.y, player.position.x, player.position.y, player.position.z);
        REQUIRE(took_stairs);
        REQUIRE(player.on_ground);
        REQUIRE(glm::distance(player.position, goal) <= 0.5f);
    };

    const std::array<game::PickupSpawn, 1> pickups{{{game::PickupKind::SmallHealth, upstairs, 60}}};
    const std::array<std::uint16_t, 1> timers{};
    const auto supply = game::pickup_goal(home, game::Health{50.0f}, {}, {}, pickups, timers);
    REQUIRE(supply == upstairs);
    walk_to(*supply);
    game::ObjectiveState objectives;
    objectives.mode = game::MatchMode::Ctf;
    const auto base =
        game::objective_goal(objectives, {home, upstairs}, player.position, game::Team::A, 0, true);
    REQUIRE(base == home);
    walk_to(*base);
}

TEST_CASE("navigate roams somewhere reachable and far enough when idle", "[bot][route]") {
    const game::NavGrid grid = game::build_nav_grid(test::floor(30.0f));
    game::BotState state;
    const game::BotConfig config;
    const glm::vec3 position{0.0f, 0.0f, 0.0f};

    const auto waypoint = game::navigate(state, grid, position, std::nullopt, config, kDt, 7);
    REQUIRE(waypoint);
    CHECK(state.route.roaming);
    CHECK(horizontal(state.route.goal, position) >= config.route_roam_min_distance);
    const auto goal_cell = grid.cell_of(state.route.goal);
    REQUIRE(goal_cell);
    CHECK(grid.walkable(*goal_cell));

    // Arriving picks somewhere new, not the same place again.
    const glm::vec3 first_goal = state.route.goal;
    CHECK_FALSE(game::navigate(state, grid, first_goal, std::nullopt, config, kDt, 8));
    const auto next = game::navigate(state, grid, first_goal, std::nullopt, config, kDt, 9);
    REQUIRE(next);
    CHECK(horizontal(state.route.goal, first_goal) >= config.route_roam_min_distance);

    // An enemy appearing ends the roam at once.
    const glm::vec3 enemy{-20.0f, 0.0f, 5.0f};
    game::navigate(state, grid, first_goal, enemy, config, kDt, 10);
    CHECK_FALSE(state.route.roaming);
    CHECK(horizontal(state.route.goal, enemy) < 0.01f);
}

TEST_CASE("a bot that stops making progress drops its route", "[bot][route]") {
    const game::NavGrid grid = walled_grid();
    game::BotState state;
    const game::BotConfig config;
    const glm::vec3 position{-5.0f, 0.0f, 0.0f};
    const glm::vec3 enemy{5.0f, 0.0f, 0.0f};

    // Standing still with somewhere to go, for well under the limit: the
    // route stands -- including across the half-second replans, each of
    // which must NOT restart the clock.
    const int limit = static_cast<int>(std::lround(config.route_stuck_seconds / kDt));
    for (int tick = 0; tick < limit - 10; ++tick) {
        REQUIRE(game::navigate(state, grid, position, enemy, config, kDt,
                               static_cast<std::uint32_t>(tick)));
    }
    // ...and then, around the limit, it does not. Dropped outright, so a
    // fresh one is planned next tick instead of leaning on the same obstacle.
    int dropped_after = -1;
    for (int tick = 0; tick < 20 && dropped_after < 0; ++tick) {
        if (!game::navigate(state, grid, position, enemy, config, kDt,
                            500u + static_cast<std::uint32_t>(tick))) {
            dropped_after = tick;
        }
    }
    CHECK(dropped_after >= 0);
    CHECK(state.route.points.empty());

    // Moving resets the clock: a bot walking its route is never "stuck".
    game::BotState walking;
    glm::vec3 at = position;
    for (int tick = 0; tick < 2 * limit; ++tick) {
        at.z += 0.05f;  // 3 m/s along the wall
        REQUIRE(game::navigate(walking, grid, at, enemy, config, kDt,
                               900u + static_cast<std::uint32_t>(tick)));
    }
}

TEST_CASE("navigate on an empty grid has nothing to say", "[bot][route]") {
    const game::NavGrid grid;
    game::BotState state;
    state.route.points.push_back({1.0f, 0.0f, 1.0f});  // stale, from some other map
    CHECK_FALSE(game::navigate(state, grid, {0.0f, 0.0f, 0.0f}, glm::vec3{5.0f, 0.0f, 0.0f},
                               game::BotConfig{}, kDt, 1));
    CHECK(state.route.points.empty());
}

TEST_CASE("flag runners, escorts and defenders react to both flags", "[bot][ctf]") {
    game::ObjectiveState objectives;
    const std::array<glm::vec3, 2> bases{{{-8.0f, 0.0f, 0.0f}, {8.0f, 0.0f, 0.0f}}};
    const auto goal = [&](game::Team team, std::uint8_t id, bool defend = false) {
        return game::objective_goal(objectives, bases, glm::vec3{0.0f}, team, id, defend);
    };
    CHECK_FALSE(goal(game::Team::A, 0));
    objectives.mode = game::MatchMode::Ctf;
    auto& a = objectives.flags[0];
    auto& b = objectives.flags[1];
    a.position = bases[0];
    b.position = bases[1];
    CHECK(goal(game::Team::A, 0) == bases[1]);
    CHECK(goal(game::Team::B, 1) == bases[0]);
    CHECK(goal(game::Team::B, 3, true) == bases[1]);

    b.status = game::FlagStatus::Carried;
    b.position = {1.0f, 0.0f, 2.0f};
    b.carrier = 0;
    CHECK(goal(game::Team::A, 0) == bases[0]);
    CHECK(goal(game::Team::A, 2) == b.position);
    CHECK(goal(game::Team::B, 3, true) == b.position);

    a.status = game::FlagStatus::Dropped;
    a.position = {-1.0f, 0.0f, 3.0f};
    CHECK(goal(game::Team::A, 0) == a.position);
    CHECK(goal(game::Team::A, 2, true) == a.position);
}

TEST_CASE("domination routes to the nearest non-owned point, ties by map order", "[bot][dom]") {
    game::ObjectiveState objectives;
    objectives.mode = game::MatchMode::Domination;
    const auto goal = [&] {
        return game::objective_goal(objectives, {}, glm::vec3{0.0f}, game::Team::B, 1, false);
    };
    auto& points = objectives.points;
    points[0].position = {4.0f, 0.0f, 0.0f};
    points[1].position = {-4.0f, 0.0f, 0.0f};
    points[2].position = {1.0f, 0.0f, 0.0f};
    points[2].owner = static_cast<std::uint8_t>(game::Team::A);
    CHECK(goal() == points[2].position);
    points[2].owner = static_cast<std::uint8_t>(game::Team::B);
    CHECK(goal() == points[0].position);
    points[0].owner = points[2].owner;
    CHECK(goal() == points[1].position);
    points[1].owner = points[2].owner;
    CHECK_FALSE(goal());
}

TEST_CASE("bots chase to knife range on the last Gun Game rung", "[bot][gungame]") {
    auto senses = looking_at_enemy(8.0f);
    senses.held_slot = game::kKnifeSlot;
    senses.owned = 1u << game::kKnifeSlot;
    game::BotState state;
    const game::BotConfig config = game::bot_config_for(game::BotSkill::Deadly);
    const auto chase = run(state, senses, config, 20);
    CHECK(chase.weapon_slot == game::kKnifeSlot);
    CHECK(game::has_button(chase, game::Button::Forward));
    CHECK(game::has_button(chase, game::Button::Sprint));
    CHECK_FALSE(game::has_button(chase, game::Button::Fire));
    senses.target_position.z = -1.2f;
    const auto swing = run(state, senses, config, 20);
    CHECK(game::has_button(swing, game::Button::Fire));
    CHECK_FALSE(game::has_button(swing, game::Button::Back));
}

TEST_CASE("Chamber bots chase with an empty pistol and use the round a kill earns", "[bot][oitc]") {
    auto senses = looking_at_enemy(8.0f);
    game::Loadout loadout;
    loadout.owned = game::kChamberWeapons;
    loadout.slot = game::kPistolSlot;
    senses.owned = loadout.owned;
    senses.held_slot = loadout.slot;
    senses.equipped = game::forced_bot_weapon(game::MatchMode::Oitc, loadout);
    auto config = game::bot_config_for(game::BotSkill::Deadly);
    config.weapon_slot = game::kPistolSlot;
    game::BotState state;
    const auto chase = run(state, senses, config, 20);
    CHECK(chase.weapon_slot == game::kKnifeSlot);
    CHECK(game::has_button(chase, game::Button::Sprint));
    CHECK_FALSE(game::has_button(chase, game::Button::Fire));
    CHECK_FALSE(game::has_button(chase, game::Button::Reload));

    loadout.slot = chase.weapon_slot;
    senses.held_slot = loadout.slot;
    senses.target_position.z = -1.5f;
    senses.forward_clearance = 1.9f;  // the opponent has backed against a wall
    const auto swing = run(state, senses, config, 20);
    CHECK(game::has_button(swing, game::Button::Fire));
    CHECK_FALSE(game::has_button(swing, game::Button::Forward));
    CHECK_FALSE(game::has_button(swing, game::Button::Back));

    senses.target_position.z = -12.0f;
    ++loadout.weapons[game::kPistolSlot].ammo;
    senses.equipped = game::forced_bot_weapon(game::MatchMode::Oitc, loadout);
    config.weapon_slot = game::kKnifeSlot;
    const auto shoot = run(state, senses, config, 20);
    CHECK(shoot.weapon_slot == game::kPistolSlot);
    CHECK(game::has_button(shoot, game::Button::Fire));
}

TEST_CASE("infected follow a route to a ping and round cover even after spotting the survivor",
          "[bot][infected][route]") {
    game::BotSenses senses;
    senses.owned = game::kInfectedWeapons;
    senses.held_slot = game::kKnifeSlot;
    senses.position = {-5, 0, 0};
    senses.objective = glm::vec3{5, 0, 0};
    const auto config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    const auto waypoint =
        game::navigate(state, walled_grid(), senses.position, senses.objective, config, kDt, 1);
    REQUIRE(waypoint);
    senses.has_waypoint = true;
    senses.waypoint = *waypoint;
    const auto hunt = run(state, senses, config, 30);
    CHECK(game::has_button(hunt, game::Button::Forward));
    CHECK(game::has_button(hunt, game::Button::Sprint));
    CHECK_FALSE(game::has_button(hunt, game::Button::Fire));

    senses.has_target = senses.target_visible = true;
    senses.target_position = *senses.objective;
    senses.objective.reset();
    const auto close = run(state, senses, config, 30);
    CHECK(game::has_button(close, waypoint->z < 0.0f ? game::Button::Left : game::Button::Right));
    CHECK_FALSE(game::has_button(close, game::Button::Fire));
}

TEST_CASE("survivors regroup while shooting and leave their leader room to move",
          "[bot][infected]") {
    auto senses = looking_at_enemy(12.0f);
    senses.objective = glm::vec3{6, 0, 0};
    senses.objective_radius = 3.0f;
    const auto config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    const auto regroup = run(state, senses, config, 10);
    CHECK(game::has_button(regroup, game::Button::Right));
    CHECK(game::has_button(regroup, game::Button::Fire));
    senses.objective = glm::vec3{2, 0, 0};
    const auto hold = run(state, senses, config, 10);
    CHECK_FALSE(game::has_button(hold, game::Button::Right));
    CHECK(game::has_button(hold, game::Button::Fire));

    // Being within the rally radius on a different floor is not arrival.
    senses.objective = glm::vec3{2, 4, 0};
    const auto climb = run(state, senses, config, 10);
    CHECK(game::has_button(climb, game::Button::Right));
    CHECK(game::has_button(climb, game::Button::Fire));
}

TEST_CASE("bots gather nearby tags and hold the active hill through the warning",
          "[bot][killconfirmed][hardpoint]") {
    game::ObjectiveState objectives;
    const auto goal = [&] {
        return game::objective_goal(objectives, {}, glm::vec3{0.0f}, game::Team::B, 1, false);
    };
    objectives.mode = game::MatchMode::KillConfirmed;
    objectives.tags.push_back({game::Team::A, {30, 0, 0}});
    CHECK_FALSE(goal());
    objectives.tags.push_back({game::Team::A, {8, 0, 0}});
    CHECK(goal() == objectives.tags.back().position);
    objectives.tags.push_back({game::Team::B, {2, 0, 0}});
    CHECK(goal() == objectives.tags.back().position);
    objectives.mode = game::MatchMode::Hardpoint;
    objectives.hill.position = {12, 0, 0};
    objectives.hill.owner = 1;
    objectives.hill_ticks = game::kHillWarningTicks;
    objectives.next_hill = {-12, 0, 0};
    CHECK(goal() == objectives.hill.position);
}

TEST_CASE("an objective route rounds cover and holds ground under fire", "[bot][route]") {
    const game::BotConfig config = game::bot_config_for(game::BotSkill::Deadly);
    game::BotState state;
    game::BotSenses senses = looking_at_enemy(12.0f);
    senses.position.x = -5.0f;
    senses.target_position.x = senses.position.x;
    senses.objective = glm::vec3{5.0f, 0.0f, 0.0f};
    const auto waypoint =
        game::navigate(state, walled_grid(), senses.position, senses.objective, config, kDt, 1);
    REQUIRE(waypoint);
    REQUIRE(std::abs(waypoint->z) > 7.5f);
    senses.has_waypoint = true;
    senses.waypoint = *waypoint;
    const auto walking = run(state, senses, config, 10);
    CHECK(game::has_button(walking, game::Button::Fire));
    CHECK(
        game::has_button(walking, waypoint->z < 0.0f ? game::Button::Forward : game::Button::Back));

    senses.has_waypoint = false;
    senses.position = *senses.objective;
    // navigate() finishes within 0.7 m of the last cell centre. The
    // objective is still further than our 0.5 m stopping distance.
    senses.position.x -= 0.6f;
    senses.target_position.x = senses.position.x;
    const auto arriving = run(state, senses, config, 1);
    CHECK(game::has_button(arriving, game::Button::Right));

    senses.position = *senses.objective;
    senses.target_position.x = senses.position.x;
    const auto holding = run(state, senses, config, 60);
    CHECK(game::has_button(holding, game::Button::Fire));
    for (auto direction :
         {game::Button::Forward, game::Button::Back, game::Button::Left, game::Button::Right}) {
        CHECK_FALSE(game::has_button(holding, direction));
    }
}

}  // namespace

TEST_CASE("bots can slide down a long chase lane but stay upright before a corner",
          "[bot][movement]") {
    game::BotSenses s;
    s.ready_to_slide = true;
    s.on_ground = true;
    s.has_target = true;
    s.target_position = {0, 0, -50};
    s.forward_clearance = 8;
    s.has_waypoint = true;
    s.waypoint = {0, 0, -10};
    game::BotConfig config;
    config.jump_chance = 0;
    game::BotState state;
    CHECK(game::has_button(game::decide(state, s, config, game::kTickSeconds, 12),
                           game::Button::Crouch));
    s.waypoint.z = -2;
    CHECK_FALSE(game::has_button(game::decide(state, s, config, game::kTickSeconds, 12),
                                 game::Button::Crouch));
}

TEST_CASE("earned streak rewards queue once per threshold in kill order", "[streak]") {
    game::StreakState streak;
    game::consume_reward(streak, game::Reward::Uav);
    CHECK(streak.uav_ticks == 0);
    for (int i = 1; i <= 7; ++i) {
        game::earn_kill(streak);
        CHECK(streak.kills == i);
        CHECK(streak.rewards == (i < 3 ? 0 : i < 5 ? 1 : i < 7 ? 3 : 7));
    }
    CHECK(game::next_reward(streak) == game::Reward::Uav);
    game::consume_reward(streak, game::Reward::Sentry);
    CHECK(streak.rewards == 7);
    game::consume_reward(streak, game::Reward::Uav);
    CHECK(streak.uav_ticks == 600);
    CHECK(game::next_reward(streak) == game::Reward::Airstrike);
    game::consume_reward(streak, game::Reward::Airstrike);
    CHECK(game::next_reward(streak) == game::Reward::Sentry);
    game::consume_reward(streak, game::Reward::Sentry);
    for (int i = 0; i < 300; ++i) {
        game::earn_kill(streak);
    }
    CHECK(streak.kills == 255);
    CHECK(game::next_reward(streak) == game::Reward::None);
}

TEST_CASE("a strike marks the visible floor and repeats five centers along the chosen heading",
          "[streak][strike]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, -0.5f, 0}, {20, 0.5f, 20});
    world.add_static_box({0, 2, -8}, {2, 2, 0.5f});
    world.optimize();
    const glm::vec3 eye{0, 1.5f, 0};
    const auto on_floor = game::mark_strike(world, eye, 0, -kPi * 0.25f);
    CHECK(on_floor.z == Approx(-1.5f).margin(0.01f));
    CHECK(on_floor.y == Approx(0).margin(0.01f));
    const auto near_wall = game::mark_strike(world, eye, 0, 0);
    CHECK(near_wall.y == Approx(0).margin(0.01f));
    CHECK(near_wall.z > -7.5f);
    CHECK(near_wall.z < -7.0f);
    const game::StrikeView strike{0, on_floor, kPi * 0.5f, 120};
    const auto blasts = game::strike_blasts(strike);
    CHECK(blasts == game::strike_blasts(strike));
    CHECK(blasts.front().x == Approx(-5));
    CHECK(blasts.back().x == Approx(5));
    for (const auto& blast : blasts) {
        CHECK(blast.y == Approx(0.9f).margin(0.01f));
        CHECK(blast.z == Approx(on_floor.z).margin(0.01f));
    }
}

TEST_CASE("sentry placement needs support, clear space and sight of the spot", "[streak][sentry]") {
    eng::PhysicsWorld world;
    CHECK_FALSE(game::place_sentry(world, {0, 0, 0}, 0));
    world.add_static_box({0, -0.5f, 0}, {10, 0.5f, 10});
    world.optimize();
    const auto placed = game::place_sentry(world, {0, 0, 0}, 0);
    REQUIRE(placed);
    CHECK(placed->y == Approx(0.75f).margin(0.01f));
    CHECK(placed->z == Approx(-1.5f));
    SECTION("a wall blocks placement beyond it") {
        world.add_static_box({0, 1, -0.7f}, {1, 1, 0.1f});
    }
    SECTION("another wall clips the housing") {
        world.add_static_box({0.5f, 1, -1.5f}, {0.2f, 1, 0.5f});
    }
    world.optimize();
    CHECK_FALSE(game::place_sentry(world, {0, 0, 0}, 0));
}

TEST_CASE("sentries turn to visible enemies and enforce a firing interval", "[streak][sentry]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 1, -1.5f}, {1, 1, 0.25f});
    world.optimize();
    game::Sentry sentry{{0, {0, 0.75f, 0}, 0, 1800, 100}, game::Team::A};
    game::Contestants players{};
    players[0] = {game::Team::A, {0, 0, -0.3f}, true};  // owner
    players[1] = {game::Team::A, {0, 0, -0.8f}, true};  // teammate
    players[2] = {game::Team::B, {0, 0, -3}, true};     // behind wall
    players[3] = {game::Team::B, {2, 0, 0}, false};     // dead
    players[4] = {game::Team::B, {5, 0, 0}, true};
    players[5] = {game::Team::B, {9, 0, 0}, true};
    SECTION("free for all still excludes the owner") {
        CHECK(game::step_sentry(sentry, players, game::MatchMode::Ffa, world) == 1);
    }
    SECTION("smoke prevents tracking until it clears") {
        const std::array clouds{game::SmokeCloud{{3, 1, 0}, 1}};
        CHECK_FALSE(game::step_sentry(sentry, players, game::MatchMode::Tdm, world, clouds, 91));
        CHECK(sentry.view.yaw == 0.0f);
        CHECK_FALSE(game::step_sentry(sentry, players, game::MatchMode::Tdm, world, clouds,
                                      1 + game::kSmokeTicks));
        CHECK(sentry.view.yaw > 0.0f);
    }
    SECTION("team modes skip friendlies, occluded targets and dead enemies") {
        const auto tick = [&] {
            return game::step_sentry(sentry, players, game::MatchMode::Domination, world);
        };
        CHECK_FALSE(tick());
        CHECK(sentry.view.yaw > 0.0f);
        CHECK(sentry.view.yaw < 0.1f);
        std::optional<std::uint8_t> target;
        for (int i = 0; i < 32 && !target; ++i) {
            target = tick();
        }
        REQUIRE(target == 4);
        for (int i = 1; i < 12; ++i) {
            CHECK_FALSE(tick());
        }
        CHECK(tick() == 4);
        players[4].alive = false;
        players[5].alive = false;
        for (int i = 0; i < 60; ++i) {
            CHECK_FALSE(tick());
        }
    }
}

TEST_CASE("a sentry can be hit only while alive and deployed", "[streak][sentry]") {
    game::Sentry sentry{{0, {0, 0.75f, -5}, 0, 1800, 100}, game::Team::A};
    const auto hit = [&] { return game::hit_sentry(sentry.view, {0, 0.75f, 0}, {0, 0, -1}); };
    REQUIRE(hit());
    CHECK(*hit() == Approx(5.0f - game::kSentryRadius));
    CHECK_FALSE(game::hit_sentry(sentry.view, {1, 0.75f, 0}, {0, 0, -1}));
    SECTION("destroyed") {
        sentry.view.health = 0;
    }
    SECTION("expired") {
        sentry.view.ticks = 0;
    }
    CHECK_FALSE(hit());
    game::Contestants players{};
    players[1] = {game::Team::B, {0, 0, -7}, true};
    eng::PhysicsWorld world;
    CHECK_FALSE(game::step_sentry(sentry, players, game::MatchMode::Tdm, world));
}

TEST_CASE("bot purchases and bomb holds take priority over marking a strike", "[bot][search]") {
    game::BotState bot;
    auto senses = looking_at_enemy(15);
    senses.use_reward = true;
    senses.mark_strike = true;
    senses.equipped = 4;
    senses.purchase = game::BuyItem::Rifle;
    const auto purchase = run(bot, senses, {}, 1);
    CHECK(game::buy_item(purchase) == game::BuyItem::Rifle);
    CHECK_FALSE(game::has_button(purchase, game::Button::Streak));
    senses.purchase = game::BuyItem::None;
    senses.interact = true;
    senses.equipped = 0;
    const auto plant = run(bot, senses, {}, 1);
    CHECK(plant.buttons == static_cast<std::uint16_t>(game::Button::Use));
    senses.interact = false;
    const auto mark = run(bot, senses, {}, 1);
    CHECK(mark.buttons == static_cast<std::uint16_t>(game::Button::Streak));
    CHECK(mark.pitch == Approx(std::atan2(-game::kMove.eye_height, 15.0f)));
}
