#include "game/shared/weapon.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>

namespace {

using Catch::Approx;

constexpr float kTick = 1.0f / 60.0f;

game::WeaponConfig test_config() {
    game::WeaponConfig config;
    config.damage = 25.0f;
    config.rounds_per_minute = 600.0f;  // 0.1 s = 6 ticks between shots
    config.magazine_size = 5;
    config.reload_seconds = 0.5f;  // 30 ticks
    return config;
}

TEST_CASE("Zombie upgrades affect only the chosen gun and stack with firing perks",
          "[weapon][zombies]") {
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons, test_config());
    arsenal.weapons[game::kKnifeSlot].melee = true;
    arsenal.weapons[game::kKnifeSlot].magazine_size = 0;
    arsenal.weapons[game::kRocketSlot].rocket = true;
    arsenal.weapons[game::kRocketSlot].magazine_size = 1;
    arsenal.weapons[game::kLmgSlot].magazine_size = 200;
    game::Loadout player;
    player.upgrades = (1u << game::kRifleSlot) | (1u << game::kRocketSlot) | (1u << game::kLmgSlot);
    player.zombie_perks = game::zombie_perk_bit(game::ZombiePerk::Ratchet) |
                          game::zombie_perk_bit(game::ZombiePerk::Pulse);
    game::reset_loadout(player, arsenal);

    const auto rifle = game::effective_weapon(player, arsenal, game::kRifleSlot);
    CHECK(rifle.damage == 50.0f);
    CHECK(rifle.magazine_size == 8);
    CHECK(rifle.rounds_per_minute == 750.0f);
    CHECK(rifle.reload_seconds == Approx(0.35f));
    CHECK(player.weapons[game::kRifleSlot].ammo == 8);
    CHECK(player.weapons[game::kRocketSlot].ammo == 2);
    CHECK(player.weapons[game::kLmgSlot].ammo == 255);
    const auto pistol = game::effective_weapon(player, arsenal, game::kPistolSlot);
    CHECK(pistol.damage == 25.0f);
    CHECK(pistol.magazine_size == 5);
    CHECK(pistol.rounds_per_minute == rifle.rounds_per_minute);
    CHECK(pistol.reload_seconds == rifle.reload_seconds);
    const auto knife = game::effective_weapon(player, arsenal, game::kKnifeSlot);
    CHECK(knife.rounds_per_minute == 600.0f);
    CHECK(knife.magazine_size == 0);

    // The same arsenal is still usable by a player with no purchases.
    const auto stock = game::effective_weapon({}, arsenal, game::kRifleSlot);
    CHECK(stock.damage == 25.0f);
    CHECK(stock.magazine_size == 5);
    CHECK(stock.reload_seconds == 0.5f);
    CHECK(stock.rounds_per_minute == 600.0f);
}

TEST_CASE("weapon config parses a full file", "[weapon]") {
    const auto config = game::parse_weapon_config(R"(# test weapon
name=blaster
damage=40
rounds_per_minute=300
magazine_size=8
reload_seconds=2.5
range=60
spread_degrees=1.5
)");
    REQUIRE(config.has_value());
    CHECK(config->name == "blaster");
    CHECK(config->damage == 40.0f);
    CHECK(config->rounds_per_minute == 300.0f);
    CHECK(config->magazine_size == 8);
    CHECK(config->reload_seconds == 2.5f);
    CHECK(config->range == 60.0f);
    CHECK(config->spread_degrees == 1.5f);
    CHECK(config->shot_interval_seconds() == Catch::Approx(0.2f));
}

TEST_CASE("weapon config rejects malformed values and bad ranges", "[weapon]") {
    CHECK_FALSE(game::parse_weapon_config("damage=abc").has_value());
    CHECK_FALSE(game::parse_weapon_config("damage=nan").has_value());
    CHECK_FALSE(game::parse_weapon_config("reload_seconds=inf").has_value());
    CHECK_FALSE(game::parse_weapon_config("no equals sign here").has_value());
    CHECK_FALSE(game::parse_weapon_config("magazine_size=0").has_value());
    CHECK_FALSE(game::parse_weapon_config("rounds_per_minute=-5").has_value());
    // Unknown keys are skipped, not fatal.
    CHECK(game::parse_weapon_config("shiny=true\ndamage=10").has_value());
}

