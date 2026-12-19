#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>

#include "engine/assets/paths.h"
#include "game/shared/rng.h"
#include "game/shared/weapon.h"

namespace {

using Catch::Approx;

constexpr float kTick = 1.0f / 60.0f;

game::Arsenal two_weapon_arsenal() {
    game::Arsenal arsenal;
    game::WeaponConfig rifle;
    rifle.name = "rifle";
    rifle.rounds_per_minute = 600.0f;  // 6 ticks between shots
    rifle.magazine_size = 10;
    rifle.switch_seconds = 0.2f;  // 12 ticks
    arsenal.weapons.push_back(rifle);

    game::WeaponConfig shotgun;
    shotgun.name = "shotgun";
    shotgun.rounds_per_minute = 60.0f;
    shotgun.magazine_size = 4;
    shotgun.pellets = 8;
    shotgun.spread_degrees = 5.0f;
    shotgun.automatic = false;
    shotgun.switch_seconds = 0.5f;
    arsenal.weapons.push_back(shotgun);
    return arsenal;
}

TEST_CASE("weapon config parses the new arsenal fields", "[weapon]") {
    const auto config = game::parse_weapon_config(R"(
name=boomstick
damage=11
rounds_per_minute=75
magazine_size=6
reload_seconds=2.6
range=40
spread_degrees=5.0
pellets=8
automatic=false
switch_seconds=0.5
)");
    REQUIRE(config.has_value());
    CHECK(config->pellets == 8);
    CHECK(config->spread_degrees == Approx(5.0f));
    CHECK_FALSE(config->automatic);
    CHECK(config->switch_seconds == Approx(0.5f));
}

TEST_CASE("weapon config carries a per-weapon fire sound", "[weapon]") {
    const auto named = game::parse_weapon_config("fire_sound=fire_shotgun.wav");
    REQUIRE(named.has_value());
    CHECK(named->fire_sound == "fire_shotgun.wav");

    // A weapon that says nothing about sound still has one: the knife relies
    // on this rather than shipping a gun report it has no business making.
    const auto silent = game::parse_weapon_config("damage=10");
    REQUIRE(silent.has_value());
    CHECK(silent->fire_sound == "fire.wav");
}

TEST_CASE("weapon config rejects a fire sound that leaves assets/sounds", "[weapon]") {
    // The value is joined onto assets/sounds/ at playback, so a separator or a
    // parent hop would let a config name any file on disk. Rejected at parse
    // time, where it fails the whole weapon loudly, rather than at playback,
    // where a missing file is swallowed as "sound is never fatal".
    CHECK_FALSE(game::parse_weapon_config("fire_sound=../../etc/passwd").has_value());
    CHECK_FALSE(game::parse_weapon_config("fire_sound=sub/dir.wav").has_value());
    CHECK_FALSE(game::parse_weapon_config("fire_sound=sub\\dir.wav").has_value());
    CHECK_FALSE(game::parse_weapon_config("fire_sound=").has_value());
}

game::Arsenal shipped_arsenal() {
    const auto root = eng::find_assets_root();
    REQUIRE(root.has_value());
    game::Arsenal arsenal;
    for (const char* weapon_name : game::kWeaponNames) {
        CAPTURE(weapon_name);
        const auto text =
            eng::read_text_file(*root / "weapons" / (std::string(weapon_name) + ".cfg"));
        REQUIRE(text.has_value());
        const auto config = game::parse_weapon_config(*text);
        REQUIRE(config.has_value());
        REQUIRE(config->name == weapon_name);
        INFO(weapon_name << " -> " << config->fire_sound);
        CHECK(std::filesystem::is_regular_file(*root / "sounds" / config->fire_sound));
        arsenal.weapons.push_back(*config);
    }
    return arsenal;
}

TEST_CASE("the shared weapon list matches every shipped config, model and sound",
          "[weapon][assets]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root.has_value());
    const auto arsenal = shipped_arsenal();
    const std::set<std::string> expected(game::kWeaponNames.begin(), game::kWeaponNames.end());
    REQUIRE(expected.size() == game::kMaxWeapons);
    for (const auto* extension : {".cfg", ".glb"}) {
        CAPTURE(extension);
        std::set<std::string> found;
        for (const auto& file : std::filesystem::directory_iterator(*root / "weapons")) {
            if (file.is_regular_file() && file.path().extension() == extension)
                found.insert(file.path().stem().string());
        }
        CHECK(found == expected);
    }
    CHECK(arsenal.at(0).name == "rifle");
    CHECK(arsenal.at(1).name == "smg");
    CHECK(arsenal.at(2).name == "shotgun");
    CHECK(arsenal.at(3).name == "sniper");
    CHECK(arsenal.at(4).name == "knife");
    CHECK(arsenal.at(5).name == "pistol");
    CHECK(arsenal.at(6).name == "lmg");
    CHECK(arsenal.at(7).name == "rocket");
    for (std::size_t slot = 0; slot < arsenal.size(); ++slot) {
        CAPTURE(slot);
        CHECK(arsenal.weapons[slot].melee == (slot == game::kKnifeSlot));
        CHECK(arsenal.weapons[slot].rocket == (slot == game::kRocketSlot));
    }
}

TEST_CASE("sniper zoom is accurate from the first tick and leaves the camera kick intact",
          "[weapon][ads]") {
    const auto arsenal = shipped_arsenal();
    const auto& sniper = arsenal.at(game::kSniperSlot);
    for (const int ticks : {0, 9, 30}) {
        CAPTURE(ticks);
        game::Loadout loadout;
        game::reset_loadout(loadout, arsenal);
        loadout.slot = game::kSniperSlot;
        for (int i = 0; i < ticks; ++i)
            game::update_loadout(loadout, arsenal, loadout.slot, false, false, kTick, true);
        const auto shot =
            game::update_loadout(loadout, arsenal, loadout.slot, true, false, kTick, true);
        REQUIRE(shot.fired);
        CHECK_FALSE(shot.stab);
        CHECK(loadout.ads_fraction > 0.0f);
        CHECK(game::effective_spread_degrees(sniper, loadout.ads_fraction) == 0.0f);
        CHECK(game::shot_direction(loadout, 0.75f, -0.25f) == game::view_direction(0.75f, -0.25f));
        CHECK(loadout.recoil.pitch > 0.0f);
        CHECK(loadout.weapons[loadout.slot].ammo == sniper.magazine_size - 1);
        // Holding through the bolt cycle still requires a fresh trigger pull.
        for (int i = 0; i < 90; ++i)
            CHECK_FALSE(
                game::update_loadout(loadout, arsenal, loadout.slot, true, false, kTick, true)
                    .fired);
    }
}

TEST_CASE("knife buttons share a cooldown and only secondary doubles the damage",
          "[weapon][knife]") {
    const auto arsenal = shipped_arsenal();
    const auto& knife = arsenal.at(game::kKnifeSlot);
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    loadout.slot = game::kKnifeSlot;
    const auto attack = [&](bool primary, bool secondary) {
        return game::update_loadout(loadout, arsenal, loadout.slot, primary, false, kTick,
                                    secondary);
    };
    const auto slash = attack(true, false);
    REQUIRE(slash.fired);
    CHECK_FALSE(slash.stab);
    CHECK(game::damage_at_distance(knife, 1.0f, slash.stab) == 55.0f);
    CHECK(loadout.weapons[loadout.slot].cooldown_seconds == Approx(0.4f));
    const auto blocked = attack(false, true);
    CHECK_FALSE(blocked.fired);
    CHECK_FALSE(blocked.stab);
    for (int i = 0; i < 24; ++i)
        attack(false, false);
    const auto stab = attack(true, true);
    REQUIRE(stab.fired);
    CHECK(stab.stab);
    CHECK(game::damage_at_distance(knife, 1.0f, stab.stab) == 110.0f);
    CHECK(loadout.weapons[loadout.slot].cooldown_seconds == Approx(0.8f));
    CHECK(loadout.ads_fraction == 0.0f);
    CHECK(loadout.recoil.shots == 0);
    CHECK_FALSE(attack(true, false).fired);
    game::InputCommand command;
    game::set_button(command, game::Button::Aim, true);
    CHECK(game::wants_secondary(command, knife, true));
    CHECK_FALSE(game::wants_secondary(command, knife, false, false));
    CHECK_FALSE(game::wants_secondary(command, arsenal.at(game::kSniperSlot), true));
}

TEST_CASE("the new weapons keep distinct firing and reload rules", "[weapon][assets]") {
    const auto arsenal = shipped_arsenal();
    const auto& rifle = arsenal.at(game::kRifleSlot);
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    SECTION("the pistol draws quickly and fires once per pull") {
        const auto& pistol = arsenal.at(game::kPistolSlot);
        CHECK(pistol.switch_seconds < rifle.switch_seconds);
        CHECK(pistol.damage < rifle.damage);
        CHECK(pistol.head_multiplier > rifle.head_multiplier);
        auto& state = loadout.weapons[game::kPistolSlot];
        REQUIRE(state.ammo == 12);
        REQUIRE(game::update_weapon(state, pistol, true, false, kTick).fired);
        for (int i = 0; i < 60; ++i)
            CHECK_FALSE(game::update_weapon(state, pistol, true, false, kTick).fired);
        game::update_weapon(state, pistol, false, false, kTick);
        CHECK(game::update_weapon(state, pistol, true, false, kTick).fired);
        CHECK(state.ammo == 10);
    }
    SECTION("the LMG sustains a long burst with little drift") {
        const auto& lmg = arsenal.at(game::kLmgSlot);
        CHECK(lmg.reload_seconds > rifle.reload_seconds);
        CHECK(lmg.ads_seconds > rifle.ads_seconds);
        auto& state = loadout.weapons[game::kLmgSlot];
        REQUIRE(state.ammo == 100);
        for (int tick = 0; tick < 780 && state.ammo > 0; ++tick) {
            game::update_loadout(loadout, arsenal, game::kLmgSlot, true, false, kTick);
            CHECK(std::abs(loadout.recoil.pitch) < 0.04f);
            CHECK(std::abs(loadout.recoil.yaw) < 0.01f);
        }
        CHECK(state.ammo == 0);
        CHECK(loadout.recoil.pitch > 0.0f);
    }
    SECTION("the launcher fires a single round before a slow reload") {
        const auto& launcher = arsenal.at(game::kRocketSlot);
        CHECK(launcher.reload_seconds > rifle.reload_seconds);
        auto& state = loadout.weapons[game::kRocketSlot];
        REQUIRE(state.ammo == 1);
        REQUIRE(game::update_weapon(state, launcher, true, false, kTick).fired);
        CHECK(state.ammo == 0);
        REQUIRE(game::update_weapon(state, launcher, false, true, kTick).reload_started);
        for (int i = 0; i < 120; ++i)
            CHECK_FALSE(game::update_weapon(state, launcher, true, false, kTick).fired);
        CHECK(state.reloading());
    }
}

TEST_CASE("weapon config rejects out-of-range arsenal fields", "[weapon]") {
    CHECK_FALSE(game::parse_weapon_config("pellets=0").has_value());
    CHECK_FALSE(game::parse_weapon_config("pellets=999").has_value());
    CHECK_FALSE(game::parse_weapon_config("spread_degrees=-1").has_value());
    CHECK_FALSE(game::parse_weapon_config("spread_degrees=90").has_value());
    CHECK_FALSE(game::parse_weapon_config("automatic=maybe").has_value());
}

TEST_CASE("semi-automatic weapons need a fresh trigger pull", "[weapon]") {
    game::WeaponConfig config;
    config.automatic = false;
    config.rounds_per_minute = 6000.0f;  // cooldown is not the limiter here
    config.magazine_size = 10;
    game::WeaponState state;
    state.ammo = 10;

    // Holding the trigger fires exactly once.
    int shots = 0;
    for (int i = 0; i < 30; ++i) {
        if (game::update_weapon(state, config, true, false, kTick).fired) {
            ++shots;
        }
    }
    CHECK(shots == 1);

    // Releasing and pulling again fires again.
    game::update_weapon(state, config, false, false, kTick);
    CHECK(game::update_weapon(state, config, true, false, kTick).fired);
}

TEST_CASE("automatic weapons keep firing while held", "[weapon]") {
    game::WeaponConfig config;
    config.automatic = true;
    config.rounds_per_minute = 600.0f;  // every 6 ticks
    config.magazine_size = 10;
    game::WeaponState state;
    state.ammo = 10;

    int shots = 0;
    for (int i = 0; i < 24; ++i) {
        if (game::update_weapon(state, config, true, false, kTick).fired) {
            ++shots;
        }
    }
    CHECK(shots == 4);
}

TEST_CASE("loadout switches weapons after the raise delay", "[weapon]") {
    const game::Arsenal arsenal = two_weapon_arsenal();
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    CHECK(loadout.slot == 0);
    CHECK(loadout.weapons[0].ammo == 10);
    CHECK(loadout.weapons[1].ammo == 4);

    // Asking for slot 1 switches immediately but starts a raise timer.
    const auto result = game::update_loadout(loadout, arsenal, 1, false, false, kTick);
    CHECK(result.switched);
    CHECK(loadout.slot == 1);
    CHECK(loadout.switch_remaining_seconds > 0.0f);

    // Firing is blocked for the whole raise (0.5 s = 30 ticks).
    int shots_during_raise = 0;
    for (int i = 0; i < 28; ++i) {
        if (game::update_loadout(loadout, arsenal, 1, true, false, kTick).fired) {
            ++shots_during_raise;
        }
    }
    CHECK(shots_during_raise == 0);
    CHECK(loadout.weapons[1].ammo == 4);

    // The shotgun is semi-automatic, so even once raised it needs a fresh
    // pull: release, then squeeze.
    for (int i = 0; i < 5; ++i) {
        game::update_loadout(loadout, arsenal, 1, false, false, kTick);
    }
    int shots = 0;
    for (int i = 0; i < 5; ++i) {
        if (game::update_loadout(loadout, arsenal, 1, true, false, kTick).fired) {
            ++shots;
        }
    }
    CHECK(shots == 1);                     // exactly one shot per pull
    CHECK(loadout.weapons[1].ammo == 3);   // used the shotgun's mag
    CHECK(loadout.weapons[0].ammo == 10);  // rifle untouched
}

TEST_CASE("loadout ignores out-of-range slots", "[weapon]") {
    const game::Arsenal arsenal = two_weapon_arsenal();
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    // Slot 3 does not exist in a 2-weapon arsenal: clamp to 0, never index
    // out of bounds.
    game::update_loadout(loadout, arsenal, 3, false, false, kTick);
    CHECK(loadout.slot == 0);
}

TEST_CASE("spread is deterministic and stays inside the cone", "[rng]") {
    const glm::vec3 forward{0.0f, 0.0f, -1.0f};
    const float cone = glm::radians(5.0f);

    // Same seed -> same direction, always (replay depends on this).
    const glm::vec3 a = game::spread_direction(forward, cone, 12345u);
    const glm::vec3 b = game::spread_direction(forward, cone, 12345u);
    CHECK(a.x == b.x);
    CHECK(a.y == b.y);
    CHECK(a.z == b.z);

    // Different seeds -> different directions, all within the cone.
    std::set<std::pair<float, float>> distinct;
    for (std::uint32_t seed = 0; seed < 200; ++seed) {
        const glm::vec3 dir = game::spread_direction(forward, cone, seed);
        CHECK(glm::length(dir) == Approx(1.0f).margin(1e-5f));
        const float angle = std::acos(std::clamp(glm::dot(dir, forward), -1.0f, 1.0f));
        CHECK(angle <= cone + 1e-4f);
        distinct.emplace(dir.x, dir.y);
    }
    CHECK(distinct.size() > 150);  // genuinely varied, not a constant
}

TEST_CASE("zero spread returns the exact aim direction", "[rng]") {
    const glm::vec3 forward = glm::normalize(glm::vec3{0.3f, -0.2f, -1.0f});
    const glm::vec3 dir = game::spread_direction(forward, 0.0f, 999u);
    CHECK(dir.x == forward.x);
    CHECK(dir.y == forward.y);
    CHECK(dir.z == forward.z);
}

// --- aim down sights (M49) --------------------------------------------------
// ADS is the first thing the client predicts that changes what the SERVER
// rolls, so the transition has to be identical on both sides. These pin the
// rules that make that true.

namespace {

game::Arsenal ads_arsenal() {
    game::Arsenal arsenal;
    game::WeaponConfig scoped;
    scoped.name = "scoped";
    scoped.spread_degrees = 4.0f;
    scoped.ads_fov_scale = 0.5f;
    scoped.ads_spread_scale = 0.25f;
    scoped.ads_seconds = 0.1f;  // 6 ticks
    scoped.switch_seconds = 0.0f;
    arsenal.weapons.push_back(scoped);

    game::WeaponConfig blade;
    blade.name = "blade";
    blade.melee = true;
    blade.magazine_size = 0;
    blade.spread_degrees = 0.0f;
    blade.switch_seconds = 0.0f;
    arsenal.weapons.push_back(blade);
    return arsenal;
}

}  // namespace

TEST_CASE("sights raise and lower over the configured time", "[weapon][ads]") {
    const game::Arsenal arsenal = ads_arsenal();
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);

