#include "game/shared/attachments.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string_view>

#include "game/shared/player_class.h"
#include "game/shared/player_movement.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/weapon.h"

namespace {
using Catch::Approx;
using game::Attachment;

game::Arsenal stock() {
    game::Arsenal arsenal;
    for (const auto* name : game::kWeaponNames) {
        game::WeaponConfig gun;
        gun.name = name;
        gun.melee = gun.name == "knife";
        gun.rocket = gun.name == "rocket";
        gun.spread_degrees = 2.0f;
        gun.ads_spread_scale = 0.3f;
        gun.falloff_start_meters = 30;
        gun.falloff_end_meters = 70;
        arsenal.weapons.push_back(gun);
    }
    return arsenal;
}

TEST_CASE("Stock builds preserve every slot and validate each socket", "[attachments][class]") {
    const auto base = stock();
    for (std::uint8_t slot = 0; slot < base.size(); ++slot) {
        const auto& original = base.at(slot);
        const auto copy = game::fitted_weapon(original, slot, {});
        CHECK(copy.magazine_size == original.magazine_size);
        CHECK(copy.range == original.range);
        CHECK(copy.spread_degrees == original.spread_degrees);
        CHECK(copy.ads_spread_scale == original.ads_spread_scale);
        CHECK(copy.reload_seconds == original.reload_seconds);
        CHECK(copy.ads_fov_scale == original.ads_fov_scale);
        CHECK(copy.ads_seconds == original.ads_seconds);
        CHECK(copy.recoil_scale == 1.0f);
        CHECK_FALSE(copy.suppressed);
        for (auto part : game::kAttachmentChoices) {
            if (part == Attachment::None)
                continue;
            const int fits = static_cast<int>(game::valid_attachments(slot, {part})) +
                             static_cast<int>(game::valid_attachments(slot, {.muzzle = part})) +
                             static_cast<int>(game::valid_attachments(slot, {.grip = part})) +
                             static_cast<int>(game::valid_attachments(slot, {.magazine = part}));
            CHECK(fits == static_cast<int>(game::attachment_allowed(slot, part)));
            if (original.rocket || original.melee)
                CHECK(fits == 0);
        }
    }
    const auto unknown = static_cast<Attachment>(255);
    CHECK_FALSE(game::valid_attachments(0, {unknown}));
    CHECK_FALSE(game::attachment_allowed(0, unknown));
    CHECK(game::attachment_name(unknown) == "Invalid");
    CHECK(game::fitted_weapon(base.at(0), 0, {unknown}).ads_seconds == base.at(0).ads_seconds);
    CHECK_FALSE(game::valid_attachments(255, {}));
    CHECK_FALSE(game::attachment_allowed(game::kPistolSlot, Attachment::Scope4x));
}

TEST_CASE("Parts trade aim speed, field of view, range and reload time for individual benefits",
          "[attachments][weapon]") {
    auto base = stock();
    auto& rifle = base.weapons[game::kRifleSlot];
    const auto dot = game::fitted_weapon(rifle, 0, {Attachment::RedDot});
    CHECK(dot.ads_fov_scale == 0.95f);
    CHECK(dot.ads_seconds == Approx(0.85f * rifle.ads_seconds));
    const auto medium = game::fitted_weapon(rifle, 0, {Attachment::Scope2x});
    CHECK(medium.ads_fov_scale == 0.5f);
    CHECK(medium.ads_seconds == Approx(1.2f * rifle.ads_seconds));
    const auto scope = game::fitted_weapon(rifle, 0, {Attachment::Scope4x});
    CHECK(scope.ads_fov_scale == 0.25f);
    CHECK(scope.ads_seconds == Approx(1.4f * rifle.ads_seconds));
    const auto quiet = game::fitted_weapon(rifle, 0, {.muzzle = Attachment::Suppressor});
    CHECK(quiet.suppressed);
    CHECK(quiet.range == Approx(80.0f));
    CHECK(quiet.falloff_start_meters == Approx(24.0f));
    CHECK(quiet.falloff_end_meters == Approx(56.0f));
    rifle.magazine_size = 35;
    game::PlayerClass choice;
    choice.primary_parts = {Attachment::Scope2x, Attachment::Compensator, Attachment::Foregrip,
                            Attachment::Extended};
    choice.secondary_parts.muzzle = Attachment::Suppressor;
    const auto fitted = game::effective_arsenal(base, choice);
    const auto& gun = fitted.at(0);
    CHECK(gun.magazine_size == 53);
    CHECK(gun.reload_seconds == Approx(rifle.reload_seconds * 1.25f));
    CHECK(gun.ads_seconds == Approx(rifle.ads_seconds * 1.2f * 1.1f));
    CHECK(gun.recoil_scale == Approx(0.75f * 0.85f));
    CHECK(game::effective_spread_degrees(gun, 0) == Approx(2.4f));
    CHECK(game::effective_spread_degrees(gun, 1) == Approx(0.6f));
    CHECK_FALSE(gun.suppressed);
    CHECK(fitted.at(choice.secondary).suppressed);
    CHECK_FALSE(base.at(choice.secondary).suppressed);
    CHECK(rifle.magazine_size == 35);
    CHECK(game::effective_arsenal(base, choice).at(0).magazine_size == 53);
    rifle.magazine_size = 250;
    CHECK(game::effective_arsenal(base, choice).at(0).magazine_size == 255);
}

TEST_CASE("An extended rifle with a grip stays in sync across delayed status updates and reloads",
          "[attachments][shot_prediction]") {
    const auto base = stock();
    game::PlayerClass choice;
    choice.primary_parts.grip = Attachment::Foregrip;
    choice.primary_parts.magazine = Attachment::Extended;
    const auto authority = game::effective_arsenal(base, choice);
    game::Loadout server, client;
    game::reset_loadout(server, authority);
    auto status = game::describe_loadout(server, authority, 0);
    status.active_class = choice;
    REQUIRE(status.magazine == 45);
    const auto predicted = game::effective_arsenal(base, status.active_class);
    game::WeaponInputHistory history;
    game::reconcile_loadout(client, predicted, status, history);
    int shots = 0;
    for (std::uint32_t tick = 1; tick <= 600; ++tick) {
        history.record({tick, 0, true});
        const auto a = game::update_loadout(server, authority, 0, true, false, game::kTickSeconds);
        const auto b = game::update_loadout(client, predicted, 0, true, false, game::kTickSeconds);
        REQUIRE(a.fired == b.fired);
        if (a.fired && ++shots == 1)
            CHECK(server.recoil.pitch == Approx(0.003f * 0.85f));
        if (tick % 12 == 0) {
            history.acknowledge(status.input_sequence);
            CHECK(game::reconcile_loadout(client, predicted, status, history) == 12);
            status = game::describe_loadout(server, authority, tick);
            status.active_class = choice;
        }
        REQUIRE(server.weapons[0].ammo == client.weapons[0].ammo);
        REQUIRE(server.recoil.yaw == client.recoil.yaw);
        REQUIRE(server.recoil.pitch == client.recoil.pitch);
    }
    CHECK(shots > 45);
}
}  // namespace
