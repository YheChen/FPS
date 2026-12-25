#include "game/client/combat_feedback.h"

#include <catch2/catch_test_macros.hpp>

#include "game/client/settings.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

TEST_CASE("A burst can show all three markers while sounding only the strongest hit",
          "[hud][feedback]") {
    game::HitPulses hits;
    hits.confirm(game::HitKind::Headshot);
    hits.confirm(game::HitKind::Kill);
    hits.confirm(game::HitKind::Body);
    CHECK(hits.update(0.6f) == game::HitKind::Kill);
    CHECK(hits.body() == 1.0f);
    CHECK(hits.head() == 1.0f);
    CHECK(hits.kill() == 1.0f);
    CHECK_FALSE(hits.update(0.2f));
    CHECK(hits.body() == 0.0f);
    CHECK(hits.head() > 0.0f);
    CHECK(hits.kill() > 0.0f);

    // Later body hits neither erase nor extend the previous high-value hit.
    hits.confirm(game::HitKind::Body);
    CHECK(hits.update(0.23f) == game::HitKind::Body);
    CHECK(hits.head() == 0.0f);
    CHECK(hits.kill() > 0.0f);
    CHECK(hits.kill() < 1.0f);
    CHECK_FALSE(hits.update(0.2f));
    CHECK(hits.body() == 0.0f);
    CHECK(hits.kill() == 0.0f);
}

TEST_CASE("A lethal headshot lights the chevron without a second sound", "[hud][feedback]") {
    game::HitPulses hits;
    hits.confirm(game::HitKind::Kill);
    CHECK(hits.update(0.01f) == game::HitKind::Kill);
    CHECK(hits.head() == 0.0f);
    hits.headshot();
    CHECK_FALSE(hits.update(0.01f));
    CHECK(hits.head() == 1.0f);
    CHECK(hits.kill() == 1.0f);
    CHECK(hits.body() == 0.0f);
    hits.confirm(game::HitKind::Body);
    hits.confirm(game::HitKind::Headshot);
    CHECK(hits.update(0.16f) == game::HitKind::Headshot);
}

TEST_CASE("Low-ammo prompts follow the remapped control and the equipped magazine",
          "[hud][feedback]") {
    const auto prefs = game::parse_settings("bind.reload=Mouse 4\npad.interact=D-pad Down\n");
    CHECK(game::reload_binding(prefs, false) == "Mouse 4");
    CHECK(game::reload_binding(prefs, true) == "D-pad Down");

    game::Loadout loadout;
    game::WeaponConfig gun;
    auto& state = loadout.weapons[0];
    gun.magazine_size = 30;
    state.ammo = 9;
    CHECK_FALSE(game::low_ammo(gun, loadout));
    gun.magazine_size = 45;
    CHECK(game::low_ammo(gun, loadout));
    state.reload_remaining_seconds = 1;
    CHECK_FALSE(game::low_ammo(gun, loadout));
    state.reload_remaining_seconds = 0;
    state.ammo = 0;
    loadout.chamber = true;
    CHECK_FALSE(game::low_ammo(gun, loadout));
    loadout.chamber = false;
    gun.melee = true;
    CHECK_FALSE(game::low_ammo(gun, loadout));
}