    CHECK(loadout.ads_fraction == 0.0f);
    for (int tick = 0; tick < 6; ++tick) {
        game::update_loadout(loadout, arsenal, 0, false, false, kTick, /*aim_held=*/true);
    }
    CHECK(loadout.ads_fraction == Approx(1.0f));

    // ...and holding longer cannot push it past fully aimed.
    game::update_loadout(loadout, arsenal, 0, false, false, kTick, true);
    CHECK(loadout.ads_fraction == Approx(1.0f));

    for (int tick = 0; tick < 6; ++tick) {
        game::update_loadout(loadout, arsenal, 0, false, false, kTick, /*aim_held=*/false);
    }
    CHECK(loadout.ads_fraction == Approx(0.0f));
}

// The online client cannot call update_loadout: the server owns its magazine,
// its slot and its reload, so the whole weapon tick is skipped. But it still
// has to raise its own sights, or aiming zooms nothing and moves nothing --
// which is exactly what shipped, and what nobody caught, because offline
// practice DOES run the full tick and every screenshot taken of the feature
// was an offline one.
//
// So advance_ads is asserted here as its own rule, reachable without a
// Loadout, and update_loadout is asserted to agree with it tick for tick.
// Two callers, one answer.
TEST_CASE("the sights advance identically whoever is driving them", "[weapon][ads]") {
    const game::Arsenal arsenal = ads_arsenal();
    const game::WeaponConfig& scoped = arsenal.at(0);

    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    float bare = 0.0f;
    for (int tick = 0; tick < 4; ++tick) {
        game::update_loadout(loadout, arsenal, 0, false, false, kTick, /*aim_held=*/true);
        bare = game::advance_ads(bare, scoped, /*aim_held=*/true, kTick);
        CHECK(bare == Approx(loadout.ads_fraction));
    }
    for (int tick = 0; tick < 4; ++tick) {
        game::update_loadout(loadout, arsenal, 0, false, false, kTick, /*aim_held=*/false);
        bare = game::advance_ads(bare, scoped, /*aim_held=*/false, kTick);
        CHECK(bare == Approx(loadout.ads_fraction));
    }

    // Both ends clamp, so a long hold cannot bank progress that a release
    // then has to spend before the sights start coming down.
    CHECK(game::advance_ads(1.0f, scoped, true, kTick) == Approx(1.0f));
    CHECK(game::advance_ads(0.0f, scoped, false, kTick) == Approx(0.0f));

    // A weapon with nothing to raise never leaves the hip, so a client that
    // advances it for the knife still renders no zoom.
    CHECK(game::advance_ads(0.0f, arsenal.at(1), true, kTick) == Approx(0.0f));
}

