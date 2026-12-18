#include "game/shared/objectives.h"

#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/search.h"
#include "tests/game/arena_markers.h"

TEST_CASE("both flags away blocks scoring until a friendly touch", "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, test::arena01_markers().objectives);
    game::Contestants players{};
    const auto& bases = game.layout.bases;
    players[0] = {game::Team::A, bases[1], true};
    players[1] = {game::Team::B, bases[0], true};
    REQUIRE(game.advance(players).size() == 2);
    players[0].position = bases[0];
    REQUIRE(game.advance(players).empty());
    CHECK(game.scores[0] == 0);
    players[1].position = {0, 0, 0};
    players[1].alive = false;
    const auto drop = game.advance(players);
    REQUIRE(drop.size() == 1);
    CHECK(drop.front().kind == game::ObjectiveKind::Dropped);
    players[2] = {game::Team::A, players[1].position, true};
    const auto events = game.advance(players);
    REQUIRE(events.size() == 2);
    CHECK(events[0].kind == game::ObjectiveKind::Returned);
    CHECK(events[1].kind == game::ObjectiveKind::Captured);
    CHECK(game.scores[0] == 1);
    CHECK(game.state.flags[1].position == bases[1]);
}

TEST_CASE("a dropped flag can be stolen again and returns after exactly twenty seconds",
          "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, test::arena02_markers().objectives);
    game::Contestants players{};
    players[1] = {game::Team::A, game.layout.bases[1], true};
    game.advance(players);
    players[1].position = {0, 0, 0};
    players[1].alive = false;
    game.advance(players);
    players[2] = {game::Team::A, players[1].position, true};
    game.advance(players);
    REQUIRE(game.state.flags[1].carrier == 2);
    players[2].alive = false;
    game.advance(players);
    for (int i = 0; i < 1199; ++i)
        game.advance(players);
    REQUIRE(game.state.flags[1].return_ticks == 1);
    const auto events = game.advance(players);
    REQUIRE(events.size() == 1);
    CHECK(events.front().player == game::kNoPlayer);
    CHECK(events.front().kind == game::ObjectiveKind::Returned);
    CHECK(game.state.flags[1].position == game.layout.bases[1]);
}

TEST_CASE("a dropped flag returns immediately below the map's kill height", "[objectives]") {
    auto layout = test::arena01_markers().objectives;
    layout.kill_height = -4.0f;
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, layout);
    game::Contestants players{};
    players[0] = {game::Team::A, layout.bases[1], true};
    game.advance(players);
    SECTION("at the limit") {
        REQUIRE(game.drop(0, {0, -4, 0}));
        CHECK(game.advance({}).empty());
        CHECK(game.state.flags[1].status == game::FlagStatus::Dropped);
    }
    SECTION("below the limit") {
        REQUIRE(game.drop(0, {0, -5, 0}));
        const auto events = game.advance({});
        REQUIRE(events.size() == 1);
        CHECK(events.front().kind == game::ObjectiveKind::Returned);
        CHECK(events.front().player == game::kNoPlayer);
        CHECK(game.state.flags[1].status == game::FlagStatus::Home);
        CHECK(game.state.flags[1].position == layout.bases[1]);
    }
}

TEST_CASE("third capture ends CTF", "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, test::arena02_markers().objectives);
    game::Contestants players{};
    for (int i = 0; i < 3; ++i) {
        REQUIRE_FALSE(game.won());
        players[0] = {game::Team::B, game.layout.bases[0], true};
        game.advance(players);
        players[0].position = game.layout.bases[1];
        game.advance(players);
    }
    CHECK(game.won());
    CHECK(game.scores[1] == 3);
}

TEST_CASE("Domination counts attackers, freezes contested progress and pays per second held",
          "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Domination, test::arena01_markers().objectives);
    game::Contestants players{};
    const auto& point = game.state.points[0];
    players[0] = {game::Team::A, point.position, true};
    for (int i = 0; i < 60; ++i)
        game.advance(players);
    REQUIRE(point.progress == 60);
    players[1] = {game::Team::B, point.position, true};
    game.advance(players);
    REQUIRE(point.contested);
    REQUIRE(point.progress == 60);
    players[1].team = game::Team::A;
    for (int i = 0; i < 59; ++i)
        game.advance(players);
    REQUIRE(point.progress == 178);
    const auto events = game.advance(players);
    REQUIRE(events.size() == 1);
    CHECK(events.front().kind == game::ObjectiveKind::PointCaptured);
    REQUIRE(point.owner == 0);
    for (int i = 0; i < 59; ++i)
        game.advance(players);
    REQUIRE(game.scores[0] == 0);
    game.advance(players);
    CHECK(game.scores[0] == 1);
}