TEST_CASE("a rocket launcher requires one projectile per load", "[weapon][rocket]") {
    const std::string launcher = "rocket=true\nmagazine_size=1\n";
    const auto parsed = game::parse_weapon_config(launcher);
    REQUIRE(parsed);
    CHECK(parsed->rocket);
    CHECK_FALSE(game::parse_weapon_config("rocket=maybe"));
    CHECK_FALSE(game::parse_weapon_config(launcher + "melee=true"));
    CHECK_FALSE(game::parse_weapon_config(launcher + "pellets=2"));
    CHECK_FALSE(game::parse_weapon_config(launcher + "reload_seconds=0"));
    CHECK_FALSE(game::parse_weapon_config("rocket=true\nmagazine_size=2"));
}

TEST_CASE("fire rate is gated by the shot interval", "[weapon]") {
    const game::WeaponConfig config = test_config();
    game::WeaponState state;
    state.ammo = config.magazine_size;

    int shots = 0;
    for (int i = 0; i < 24; ++i) {  // 24 ticks = 0.4 s -> shots at ticks 0,6,12,18
        const auto result = game::update_weapon(state, config, true, false, kTick);
        if (result.fired) {
            ++shots;
        }
    }
    CHECK(shots == 4);
    CHECK(state.ammo == config.magazine_size - 4);
}

TEST_CASE("empty magazine dry-fires once and auto-reloads", "[weapon]") {
    const game::WeaponConfig config = test_config();
    game::WeaponState state;
    state.ammo = 0;

    const auto first = game::update_weapon(state, config, true, false, kTick);
    CHECK(first.dry_fired);
    CHECK(first.reload_started);
    CHECK_FALSE(first.fired);
    CHECK(state.reloading());

    // While reloading, holding fire does nothing.
    bool fired_or_dry = false;
    bool finished = false;
    for (int i = 0; i < 40; ++i) {
        const auto result = game::update_weapon(state, config, true, false, kTick);
        fired_or_dry |= result.dry_fired;
        finished |= result.reload_finished;
        if (result.reload_finished) {
            break;
        }
    }
    CHECK_FALSE(fired_or_dry);
    CHECK(finished);
    CHECK(state.ammo == config.magazine_size);
}

TEST_CASE("manual reload only with a non-full magazine", "[weapon]") {
    const game::WeaponConfig config = test_config();
    game::WeaponState state;
    state.ammo = config.magazine_size;

    // Full mag: reload request ignored.
    auto result = game::update_weapon(state, config, false, true, kTick);
    CHECK_FALSE(result.reload_started);

    // Fire once, then reload works and refills.
    game::update_weapon(state, config, true, false, kTick);
    CHECK(state.ammo == config.magazine_size - 1);
    result = game::update_weapon(state, config, false, true, kTick);
    CHECK(result.reload_started);
    for (int i = 0; i < 40 && state.reloading(); ++i) {
        game::update_weapon(state, config, false, false, kTick);
    }
    CHECK(state.ammo == config.magazine_size);
}

// A melee weapon is not a gun with absurd stats. Every one of these would be
// wrong if the knife were modelled as `magazine_size = 999999`: it would
// still dry-fire eventually, still auto-reload, and still show a round count.
TEST_CASE("a melee weapon never runs dry and never reloads", "[weapon]") {
    game::WeaponConfig knife;
    knife.melee = true;
    knife.magazine_size = 0;
    knife.rounds_per_minute = 150.0f;
    knife.reload_seconds = 0.0f;

    game::WeaponState state;
    state.ammo = 0;  // and it stays there

    int fired = 0;
    for (int tick = 0; tick < 600; ++tick) {  // ten seconds of holding it down
        const game::WeaponTickResult r = game::update_weapon(
            state, knife, /*fire_held=*/true, /*reload_requested=*/false, 1.0f / 60.0f);
        if (r.fired) {
            ++fired;
        }
        CHECK_FALSE(r.dry_fired);
        CHECK_FALSE(r.reload_started);
        CHECK_FALSE(state.reloading());
    }
    // 150 rpm over 10 s is 25 swings, give or take one for tick alignment.
    CHECK(fired >= 24);
    CHECK(fired <= 26);
    CHECK(state.ammo == 0);
}

