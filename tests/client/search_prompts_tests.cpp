#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "game/client/search_prompts.h"
#include "game/client/weapon_controls.h"
#include "game/shared/health.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/search.h"
#include "game/shared/weapon.h"

namespace game {

TEST_CASE("A carrier at overlapping sites sees the server's first plant target", "[search][hud]") {
    const Sites sites{glm::vec3{3, 0, 0}, glm::vec3{1, 0, 0}};
    RoundView round;
    round.phase = RoundPhase::Live;
    round.carrier = 0;
    Contestants players{};
    players[0] = {Team::A, {}, true};
    players[1] = {Team::B, {}, true};
    std::array<Interaction, kMaxPlayers> inputs{};
    inputs[0].use = true;
    const auto prompt = [&](bool held, bool moving) {
        return search_ui::bomb_hold(round, sites, Team::A, 0, players[0].position, "F", held,
                                    moving);
    };

    for (int i = 0; i < kPlantTicks / 2; ++i)
        advance_round(round, sites, players, inputs);
    const auto planting = prompt(true, false);
    REQUIRE(planting);
    CHECK(planting->point == sites[0]);
    CHECK(planting->message == "Hold [F] to plant at A / 3s");
    CHECK(planting->progress == 0.5f);
    CHECK(prompt(false, false)->progress == 0.0f);
    CHECK(prompt(true, true)->unavailable);
    CHECK(prompt(true, true)->progress < 0.0f);
    CHECK_FALSE(search_ui::bomb_hold(round, sites, Team::A, 2, {}, "F", true, false));

    inputs[0].damaged = true;
    advance_round(round, sites, players, inputs);
    CHECK(prompt(true, false)->progress == 0.0f);
    inputs[0].damaged = false;
    for (int i = 0; i < kPlantTicks; ++i)
        advance_round(round, sites, players, inputs);
    CHECK(round.site == 0);
    CHECK_FALSE(prompt(true, false));
}

TEST_CASE("Nearby defenders cannot borrow a defuse meter", "[search][hud]") {
    RoundView round;
    round.phase = RoundPhase::Planted;
    round.site = 1;
    round.actor = 0;  // The planter still appears in the transition snapshot.
    Contestants players{};
    players[1] = {Team::B, {2, 0, 0}, true};
    players[2] = {Team::B, {}, true};
    std::array<Interaction, kMaxPlayers> inputs{};
    inputs[2].use = true;
    const auto prompt = [&](std::uint8_t id) {
        return search_ui::bomb_hold(round, {}, Team::B, id, players[id].position, "X", true, false);
    };
    REQUIRE(prompt(1));
    CHECK_FALSE(prompt(1)->unavailable);
    CHECK(prompt(1)->message == "Hold [X] to defuse at B / 7s");
    for (int i = 0; i < kDefuseTicks / 2; ++i)
        advance_round(round, {}, players, inputs);
    CHECK(prompt(2)->progress == 0.5f);
    inputs[1].use = true;
    advance_round(round, {}, players, inputs);
    CHECK(round.actor == 2);
    CHECK(prompt(1)->unavailable);
    CHECK(prompt(1)->progress < 0.0f);
    players[2].position = {2.01f, 0, 0};
    CHECK_FALSE(prompt(2));
    advance_round(round, {}, players, inputs);
    CHECK(round.actor == 1);
    CHECK(round.progress == 1);
    CHECK_FALSE(prompt(1)->unavailable);
}

TEST_CASE("Bomb recovery is automatic and visible only to attackers", "[search][hud]") {
    RoundView round;
    round.phase = RoundPhase::Live;
    Contestants players{};
    players[0] = {Team::A, {1.25f, 0, 0}, true};
    players[1] = {Team::B, {}, true};
    CHECK_FALSE(search_ui::bomb_pickup(round, Team::B, {}));
    CHECK_FALSE(search_ui::bomb_pickup(round, Team::A, {5, 0, 0}));
    const auto pickup = search_ui::bomb_pickup(round, Team::A, players[0].position);
    REQUIRE(pickup);
    CHECK(pickup->progress < 0.0f);
    CHECK_FALSE(search_ui::bomb_hold(round, {}, Team::A, 0, {}, "E", false, false));
    advance_round(round, {}, players, {});
    CHECK(round.carrier == 0);
    CHECK_FALSE(search_ui::bomb_pickup(round, Team::A, {}));
}

TEST_CASE("The round shop names the stowed gun and explains rejected purchases", "[shop][hud]") {
    HouseRules rules;
    Wallet wallet;
    Health health;
    std::uint8_t grenades = 0;
    Arsenal arsenal;
    arsenal.weapons.resize(kMaxWeapons);
    const auto offer = [&](const ShopOption& option) {
        return search_ui::shop_offer(option, rules, wallet, static_cast<std::uint8_t>(health.armor),
                                     grenades, kKnifeSlot);
    };
    CHECK(offer(kShopOptions[0]).label == "Rifle / Stow Knife");
    CHECK(offer(kShopOptions[3]).status == "$3600 / $600 short");
    health.armor = 40;
    CHECK(offer(kShopOptions[4]).label == "Refill armor");
    for (const auto& option : kShopOptions) {
        wallet.money = static_cast<std::uint16_t>(price(option.item));
        const auto before = offer(option);
        const bool accepted = buy(wallet, option.item, health, grenades, arsenal);
        CHECK(accepted == before.available);
        wallet.money = 5000;
        CHECK_FALSE(offer(option).available);
    }
    CHECK(offer(kShopOptions[0]).status == "Owned");
    CHECK(offer(kShopOptions[8]).status == "Smoke equipped");
    rules.weapons = 0;
    rules.grenades = false;
    CHECK(offer(kShopOptions[0]).status == "Disabled");
    CHECK(offer(kShopOptions[9]).status == "Disabled");
}
}  // namespace game