namespace {

struct SearchRound {
    game::Sites sites = test::arena01_markers().sites;
    game::RoundView round;
    game::Contestants players{};
    std::array<game::Interaction, game::kMaxPlayers> inputs{};

    SearchRound() {
        game::start_round(round, 1);
        players[0] = {game::Team::A, sites[1], true};
        players[1] = {game::Team::B, sites[0], true};
    }
    void tick(int count = 1) {
        for (int i = 0; i < count; ++i) {
            game::advance_round(round, sites, players, inputs);
        }
    }
    void plant() {
        tick(600);
        inputs[0].use = true;
        tick(180);
        REQUIRE(round.phase == game::RoundPhase::Planted);
    }
};

TEST_CASE("Search waits for two sides then freezes for ten seconds and swaps after six rounds",
          "[search]") {
    SearchRound s;
    s.players[1].alive = false;
    s.tick(610);
    CHECK(s.round.phase == game::RoundPhase::Buy);
    CHECK(s.round.ticks == 600);
    s.players[1].alive = true;
    s.tick(599);
    CHECK(s.round.ticks == 1);
    s.tick();
    CHECK(s.round.phase == game::RoundPhase::Live);
    CHECK(s.round.ticks == 6900);
    CHECK(s.round.carrier == 0);
    for (std::uint8_t round = 1; round <= 13; ++round) {
        game::start_round(s.round, round);
        CHECK(s.round.phase == game::RoundPhase::Buy);
        CHECK(s.round.number == round);
        CHECK(s.round.attackers == (round <= 6 ? game::Team::A : game::Team::B));
        s.tick();
        CHECK(s.round.carrier == (round <= 6 ? 0 : 1));
    }
}

TEST_CASE("planting needs an uninterrupted three seconds at either bomb site", "[search]") {
    SearchRound s;
    s.tick(600);
    s.inputs[0].use = true;
    s.players[0].position = {0, 0, 0};
    s.tick(180);
    REQUIRE(s.round.progress == 0);
    s.players[0].position = s.sites[0];
    s.tick(179);
    REQUIRE(s.round.progress == 179);
    s.inputs[0].damaged = true;
    s.tick();
    REQUIRE(s.round.progress == 0);
    s.inputs[0].damaged = false;
    s.tick(179);
    CHECK(s.round.phase == game::RoundPhase::Live);
    s.tick();
    CHECK(s.round.phase == game::RoundPhase::Planted);
    CHECK(s.round.actor == 0);
    CHECK(s.round.carrier == game::kNoPlayer);
    CHECK(s.round.ticks == 2400);
    CHECK(s.round.site == 0);
    CHECK(s.round.progress == 0);
    s.tick();
    CHECK(s.round.actor == game::kNoPlayer);
}

TEST_CASE("a dropped bomb can only be reclaimed by a live attacker", "[search]") {
    SearchRound s;
    s.players[2] = {game::Team::A, s.sites[0], true};
    s.tick(600);
    s.inputs[0].use = true;
    s.tick(100);
    s.players[0].alive = false;
    s.players[1].position = s.sites[1];
    s.tick();
    REQUIRE(s.round.phase == game::RoundPhase::Live);
    CHECK(s.round.carrier == game::kNoPlayer);
    CHECK(s.round.progress == 0);
    CHECK(s.round.bomb == s.sites[1]);
    s.players[2].position = s.sites[1];
    s.inputs[2].use = true;
    s.tick();
    CHECK(s.round.carrier == 2);
    CHECK(s.round.progress == 1);
}

TEST_CASE("defusing takes seven seconds and progress belongs to a single stationary defender",
          "[search]") {
    SearchRound s;
    s.plant();
    CHECK(s.round.site == 1);
    s.players[1].position = s.round.bomb;
    s.inputs[1].use = true;
    s.tick(419);
    REQUIRE(s.round.progress == 419);
    SECTION("stepping interrupts") {
        s.inputs[1].moved = true;
    }
    SECTION("a hit interrupts") {
        s.inputs[1].damaged = true;
    }
    SECTION("releasing use interrupts") {
        s.inputs[1].use = false;
    }
    SECTION("leaving range interrupts") {
        s.players[1].position.x += 2.1f;
    }
    SECTION("a new defender starts over") {
        s.inputs[1].use = false;
        s.players[2] = {game::Team::B, s.round.bomb, true};
        s.inputs[2].use = true;
        s.tick();
        CHECK(s.round.actor == 2);
        CHECK(s.round.progress == 1);
        s.inputs[1].use = true;
        s.tick();
        CHECK(s.round.actor == 2);
        CHECK(s.round.progress == 2);
        return;
    }
    s.tick();
    REQUIRE(s.round.phase == game::RoundPhase::Planted);
    CHECK(s.round.progress == 0);
    s.players[1].position = s.round.bomb;
    s.inputs[1] = {true, false, false};
    s.tick(420);
    CHECK(s.round.phase == game::RoundPhase::Result);
    CHECK(s.round.actor == 1);
    CHECK(s.round.progress == 0);
    CHECK(s.round.winner == game::Team::B);
    CHECK(s.round.reason == game::RoundReason::Defused);
    s.tick();
    CHECK(s.round.actor == game::kNoPlayer);
    CHECK(s.round.ticks == 179);
    s.tick(180);
    CHECK(s.round.ticks == 0);
}

TEST_CASE("a planted fuse survives attacker elimination and expires at forty seconds", "[search]") {
    SearchRound s;
    s.plant();
    s.players[0].alive = false;
    s.tick(2399);
    REQUIRE(s.round.phase == game::RoundPhase::Planted);
    CHECK(s.round.ticks == 1);
    s.tick();
    CHECK(s.round.phase == game::RoundPhase::Result);
    CHECK(s.round.reason == game::RoundReason::Detonated);
    CHECK(s.round.winner == game::Team::A);
}

TEST_CASE("Search resolves pre-plant timeout and elimination for either side", "[search]") {
    SearchRound s;
    s.tick(600);
    SECTION("time runs out") {
        s.tick(6899);
        CHECK(s.round.ticks == 1);
        s.tick();
        CHECK(s.round.reason == game::RoundReason::Timeout);
        CHECK(s.round.winner == game::Team::B);
    }
    SECTION("attackers eliminated") {
        s.players[0].alive = false;
        s.tick();
        CHECK(s.round.reason == game::RoundReason::Elimination);
        CHECK(s.round.winner == game::Team::B);
    }
    SECTION("defenders eliminated") {
        s.players[1].alive = false;
        s.tick();
        CHECK(s.round.reason == game::RoundReason::Elimination);
        CHECK(s.round.winner == game::Team::A);
    }
    CHECK(s.round.phase == game::RoundPhase::Result);
}

TEST_CASE("purchases charge once, respect caps and cannot create a missing weapon", "[search]") {
    game::Wallet wallet;
    game::Health health;
    std::uint8_t grenades = 0;
    const game::Arsenal arsenal{{game::WeaponConfig{}}};
    const auto buy = [&](game::BuyItem item) {
        return game::buy(wallet, item, health, grenades, arsenal);
    };
    CHECK_FALSE(buy(game::BuyItem::None));
    CHECK_FALSE(buy(game::BuyItem::Smg));
    REQUIRE(buy(game::BuyItem::Rifle));
    CHECK(wallet.owned == 17);
    CHECK(wallet.money == 800);
    game::pay(wallet, 3000);
    CHECK_FALSE(buy(game::BuyItem::Rifle));
    CHECK(wallet.money == 3800);
    CHECK(buy(game::BuyItem::Armor));
    CHECK(health.armor == game::kMaxArmor);
    CHECK_FALSE(buy(game::BuyItem::Armor));
    CHECK(buy(game::BuyItem::Grenade));
    CHECK(grenades == 1);
    CHECK_FALSE(buy(game::BuyItem::Grenade));
    CHECK(wallet.money == 2850);
    wallet.money = 100;
    grenades = 0;
    CHECK_FALSE(buy(game::BuyItem::Grenade));
    CHECK(wallet.money == 100);
    CHECK(grenades == 0);
}

TEST_CASE("Search sells the pistol and LMG but never the launcher", "[search][weapon]") {
    game::Wallet wallet;
    game::Health health;
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons);
    arsenal.weapons[game::kKnifeSlot].melee = true;
    arsenal.weapons[game::kRocketSlot].rocket = true;
    std::uint8_t grenades = 0;
    const auto buy = [&](game::BuyItem item) {
        return game::buy(wallet, item, health, grenades, arsenal);
    };
    CHECK(wallet.owned == (1u << 4));
    CHECK(game::price(game::BuyItem::Pistol) == 200);
    CHECK(game::price(game::BuyItem::Lmg) == 2800);
    CHECK(game::price(game::BuyItem::Lmg) > game::price(game::BuyItem::Rifle));
    SECTION("exact balance buys both and repeat purchases cost nothing") {
        REQUIRE(buy(game::BuyItem::Pistol));
        CHECK(wallet.owned == ((1u << 4) | (1u << 5)));
        CHECK_FALSE(buy(game::BuyItem::Pistol));
        CHECK(wallet.money == 2800);
        REQUIRE(buy(game::BuyItem::Lmg));
        CHECK(wallet.owned == ((1u << 4) | (1u << 5) | (1u << 6)));
        CHECK(wallet.money == 0);
    }
    SECTION("no purchase byte grants slot seven") {
        for (int code = 0; code <= 255; ++code) {
            wallet.money = 16000;
            buy(static_cast<game::BuyItem>(code));
            CHECK((wallet.owned & (1u << game::kRocketSlot)) == 0);
        }
    }
    SECTION("a custom arsenal cannot sneak a launcher into a buyable slot") {
        arsenal.weapons[game::kPistolSlot].rocket = true;
        CHECK_FALSE(buy(game::BuyItem::Pistol));
        CHECK(wallet.money == 3000);
        CHECK(wallet.owned == (1u << 4));
    }
}