TEST_CASE("an explicit reload request does nothing to a melee weapon", "[weapon]") {
    game::WeaponConfig knife;
    knife.melee = true;
    knife.magazine_size = 0;
    knife.reload_seconds = 2.0f;

    game::WeaponState state;
    const game::WeaponTickResult r = game::update_weapon(state, knife, /*fire_held=*/false,
                                                         /*reload_requested=*/true, 1.0f / 60.0f);
    CHECK_FALSE(r.reload_started);
    CHECK_FALSE(state.reloading());
}

// The knife relaxes exactly one validation rule, and only for itself.
TEST_CASE("magazine_size 0 is allowed only with melee", "[weapon]") {
    const std::string body =
        "name=x\ndamage=10\nrounds_per_minute=100\nreload_seconds=0\nrange=2\n";
    CHECK_FALSE(game::parse_weapon_config(body + "magazine_size=0\n").has_value());
    CHECK(game::parse_weapon_config(body + "magazine_size=0\nmelee=true\n").has_value());
    // Negative is still nonsense either way.
    CHECK_FALSE(game::parse_weapon_config(body + "magazine_size=-1\nmelee=true\n").has_value());
    // And a non-boolean melee value fails the parse rather than defaulting.
    CHECK_FALSE(game::parse_weapon_config(body + "magazine_size=1\nmelee=maybe\n").has_value());
}

// A weapon with a falloff band from 10 m to 30 m keeping half its damage.
game::WeaponConfig falloff_config() {
    game::WeaponConfig config = test_config();
    config.damage = 100.0f;
    config.falloff_start_meters = 10.0f;
    config.falloff_end_meters = 30.0f;
    config.falloff_min_fraction = 0.5f;
    return config;
}

TEST_CASE("damage falls off linearly between the falloff bounds", "[weapon]") {
    const game::WeaponConfig config = falloff_config();

    // Full damage right up to the start of the band...
    CHECK(game::damage_at_distance(config, 0.0f) == Approx(100.0f));
    CHECK(game::damage_at_distance(config, 10.0f) == Approx(100.0f));
    // ...linear across it...
    CHECK(game::damage_at_distance(config, 20.0f) == Approx(75.0f));
    CHECK(game::damage_at_distance(config, 25.0f) == Approx(62.5f));
    // ...and flat at the floor from the end onwards, never below it.
    CHECK(game::damage_at_distance(config, 30.0f) == Approx(50.0f));
    CHECK(game::damage_at_distance(config, 100.0f) == Approx(50.0f));
    CHECK(game::damage_at_distance(config, 10000.0f) == Approx(50.0f));
}

TEST_CASE("a weapon that says nothing about falloff does not have any", "[weapon]") {
    // The compatibility guarantee: the four configs that shipped before
    // falloff existed must keep doing exactly what they say at every range.
    const game::WeaponConfig config = test_config();
    REQUIRE(config.falloff_min_fraction == 1.0f);
    CHECK(game::damage_at_distance(config, 0.0f) == Approx(config.damage));
    CHECK(game::damage_at_distance(config, 50.0f) == Approx(config.damage));
    CHECK(game::damage_at_distance(config, 1000.0f) == Approx(config.damage));
}

TEST_CASE("damage falloff never produces a negative or NaN result", "[weapon]") {
    game::WeaponConfig config = falloff_config();

    // A floor outside 0..1 is clamped rather than inverted or amplified.
    config.falloff_min_fraction = -3.0f;
    CHECK(game::damage_at_distance(config, 1000.0f) == Approx(0.0f));
    config.falloff_min_fraction = 4.0f;
    CHECK(game::damage_at_distance(config, 1000.0f) == Approx(100.0f));

    // A band that runs backwards is treated as no band at all.
    config = falloff_config();
    config.falloff_start_meters = 50.0f;
    config.falloff_end_meters = 10.0f;
    CHECK(game::damage_at_distance(config, 100.0f) == Approx(100.0f));

    // A zero-width band cannot divide by its own width.
    config = falloff_config();
    config.falloff_start_meters = 20.0f;
    config.falloff_end_meters = 20.0f;
    const float at_band = game::damage_at_distance(config, 20.0f);
    CHECK(std::isfinite(at_band));

    // A NaN distance falls through to full damage rather than spreading.
    CHECK(std::isfinite(
        game::damage_at_distance(falloff_config(), std::numeric_limits<float>::quiet_NaN())));
}

