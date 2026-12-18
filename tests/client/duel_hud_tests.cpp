#include <catch2/catch_test_macros.hpp>

#include "game/client/duel_hud.h"
#include "game/client/mode_display.h"
#include "game/shared/house_presets.h"

using game::RoundPhase;
using game::RoundReason;
using game::Team;

TEST_CASE("The duel HUD names the round's weapon and the target", "[duel][hud]") {
    game::RoundView round;
    game::start_duel_round(round, 2);
    CHECK(game::duel_ui::weapon_round(1) == "PISTOL ROUND");
    CHECK(game::duel_ui::round_line(round) == "ROUND 2   /   RIFLE ROUND   /   FIRST TO 7");
    auto rules = game::house_preset(game::HousePreset::Snipers);
    rules.score_limit = 3;
    CHECK(game::duel_ui::round_line(round, rules) == "ROUND 2   /   SNIPER ROUND   /   FIRST TO 3");
    CHECK(game::duel_ui::banner(round, Team::A, true, rules).title == "SNIPER ROUND");
    CHECK(game::mode_display(game::MatchMode::Duel).menu == "1v1 Duel");
}

TEST_CASE("The duel banner covers waiting, the countdown and each result", "[duel][hud]") {
    game::RoundView round;
    game::start_duel_round(round, 1);
    CHECK(game::duel_ui::banner(round, Team::A, false).title == "WAITING FOR OPPONENT");
    const auto countdown = game::duel_ui::banner(round, Team::A, true);
    CHECK(countdown.title == "PISTOL ROUND");
    CHECK(countdown.detail == "3");

    round.phase = RoundPhase::Live;
    CHECK(game::duel_ui::banner(round, Team::A, true).title.empty());

    round.phase = RoundPhase::Result;
    round.reason = RoundReason::Elimination;
    round.winner = Team::B;
    const auto lost = game::duel_ui::banner(round, Team::A, true);
    CHECK(lost.title == "ROUND LOST");
    CHECK_FALSE(lost.good);
    CHECK(lost.detail == "NEXT: RIFLE ROUND");
    CHECK(game::duel_ui::banner(round, Team::B, true).title == "ROUND WON");

    round.reason = RoundReason::Timeout;
    CHECK(game::duel_ui::banner(round, Team::A, true).detail == "TIME RAN OUT");
    round.reason = RoundReason::Draw;
    CHECK(game::duel_ui::banner(round, Team::A, true).title == "DRAW");
}
