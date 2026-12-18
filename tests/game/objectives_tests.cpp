#include "game/shared/objectives.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/search.h"
#include "game/shared/weapon.h"
#include "tests/game/arena_markers.h"

TEST_CASE("Custom objective limits replace both the scoring cap and win condition",
          "[house][objectives]") {
    using enum game::MatchMode;
    CHECK(game::default_score_limit(Tdm) == 0);
    CHECK(game::default_score_limit(Ffa) == 0);
    CHECK(game::default_score_limit(Ctf) == 3);
    CHECK(game::default_score_limit(Domination) == 200);
    CHECK(game::default_score_limit(KillConfirmed) == 30);
    CHECK(game::default_score_limit(Hardpoint) == 150);
    CHECK(game::default_score_limit(Search) == 7);
    CHECK(game::default_score_limit(Duel) == 7);

    game::Objectives match;
    match.reset(Domination, test::arena01_markers().objectives, 201);
    match.scores[0] = 200;
    CHECK_FALSE(match.won());
    for (auto& point : match.state.points)
        point.owner = 0;
    for (int i = 0; i < 60; ++i)
        match.advance({});
    CHECK(match.scores[0] == 201);
    CHECK(match.won());

    match.reset(KillConfirmed, {}, 1);
    game::Contestants players{};
    players[0] = {game::Team::A, {0, 0, 0}, true};
    match.drop_tag(game::Team::B, players[0].position);
    match.drop_tag(game::Team::B, players[0].position);
    CHECK(match.advance(players).size() == 1);
    CHECK(match.scores[0] == 1);
    CHECK(match.won());
}

TEST_CASE("Custom Search halves change sides before paired overtime", "[house][search]") {
    game::RoundView round;
    game::start_round(round, 2, 3);
    CHECK(round.attackers == game::Team::A);
    game::start_round(round, 3, 3);
    CHECK(round.attackers == game::Team::B);
    game::start_round(round, 5, 3);
    CHECK(round.attackers == game::Team::B);
    game::start_round(round, 6, 3);
    CHECK(round.attackers == game::Team::A);
    CHECK(game::search_finished(3, 1, true, 3));
    CHECK_FALSE(game::search_finished(3, 2, true, 3));
    CHECK(game::search_finished(3, 2, false, 3));
    CHECK_FALSE(game::search_finished(3, 3, true, 3));
    CHECK(game::search_finished(4, 2, true, 3));
    CHECK(game::search_finished(1, 0, true, 1));
}

TEST_CASE("new match names and aliases select the advertised rules", "[objectives]") {
    using enum game::MatchMode;
    CHECK(game::match_mode_from_name("gungame") == GunGame);
    CHECK(game::match_mode_from_name("killconfirmed") == KillConfirmed);
    CHECK(game::match_mode_from_name("kc") == KillConfirmed);
    CHECK(game::match_mode_from_name("hardpoint") == Hardpoint);
    CHECK(game::match_mode_from_name("hp") == Hardpoint);
    CHECK_FALSE(game::match_mode_from_name("hill"));
    CHECK(game::free_for_all(GunGame));
    CHECK_FALSE(game::free_for_all(KillConfirmed));
    CHECK_FALSE(game::free_for_all(Hardpoint));
}

TEST_CASE("Gun Game equips every weapon once and only a final knife kill wins",
          "[objectives][gungame]") {
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons);
    game::Loadout loadout;
    loadout.quickdraw = true;
    std::uint8_t rung = 0;
    std::uint8_t victim = 3;
    std::uint8_t seen = 0;
    for (std::size_t i = 0; i < game::kGunLadder.size(); ++i) {
        CAPTURE(i);
        REQUIRE(rung == i);
        game::equip_rung(loadout, arsenal, rung);
        const auto slot = game::kGunLadder[i];
        REQUIRE(slot < game::kMaxWeapons);
        CHECK(loadout.slot == slot);
        CHECK(loadout.owned == (1u << slot));
        CHECK_FALSE(loadout.quickdraw);
        CHECK((seen & loadout.owned) == 0);
        seen |= loadout.owned;
        // A switch held through a promotion cannot take back the old gun.
        game::update_loadout(loadout, arsenal, game::kPistolSlot, false, false, 1.0f / 60);
        CHECK(loadout.slot == slot);
        if (i + 1 == game::kGunLadder.size())
            break;
        CHECK_FALSE(game::gun_game_kill(rung, victim, slot));
        CHECK(victim == 3);
    }
    REQUIRE(loadout.slot == game::kKnifeSlot);
    CHECK_FALSE(game::gun_game_kill(rung, victim, game::kRocketSlot));
    CHECK(victim == 3);
    CHECK(game::gun_game_kill(rung, victim, game::kKnifeSlot));
    CHECK(victim == 2);
    victim = 0;
    CHECK(game::gun_game_kill(rung, victim, game::kKnifeSlot));
    CHECK(victim == 0);
}