TEST_CASE("falloff and hit zones compose without either being lost", "[weapon]") {
    const game::WeaponConfig config = falloff_config();

    // Halfway down the band is 75; a head shot doubles what the range left
    // rather than doubling the muzzle damage and attenuating that.
    const float base = game::damage_at_distance(config, 20.0f);
    CHECK(base == Approx(75.0f));
    CHECK(base * game::zone_damage_multiplier(config, game::HitZone::Head) == Approx(150.0f));
    CHECK(base * game::zone_damage_multiplier(config, game::HitZone::Torso) == Approx(75.0f));
    CHECK(base * game::zone_damage_multiplier(config, game::HitZone::Leg) == Approx(56.25f));
}

TEST_CASE("a falloff band that runs backwards is rejected at parse", "[weapon]") {
    const std::string body =
        "name=x\ndamage=10\nrounds_per_minute=60\nreload_seconds=1\nrange=10\nmagazine_size=1\n";
    // The good case, so the rejections below are about the band and not the
    // rest of the file.
    CHECK(game::parse_weapon_config(body + "falloff_start_meters=5\nfalloff_end_meters=9\n"
                                           "falloff_min_fraction=0.5\n")
              .has_value());
    CHECK_FALSE(game::parse_weapon_config(body + "falloff_start_meters=9\nfalloff_end_meters=5\n")
                    .has_value());
    CHECK_FALSE(game::parse_weapon_config(body + "falloff_min_fraction=1.5\n").has_value());
    CHECK_FALSE(game::parse_weapon_config(body + "falloff_min_fraction=-0.1\n").has_value());
    CHECK_FALSE(game::parse_weapon_config(body + "falloff_start_meters=-1\n").has_value());
    CHECK_FALSE(game::parse_weapon_config(body + "falloff_min_fraction=half\n").has_value());
}

TEST_CASE("a burst repeats its recoil pattern and only advances on a shot", "[weapon][recoil]") {
    const game::Arsenal arsenal{{test_config()}};
    game::Loadout first;
    game::Loadout second;
    game::reset_loadout(first, arsenal);
    game::reset_loadout(second, arsenal);
    for (int tick = 0; tick < 30; ++tick) {
        const auto previous = first.recoil;
        const auto result = game::update_loadout(first, arsenal, 0, true, false, kTick);
        game::update_loadout(second, arsenal, 0, true, false, kTick);
        CHECK(first.recoil.shots == previous.shots + (result.fired ? 1 : 0));
        CHECK(first.recoil.pitch == second.recoil.pitch);
        CHECK(first.recoil.yaw == second.recoil.yaw);
        CHECK(game::shot_direction(first, 0.1f, 0.2f) ==
              game::view_direction(0.1f + first.recoil.yaw, 0.2f + first.recoil.pitch));
        if (result.fired && first.recoil.shots == 1) {
            CHECK(first.recoil.pitch == Approx(0.003f));
            CHECK(first.recoil.yaw > 0.0f);
        }
        if (result.fired && first.recoil.shots == 2) {
            CHECK(first.recoil.pitch == Approx(0.008f));
            CHECK(first.recoil.yaw < 0.0f);
        }
    }
    REQUIRE(first.recoil.shots == 5);
    CHECK(game::shot_direction(first, 0.0f, glm::radians(89.0f)).z < 0.0f);
}

TEST_CASE("recoil settles and restarts the pattern after a pause or switch", "[weapon][recoil]") {
    const game::Arsenal arsenal{{test_config(), test_config()}};
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    for (int i = 0; i < 23; ++i) {
        game::update_loadout(loadout, arsenal, 0, true, false, kTick);
    }
    const float peak = loadout.recoil.pitch;
    REQUIRE(peak > 0.0f);
    SECTION("idle") {
        for (int i = 0; i < 60; ++i) {
            const float previous = loadout.recoil.pitch;
            game::update_loadout(loadout, arsenal, 0, false, false, kTick);
            CHECK(loadout.recoil.pitch <= previous);
            CHECK(loadout.recoil.pitch >= 0.0f);
        }
    }
    SECTION("switch") {
        REQUIRE(game::update_loadout(loadout, arsenal, 1, false, false, kTick).switched);
    }
    CHECK(loadout.recoil.pitch == 0.0f);
    CHECK(loadout.recoil.yaw == 0.0f);
    CHECK(loadout.recoil.shots == 0);
    CHECK(loadout.recoil.idle == 0.0f);
}