TEST_CASE("the cone the server rolls follows the sights", "[weapon][ads]") {
    const game::Arsenal arsenal = ads_arsenal();
    const game::WeaponConfig& scoped = arsenal.at(0);

    CHECK(game::effective_spread_degrees(scoped, 0.0f) == Approx(4.0f));
    CHECK(game::effective_spread_degrees(scoped, 1.0f) == Approx(1.0f));  // 4 * 0.25
    CHECK(game::effective_spread_degrees(scoped, 0.5f) == Approx(2.5f));  // halfway
}

TEST_CASE("a scoped weapon fires, and fires the tightened cone", "[weapon][ads]") {
    // Aiming and firing are independent, and the shot that leaves a raised
    // weapon is the AIMED one. Neither half was asserted anywhere: every ADS
    // case above passes fire_held=false, and every firing case leaves
    // aim_held at its default. So "can you shoot while scoped?" was
    // unanswered by the suite, in a game whose entire ADS mechanic is a trade
    // of mobility for accuracy -- and a trade that silently cost the shot
    // would look exactly like one that worked.
    const game::Arsenal arsenal = ads_arsenal();
    const game::WeaponConfig& scoped = arsenal.at(0);

    // 600 rpm is a shot every 6 ticks and ads_seconds 0.1 is 6 ticks to full,
    // so 18 ticks covers the sights coming up AND several shots after they
    // are up. Only the LAST shot is asserted on: the first leaves while the
    // sights are still rising, and its half-raised cone is correct.
    struct Run {
        int shots = 0;
        float cone_on_last_shot = -1.0f;
        float ads_at_end = -1.0f;
    };
    const auto fire_for_18_ticks = [&](bool aim_held) {
        Run out;
        game::Loadout loadout;
        game::reset_loadout(loadout, arsenal);
        for (int tick = 0; tick < 18; ++tick) {
            const game::WeaponTickResult shot =
                game::update_loadout(loadout, arsenal, 0, /*fire_held=*/true,
                                     /*reload_requested=*/false, kTick, aim_held);
            if (shot.fired) {
                ++out.shots;
                // Exactly what server_game.cpp rolls the cone from at the
                // moment it decides where the pellets went.
                out.cone_on_last_shot =
                    game::effective_spread_degrees(scoped, loadout.ads_fraction);
            }
        }
        out.ads_at_end = loadout.ads_fraction;
        return out;
    };

    const Run aimed = fire_for_18_ticks(/*aim_held=*/true);
    const Run hip = fire_for_18_ticks(/*aim_held=*/false);

    // It fires at all, which is the question this test exists to answer.
    CHECK(aimed.shots > 1);
    // ...and at the same rate as from the hip. Aiming buys accuracy; it must
    // never quietly cost rate of fire.
    CHECK(aimed.shots == hip.shots);
    // Firing does not knock the sights back down. Recoil is a viewmodel
    // animation on the client, deliberately not a simulated loss of aim --
    // if it were, the server would have to agree about it.
    CHECK(aimed.ads_at_end == Approx(1.0f));
    // And the shot went out through the AIMED cone rather than the hip one,
    // which is the half that makes aiming worth doing.
    CHECK(aimed.cone_on_last_shot == Approx(1.0f));  // 4 * 0.25
    CHECK(hip.cone_on_last_shot == Approx(4.0f));
}