TEST_CASE("only a live collector scores in Kill Confirmed and a denial removes the tag",
          "[objectives][killconfirmed]") {
    game::Objectives match;
    match.reset(game::MatchMode::KillConfirmed, {});
    game::Contestants players{};
    match.drop_tag(game::Team::B, {5, 0, 0});
    players[0] = {game::Team::A, {5, 0, 0}, false};
    players[1] = {game::Team::A, {3, 0, 0}, true};
    CHECK(match.advance(players).empty());
    REQUIRE(match.state.tags.size() == 1);
    CHECK(match.scores[0] == 0);
    CHECK(match.scores[1] == 0);
    players[1].position.x = 4.0f;
    SECTION("confirm") {
        const auto events = match.advance(players);
        REQUIRE(events.size() == 1);
        CHECK(events[0].kind == game::ObjectiveKind::Confirmed);
        CHECK(events[0].player == 1);
        CHECK(events[0].index == 1);
        CHECK(events[0].team == game::Team::A);
        CHECK(match.scores[0] == 1);
    }
    SECTION("deny wins the slot-order tie") {
        players[1].team = game::Team::B;
        players[2] = {game::Team::A, {5, 0, 0}, true};
        const auto events = match.advance(players);
        REQUIRE(events.size() == 1);
        CHECK(events[0].kind == game::ObjectiveKind::Denied);
        CHECK(events[0].player == 1);
        CHECK(events[0].team == game::Team::B);
        CHECK(match.scores[0] == 0);
    }
    CHECK(match.state.tags.empty());
    CHECK(match.advance(players).empty());
    CHECK(match.scores[1] == 0);
}

TEST_CASE("tags expire after thirty seconds and the cap evicts the oldest first",
          "[objectives][killconfirmed]") {
    game::Objectives match;
    match.reset(game::MatchMode::KillConfirmed, {});
    for (std::size_t i = 0; i < game::kMaxTags; ++i)
        match.drop_tag(game::Team::B, {static_cast<float>(i), 0, 0});
    match.advance({});
    match.drop_tag(game::Team::A, {50, 0, 0});
    REQUIRE(match.state.tags.size() == game::kMaxTags);
    CHECK(match.state.tags.front().position.x == 1.0f);
    CHECK(match.state.tags.back().ticks == 1800);
    for (int tick = 0; tick < 1799; ++tick)
        match.advance({});
    REQUIRE(match.state.tags.size() == 1);
    CHECK(match.state.tags.front().team == game::Team::A);
    CHECK(match.state.tags.front().ticks == 1);
    match.advance({});
    CHECK(match.state.tags.empty());
    CHECK(match.scores[0] == 0);
    CHECK(match.scores[1] == 0);
}

TEST_CASE("the first team to confirm thirty wins even on simultaneous touches",
          "[objectives][killconfirmed]") {
    game::Objectives match;
    match.reset(game::MatchMode::KillConfirmed, {});
    game::Contestants players{};
    players[0] = {game::Team::A, {0, 0, 0}, true};
    players[1] = {game::Team::B, {5, 0, 0}, true};
    match.scores = {29, 29};
    CHECK_FALSE(match.won());
    match.drop_tag(game::Team::A, players[1].position);
    match.drop_tag(game::Team::B, players[0].position);
    CHECK(match.advance(players).size() == 1);
    CHECK(match.scores[0] == 29);
    CHECK(match.scores[1] == 30);
    CHECK(match.won());
}