TEST_CASE("weapon patterns differ and ADS and crouching each reduce the kick", "[weapon][recoil]") {
    const auto first_kick = [](const char* name, bool aim, bool crouch) {
        auto config = test_config();
        config.name = name;
        config.ads_seconds = 0.0f;
        config.ads_fov_scale = 0.7f;
        const game::Arsenal arsenal{{config}};
        game::Loadout loadout;
        game::reset_loadout(loadout, arsenal);
        REQUIRE(game::update_loadout(loadout, arsenal, 0, true, false, kTick, aim, crouch).fired);
        return loadout.recoil.pitch;
    };
    const auto rifle = first_kick("rifle", false, false);
    CHECK(first_kick("smg", false, false) < rifle);
    CHECK(first_kick("shotgun", false, false) > rifle);
    CHECK(first_kick("sniper", false, false) > 0.0f);
    CHECK(first_kick("pistol", false, false) > 0.0f);
    CHECK(first_kick("lmg", false, false) < rifle);
    CHECK(first_kick("rocket", false, false) == 0.0f);
    CHECK(first_kick("rifle", true, false) == Approx(rifle * 0.55f));
    CHECK(first_kick("rifle", false, true) == Approx(rifle * 0.75f));
    CHECK(first_kick("rifle", true, true) == Approx(rifle * 0.55f * 0.75f));
    CHECK(first_kick("custom", false, false) == 0.0f);
}

TEST_CASE("a melee swing or dry fire adds no recoil", "[weapon][recoil]") {
    auto config = test_config();
    SECTION("melee") {
        config.melee = true;
    }
    SECTION("empty magazine") {
        config.melee = false;
    }
    const game::Arsenal arsenal{{config}};
    game::Loadout loadout;
    const auto result = game::update_loadout(loadout, arsenal, 0, true, false, kTick);
    CHECK(result.fired == config.melee);
    CHECK(result.dry_fired == !config.melee);
    CHECK(loadout.recoil.shots == 0);
    CHECK(game::shot_direction(loadout, 0.3f, -0.2f) == game::view_direction(0.3f, -0.2f));
}

TEST_CASE("a long automatic burst stays within the snapshot bounds", "[weapon][recoil]") {
    auto config = test_config();
    config.name = "smg";
    config.magazine_size = 35;
    config.rounds_per_minute = 900.0f;
    const game::Arsenal arsenal{{config}};
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    for (int i = 0; i < 180 && loadout.weapons[0].ammo > 0; ++i) {
        game::update_loadout(loadout, arsenal, 0, true, false, kTick);
        CHECK(loadout.recoil.shots <= 32);
        CHECK(std::abs(loadout.recoil.pitch) <= 1.0f);
        CHECK(std::abs(loadout.recoil.yaw) <= 1.0f);
    }
    CHECK(loadout.weapons[0].ammo == 0);
    CHECK(loadout.recoil.shots == 32);
}

}  // namespace

TEST_CASE("An empty chamber cannot be refilled by the reload key or trigger", "[weapon][party]") {
    game::Arsenal guns;
    guns.weapons.resize(game::kMaxWeapons, test_config());
    game::Loadout held;
    held.chamber = true;
    held.slot = game::kPistolSlot;
    held.weapons[held.slot].ammo = 1;
    REQUIRE(game::update_loadout(held, guns, held.slot, true, false, kTick).fired);
    for (int i = 0; i < 100; ++i) {
        const auto shot =
            game::update_loadout(held, guns, held.slot, i % 2 == 0, i % 3 == 0, kTick);
        CHECK_FALSE(shot.fired);
        CHECK_FALSE(shot.reload_started);
    }
    CHECK(held.weapons[held.slot].ammo == 0);
}