TEST_CASE("switching weapons drops the sights instantly", "[weapon][ads]") {
    // Otherwise the new weapon's first moments render through the old
    // weapon's zoom, and a knife comes up scoped.
    const game::Arsenal arsenal = ads_arsenal();
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    for (int tick = 0; tick < 6; ++tick) {
        game::update_loadout(loadout, arsenal, 0, false, false, kTick, true);
    }
    REQUIRE(loadout.ads_fraction == Approx(1.0f));

    game::update_loadout(loadout, arsenal, 1, false, false, kTick, true);
    CHECK(loadout.ads_fraction == 0.0f);
}

TEST_CASE("a melee weapon never raises sights", "[weapon][ads]") {
    const game::Arsenal arsenal = ads_arsenal();
    CHECK_FALSE(game::supports_ads(arsenal.at(1)));

    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    game::update_loadout(loadout, arsenal, 1, false, false, kTick, true);
    for (int tick = 0; tick < 20; ++tick) {
        game::update_loadout(loadout, arsenal, 1, false, false, kTick, /*aim_held=*/true);
    }
    CHECK(loadout.ads_fraction == 0.0f);
}

TEST_CASE("a weapon with no sights to raise does not pretend to have them", "[weapon][ads]") {
    game::WeaponConfig plain;  // both scales default to 1.0
    CHECK_FALSE(game::supports_ads(plain));
    plain.ads_spread_scale = 0.5f;
    CHECK(game::supports_ads(plain));
}