TEST_CASE("Hardpoint warns for ten seconds and rotates every minute in marker order",
          "[objectives][hardpoint]") {
    game::Objectives match;
    match.reset(game::MatchMode::Hardpoint, test::arena01_markers().objectives);
    const auto& state = match.state;
    const auto& hills = match.layout.hills;
    REQUIRE(hills.size() == 3);
    for (std::size_t i = 0; i < hills.size(); ++i) {
        CAPTURE(i);
        const auto next = (i + 1) % hills.size();
        CHECK(state.hill.position == hills[i]);
        CHECK(state.hill_index == i);
        CHECK(state.hill_ticks == 3600);
        for (int tick = 0; tick < 2999; ++tick)
            match.advance({});
        CHECK(state.next_hill == glm::vec3(0.0f));
        match.advance({});
        CHECK(state.hill_ticks == 600);
        CHECK(state.next_hill == hills[next]);
        for (int tick = 0; tick < 599; ++tick)
            match.advance({});
        CHECK(state.hill.position == hills[i]);
        CHECK(state.hill_ticks == 1);
        const auto events = match.advance({});
        REQUIRE(events.size() == 1);
        CHECK(events[0].kind == game::ObjectiveKind::HillChanged);
        CHECK(events[0].index == next);
        CHECK(state.hill.position == hills[next]);
        CHECK(state.next_hill == glm::vec3(0.0f));
    }
    CHECK(state.hill_index == 0);
}

TEST_CASE("Hardpoint pays one point per team-second of exclusive control",
          "[objectives][hardpoint]") {
    game::Objectives match;
    match.reset(game::MatchMode::Hardpoint, test::arena01_markers().objectives);
    game::Contestants players{};
    const auto& hill = match.state.hill;
    players[0] = {game::Team::A, hill.position, true};
    players[1] = players[0];
    players[1].position.x += 3.0f;
    players[2] = {game::Team::B, hill.position, false};
    const auto advance = [&](int ticks) {
        for (int i = 0; i < ticks; ++i)
            match.advance(players);
    };
    advance(59);
    CHECK(hill.owner == 0);
    CHECK(match.scores[0] == 0);
    players[2].alive = true;
    advance(60);
    CHECK(hill.contested);
    CHECK(hill.owner == game::kNoPlayer);
    CHECK(match.scores[0] == 0);
    CHECK(match.scores[1] == 0);
    players[0].alive = false;
    players[1].position.x += 0.1f;
    advance(59);
    CHECK_FALSE(hill.contested);
    CHECK(hill.owner == 1);
    CHECK(match.scores[1] == 0);
    advance(1);
    CHECK(match.scores[1] == 1);
    players[2].alive = false;
    advance(60);
    CHECK(hill.owner == game::kNoPlayer);
    CHECK(match.scores[1] == 1);
    match.scores[0] = 149;
    CHECK_FALSE(match.won());
    players[0].alive = true;
    advance(1);
    CHECK(match.scores[0] == 150);
    CHECK(match.won());
}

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

TEST_CASE("Search overtime requires a lead after a full pair of rounds", "[search][competitive]") {
    CHECK(game::search_finished(7, 5, true));
    CHECK(game::search_finished(6, 7, false));
    CHECK_FALSE(game::search_finished(6, 6, true));
    CHECK_FALSE(game::search_finished(7, 6, true));
    CHECK_FALSE(game::search_finished(7, 7, true));
    CHECK_FALSE(game::search_finished(7, 8, true));
    CHECK(game::search_finished(7, 9, true));
    CHECK(game::search_finished(8, 6, true));
    game::RoundView round;
    for (std::uint8_t i = 13; i < 24; i += 2) {
        game::start_round(round, i);
        CHECK(round.attackers == game::Team::B);
        game::start_round(round, static_cast<std::uint8_t>(i + 1));
        CHECK(round.attackers == game::Team::A);
    }
}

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