TEST_CASE("round loss bonuses accumulate to a cap and reset after a win", "[search]") {
    game::Wallet wallet;
    for (int reward : {1400, 1900, 2400, 2900, 3400, 3400}) {
        wallet.money = 0;
        game::pay_round(wallet, false);
        CHECK(wallet.money == reward);
    }
    game::pay_round(wallet, true);
    CHECK(wallet.money == 6400);
    CHECK(wallet.losses == 0);
    game::pay_round(wallet, false);
    CHECK(wallet.money == 7800);
    game::pay(wallet, 20000);
    CHECK(wallet.money == 16000);
    game::pay(wallet, -20000);
    CHECK(wallet.money == 0);
}

}  // namespace

TEST_CASE("Search limits the tactical slot independently of frag grenades", "[search][tactical]") {
    game::Wallet wallet;
    game::Health health;
    std::uint8_t frags = 1;
    const game::Arsenal arsenal{};
    const auto buy = [&](game::BuyItem item) {
        return game::buy(wallet, item, health, frags, arsenal);
    };
    wallet.money = 199;
    CHECK_FALSE(buy(game::BuyItem::Flash));
    CHECK(wallet.money == 199);
    wallet.money = 299;
    CHECK_FALSE(buy(game::BuyItem::Smoke));
    CHECK(wallet.money == 299);
    wallet.money = 1000;
    SECTION("smoke") {
        REQUIRE(buy(game::BuyItem::Smoke));
        CHECK(wallet.tactical == game::GrenadeKind::Smoke);
        CHECK_FALSE(buy(game::BuyItem::Flash));
        CHECK(wallet.money == 700);
    }
    SECTION("flash") {
        REQUIRE(buy(game::BuyItem::Flash));
        CHECK(wallet.tactical == game::GrenadeKind::Flash);
        CHECK_FALSE(buy(game::BuyItem::Smoke));
        CHECK(wallet.money == 800);
    }
    CHECK(frags == 1);
}