TEST_CASE("sprinting wins over aiming", "[weapon][ads]") {
    // The entire cost of aiming: you cannot be sprinting and aimed at once.
    // This rule lives in shared code precisely so the client's prediction and
    // the server's authority cannot disagree about it.
    game::InputCommand command;
    game::set_button(command, game::Button::Aim, true);
    CHECK(game::wants_ads(command, /*sprinting=*/false));
    CHECK_FALSE(game::wants_ads(command, /*sprinting=*/true));

    game::set_button(command, game::Button::Aim, false);
    CHECK_FALSE(game::wants_ads(command, false));
}

TEST_CASE("ads_seconds of zero means instant sights", "[weapon][ads]") {
    game::Arsenal arsenal = ads_arsenal();
    arsenal.weapons[0].ads_seconds = 0.0f;
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    game::update_loadout(loadout, arsenal, 0, false, false, kTick, true);
    CHECK(loadout.ads_fraction == Approx(1.0f));
}

TEST_CASE("ads config rejects values that would make aiming worse", "[weapon][ads]") {
    // Above 1.0 means aiming widens the cone or the FOV, which is never the
    // intent and reads as a sign typo.
    CHECK_FALSE(game::parse_weapon_config("name=x\nads_fov_scale=1.4\n").has_value());
    CHECK_FALSE(game::parse_weapon_config("name=x\nads_spread_scale=2.0\n").has_value());
    CHECK_FALSE(game::parse_weapon_config("name=x\nads_fov_scale=0\n").has_value());
    CHECK_FALSE(game::parse_weapon_config("name=x\nads_seconds=-1\n").has_value());
    CHECK(game::parse_weapon_config("name=x\nads_fov_scale=0.5\nads_seconds=0\n").has_value());
}

}  // namespace
