#include "game/shared/player_class.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <initializer_list>

#include "game/shared/footsteps.h"
#include "game/shared/protocol.h"
#include "game/shared/streaks.h"
#include "game/shared/weapon.h"

namespace {

TEST_CASE("a class owns one primary, one secondary and the knife", "[class]") {
    for (const auto primary : {game::kRifleSlot, game::kSmgSlot, game::kShotgunSlot,
                               game::kSniperSlot, game::kLmgSlot}) {
        for (const auto secondary : {game::kPistolSlot, game::kRocketSlot}) {
            const game::PlayerClass choice{primary, secondary};
            REQUIRE(game::valid_class(choice));
            const auto owned = game::class_weapons(choice);
            CHECK(owned == ((1u << primary) | (1u << secondary) | (1u << game::kKnifeSlot)));
            CHECK(game::valid_class_mask(owned));
        }
    }
    // Exactly ten masks cover the five-by-two choices, with no other bits.
    int valid_masks = 0;
    for (int mask = 0; mask < 256; ++mask)
        valid_masks += game::valid_class_mask(static_cast<std::uint8_t>(mask)) ? 1 : 0;
    CHECK(valid_masks == 10);
}

TEST_CASE("a class rejects swapped slots, a second frag and unknown choices", "[class]") {
    for (const auto slot : {game::kKnifeSlot, game::kPistolSlot, game::kRocketSlot, std::uint8_t{8},
                            std::uint8_t{255}}) {
        const game::PlayerClass choice{slot, game::kPistolSlot};
        CHECK_FALSE(game::valid_class(choice));
        CHECK(game::class_weapons(choice) == 0);
    }
    for (const auto slot : {game::kRifleSlot, game::kSmgSlot, game::kShotgunSlot, game::kSniperSlot,
                            game::kLmgSlot, game::kKnifeSlot, std::uint8_t{8}, std::uint8_t{255}}) {
        CHECK_FALSE(game::valid_class({game::kRifleSlot, slot}));
    }
    game::PlayerClass choice;
    choice.tactical = game::GrenadeKind::Frag;
    CHECK_FALSE(game::valid_class(choice));
    choice.tactical = static_cast<game::GrenadeKind>(3);
    CHECK_FALSE(game::valid_class(choice));
    choice.tactical = game::GrenadeKind::Flash;
    CHECK(game::valid_class(choice));
    choice.perk = game::Perk::None;
    CHECK_FALSE(game::valid_class(choice));
    choice.perk = static_cast<game::Perk>(255);
    CHECK_FALSE(game::valid_class(choice));
}

TEST_CASE("player and bot presets are playable and bot choices repeat by id", "[class][bot]") {
    for (const auto& choice : game::kDefaultClasses)
        REQUIRE(game::valid_class(choice));
    bool varied = false;
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        const auto choice = game::bot_class(id);
        REQUIRE(game::valid_class(choice));
        CHECK(game::bot_class(id) == choice);
        varied = varied || choice != game::bot_class(0);
    }
    CHECK(varied);
}

TEST_CASE("Quickdraw speeds up switching and sights by thirty percent", "[class][weapon]") {
    game::Arsenal arsenal;
    arsenal.weapons.resize(2);
    auto& weapon = arsenal.weapons[1];
    weapon.ads_fov_scale = 0.6f;
    weapon.switch_seconds = 0.52f;
    weapon.ads_seconds = 0.26f;
    game::Loadout fast;
    fast.quickdraw = true;
    game::reset_loadout(fast, arsenal);
    game::Loadout regular;
    game::reset_loadout(regular, arsenal);
    const auto raise = [&](game::Loadout& loadout) {
        return game::update_loadout(loadout, arsenal, 1, false, false, 0.1f, true);
    };
    REQUIRE(raise(regular).switched);
    REQUIRE(raise(fast).switched);
    CHECK(regular.switch_remaining_seconds == Catch::Approx(0.42f));
    CHECK(fast.switch_remaining_seconds == Catch::Approx(0.3f));
    CHECK(fast.ads_fraction == Catch::Approx(0.5f));
    CHECK(fast.ads_fraction == Catch::Approx(1.3f * regular.ads_fraction));
    raise(fast);
    CHECK(fast.ads_fraction == Catch::Approx(1.0f));
}

TEST_CASE("Light step limits moving boots to four metres", "[class][footsteps]") {
    CHECK(game::footstep_hearing_range(0.0f, false, true) == 0.0f);
    CHECK(game::footstep_hearing_range(2.7f, true, true) == 4.0f);
    CHECK(game::footstep_hearing_range(9.3f, false, true) == 4.0f);
    CHECK(game::footstep_hearing_range(9.3f, false, false) > 4.0f);
}

TEST_CASE("only Flak jacket halves blast damage", "[class]") {
    for (const auto perk : {game::Perk::Quickdraw, game::Perk::Hardline, game::Perk::LightStep})
        CHECK(game::blast_damage(41.5f, perk) == 41.5f);
    CHECK(game::blast_damage(41.5f, game::Perk::FlakJacket) == 20.75f);
}

TEST_CASE("Hardline earns each reward once, one kill early", "[class][streaks]") {
    using game::Reward;
    const std::array expected{Reward::None, Reward::Uav,    Reward::None, Reward::Airstrike,
                              Reward::None, Reward::Sentry, Reward::None};
    game::StreakState streak;
    std::uint8_t kills = 0;
    for (const auto reward : expected) {
        game::earn_kill(streak, true);
        ++kills;
        CHECK(streak.kills == kills);
        CHECK(game::next_reward(streak) == reward);
        game::consume_reward(streak, reward);
    }
}

}  // namespace
