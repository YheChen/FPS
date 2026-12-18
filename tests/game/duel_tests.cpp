#include <catch2/catch_test_macros.hpp>

#include "game/shared/duel.h"

namespace {

game::Contestants two_alive() {
    game::Contestants players{};
    players[0] = {game::Team::A, {0.0f, 0.0f, 0.0f}, true};
    players[1] = {game::Team::B, {8.0f, 0.0f, 0.0f}, true};
    return players;
}

void advance(game::RoundView& round, const game::Contestants& players, int ticks) {
    for (int i = 0; i < ticks; ++i)
        game::advance_duel(round, players);
}

}  // namespace

TEST_CASE("Duel rounds cycle every weapon from a pistol opener, never the launcher", "[duel]") {
    CHECK(game::duel_weapon(1) == game::kPistolSlot);
    CHECK(game::duel_weapon(2) == game::kRifleSlot);
    CHECK(game::duel_weapon(7) == game::kPistolSlot);
    CHECK(game::duel_weapon(0) == game::kPistolSlot);
    for (std::uint8_t round = 1; round < 40; ++round) {
        CHECK(game::duel_weapon(round) != game::kRocketSlot);
        CHECK(game::duel_weapon(round) != game::kKnifeSlot);
    }
    const auto owned = game::duel_owned(game::kSniperSlot);
    CHECK(game::owns_weapon(owned, game::kSniperSlot));
    CHECK(game::owns_weapon(owned, game::kKnifeSlot));
    CHECK(game::owns_weapon(owned, game::kPistolSlot));
    CHECK_FALSE(game::owns_weapon(owned, game::kRocketSlot));
}

TEST_CASE("A duel freeze waits for an opponent, then counts down into a live round", "[duel]") {
    game::RoundView round;
    game::start_duel_round(round, 1);
    REQUIRE(round.phase == game::RoundPhase::Buy);
    REQUIRE(round.ticks == game::kDuelFreezeTicks);

    auto alone = two_alive();
    alone[1].alive = false;
    advance(round, alone, 1000);
    CHECK(round.phase == game::RoundPhase::Buy);
    CHECK(round.ticks == game::kDuelFreezeTicks);

    advance(round, two_alive(), game::kDuelFreezeTicks - 1);
    CHECK(round.phase == game::RoundPhase::Buy);
    advance(round, two_alive(), 1);
    CHECK(round.phase == game::RoundPhase::Live);
    CHECK(round.ticks == game::kDuelRoundTicks);
}

TEST_CASE("The survivor wins a duel round; a trade or the clock scores nothing", "[duel]") {
    const auto live = [] {
        game::RoundView round;
        game::start_duel_round(round, 3);
        advance(round, two_alive(), game::kDuelFreezeTicks);
        REQUIRE(round.phase == game::RoundPhase::Live);
        return round;
    };

    SECTION("elimination") {
        auto round = live();
        auto players = two_alive();
        players[0].alive = false;
        game::advance_duel(round, players);
        CHECK(round.phase == game::RoundPhase::Result);
        CHECK(round.reason == game::RoundReason::Elimination);
        CHECK(round.winner == game::Team::B);
        CHECK(game::duel_scored(round));
        CHECK(round.ticks == game::kDuelResultTicks);
        advance(round, players, game::kDuelResultTicks);
        CHECK(round.ticks == 0);
        CHECK(round.phase == game::RoundPhase::Result);
    }
    SECTION("trade") {
        auto round = live();
        game::Contestants nobody{};
        game::advance_duel(round, nobody);
        CHECK(round.reason == game::RoundReason::Draw);
        CHECK_FALSE(game::duel_scored(round));
    }
    SECTION("timeout") {
        auto round = live();
        advance(round, two_alive(), game::kDuelRoundTicks - 1);
        CHECK(round.phase == game::RoundPhase::Live);
        game::advance_duel(round, two_alive());
        CHECK(round.reason == game::RoundReason::Timeout);
        CHECK_FALSE(game::duel_scored(round));
    }
}

TEST_CASE("First to seven takes the duel and round numbers never wrap to zero", "[duel]") {
    CHECK_FALSE(game::duel_finished(6, 6));
    CHECK(game::duel_finished(7, 0));
    CHECK(game::duel_finished(3, 7));
    CHECK(game::next_duel_round(1) == 2);
    CHECK(game::next_duel_round(254) == 254);
    CHECK(game::next_duel_round(255) == 254);
    game::RoundView round;
    game::start_duel_round(round, 0);
    CHECK(round.number == 1);
}
