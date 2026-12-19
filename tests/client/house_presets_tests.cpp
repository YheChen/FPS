#include "game/shared/house_presets.h"

#include <array>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/house_rules.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace {
using game::house_preset;
using game::HousePreset;
using game::MatchMode;

TEST_CASE("host and offline presets are recognizable, legal rule sets", "[house][client]") {
    using enum HousePreset;
    for (const auto choice : std::array{Standard, LowGravity, Hardcore, OneShot, Snipers}) {
        const auto rules = house_preset(choice);
        CHECK(game::valid_rules(rules, MatchMode::Tdm));
        CHECK(game::selected_preset(rules) == choice);
    }
    CHECK(house_preset(Standard) == game::HouseRules{});
    CHECK(house_preset(LowGravity).gravity_scale == 0.5f);
    CHECK(house_preset(Hardcore).hardcore);
    CHECK(house_preset(OneShot).health_scale == 0.1f);
    CHECK(house_preset(OneShot).damage_scale == 10.0f);
    auto rules = house_preset(Snipers);
    CHECK(rules.weapons == (1u << game::kSniperSlot));
    CHECK_FALSE(rules.grenades);
    CHECK_FALSE(rules.killstreaks);
    rules.speed_scale = 1.5f;
    CHECK(game::selected_preset(rules) == Custom);
}

TEST_CASE("switching mode drops incompatible overrides and keeps other house rules",
          "[house][client]") {
    auto rules = house_preset(HousePreset::Snipers);
    rules.time_limit = 420;
    rules.score_limit = 50;
    rules.speed_scale = 1.5f;
    rules.headshots_only = true;
    game::adapt_house_rules(rules, MatchMode::Search);
    CHECK(game::valid_rules(rules, MatchMode::Search));
    CHECK(rules.time_limit == game::HouseRules{}.time_limit);
    CHECK(rules.score_limit == 0);
    CHECK(rules.headshots_only);
    CHECK(rules.speed_scale == 1.5f);
    CHECK(rules.weapons == (1u << game::kSniperSlot));
    rules.score_limit = 5;
    game::adapt_house_rules(rules, MatchMode::Infected);
    CHECK(game::valid_rules(rules, MatchMode::Infected));
    CHECK(rules.score_limit == 0);
    CHECK(rules.headshots_only);
    CHECK(rules.weapons == game::HouseRules{}.weapons);
    CHECK(rules.speed_scale == 1.5f);
    auto zombies = rules;
    game::adapt_house_rules(zombies, MatchMode::Zombies);
    CHECK_FALSE(zombies.headshots_only);
    CHECK(zombies.speed_scale == 1.5f);
    CHECK(game::valid_rules(zombies, MatchMode::Zombies));
    game::adapt_house_rules(rules, MatchMode::GunGame);
    CHECK_FALSE(rules.headshots_only);
    CHECK(game::offer_headshots(MatchMode::Ffa, 1u << game::kKnifeSlot));
    CHECK_FALSE(game::offer_headshots(MatchMode::Ffa, 1u << game::kRocketSlot));
}

}  // namespace
