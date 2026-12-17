#include "game/shared/series.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

namespace {
using game::CompetitionStateMsg;
using game::SeriesStage;
using game::Team;
}  // namespace

TEST_CASE("Ready-up requires a nonempty roster and every human slot", "[series]") {
    const auto first = game::ready_bit(0);
    const auto last = game::ready_bit(15);
    const auto humans = static_cast<std::uint16_t>(first | last);
    CHECK(first == 1);
    CHECK(last == 0x8000);
    CHECK(game::ready_bit(game::kNoPlayer) == 0);
    CHECK_FALSE(game::everyone_ready(0, humans));
    CHECK_FALSE(game::everyone_ready(humans, first));
    CHECK_FALSE(game::everyone_ready(humans, last));
    CHECK(game::everyone_ready(humans, humans));
    CHECK(game::everyone_ready(last, humans));
}

TEST_CASE("Teams alternate through the veto and cannot revive a ban or repeat a pick", "[series]") {
    CompetitionStateMsg state;
    state.maps = {"a", "b", "c", "d", "e", "f"};
    state.stage = SeriesStage::Ban;
    const auto choose = [&](Team team, std::uint8_t map) {
        return game::choose_series_map(state, 3, team, map);
    };
    const auto initial = state;
    CHECK_FALSE(choose(Team::B, 0));
    CHECK_FALSE(choose(Team::A, 6));
    CHECK_FALSE(choose(Team::A, 255));
    CHECK(state == initial);
    REQUIRE(choose(Team::A, 5));
    CHECK_FALSE(choose(Team::A, 4));
    CHECK_FALSE(choose(Team::B, 5));
    REQUIRE(choose(Team::B, 4));
    REQUIRE(choose(Team::A, 1));
    REQUIRE(state.stage == SeriesStage::Pick);
    CHECK(state.turn == Team::B);
    CHECK_FALSE(choose(Team::B, 1));
    REQUIRE(choose(Team::B, 2));
    CHECK_FALSE(choose(Team::A, 2));
    REQUIRE(choose(Team::A, 3));
    REQUIRE(choose(Team::B, 0));
    CHECK(state.picks == std::vector<std::uint8_t>{2, 3, 0});
    CHECK(state.stage == SeriesStage::Playing);
    CHECK_FALSE(choose(Team::A, 2));
}

TEST_CASE("A small rotation is exhausted on every pass through a best of five", "[series]") {
    CompetitionStateMsg state;
    state.stage = SeriesStage::Pick;
    state.maps = {"a", "b"};
    REQUIRE(game::choose_series_map(state, 5, Team::A, 0));
    CHECK_FALSE(game::choose_series_map(state, 5, Team::B, 0));
    REQUIRE(game::choose_series_map(state, 5, Team::B, 1));
    REQUIRE(game::choose_series_map(state, 5, Team::A, 1));
    CHECK_FALSE(game::choose_series_map(state, 5, Team::B, 1));
    REQUIRE(game::choose_series_map(state, 5, Team::B, 0));
    REQUIRE(game::choose_series_map(state, 5, Team::A, 1));
    CHECK(state.picks == std::vector<std::uint8_t>{0, 1, 1, 0, 1});
    CHECK(state.stage == SeriesStage::Playing);
}

TEST_CASE("Draws replay the same map and the first majority ends the series", "[series]") {
    for (const auto best_of : {1u, 3u, 5u}) {
        CompetitionStateMsg state;
        state.stage = SeriesStage::Playing;
        state.picks.resize(best_of);
        const auto target = best_of / 2 + 1;
        for (std::uint8_t index = 0; index < target; ++index) {
            state.index = game::next_series_index(state);
            CHECK(state.index == index);
            REQUIRE(state.stage == SeriesStage::Playing);
            game::score_series_map(state, game::kNoPlayer);
            CHECK(game::next_series_index(state) == index);
            game::score_series_map(state, 1);
            game::score_series_map(state, 0);  // the same map cannot score twice
            CHECK(state.index == index);
        }
        CHECK(state.score[0] == 0);
        CHECK(state.score[1] == target);
        CHECK(state.stage == SeriesStage::Finished);
    }
}

TEST_CASE("Teams have independent allowances and a queued pause blocks further requests",
          "[series]") {
    CompetitionStateMsg state;
    REQUIRE(game::spend_pause(state, Team::A));
    state.pause_team = 0;
    CHECK_FALSE(game::spend_pause(state, Team::B));
    state.pause_ticks = game::kPauseTicks;
    CHECK_FALSE(game::spend_pause(state, Team::A));
    state.pause_team = game::kNoPlayer;
    state.pause_ticks = 0;
    REQUIRE(game::spend_pause(state, Team::A));
    CHECK_FALSE(game::spend_pause(state, Team::A));
    REQUIRE(game::spend_pause(state, Team::B));
    REQUIRE(game::spend_pause(state, Team::B));
    CHECK_FALSE(game::spend_pause(state, Team::B));
}
