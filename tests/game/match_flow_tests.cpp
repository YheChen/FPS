#include "game/shared/match_flow.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>

#include "game/shared/protocol.h"

TEST_CASE("warmup waits for people then honors both deadlines", "[match]") {
    game::Warmup timer;
    for (int i = 0; i < 4000; ++i)
        REQUIRE_FALSE(timer.advance(false, false));
    CHECK(timer.seconds() == 0);
    REQUIRE_FALSE(timer.advance(false, true));
    CHECK(timer.seconds() == 60);
    for (int i = 0; i < 599; ++i)
        REQUIRE_FALSE(timer.advance(true, true));
    CHECK(timer.seconds() == 1);
    CHECK(timer.advance(true, true));
    timer = {};
    for (int i = 0; i < 3599; ++i)
        REQUIRE_FALSE(timer.advance(true, false));
    CHECK(timer.advance(true, true));
}

TEST_CASE("assists sum only damage inside the last five seconds", "[match]") {
    game::AssistTracker tracker;
    tracker.hit(0, 9.5f, 5);
    tracker.hit(0, 0.5f, 5);
    tracker.hit(0, 20, 300);
    CHECK_FALSE(tracker.earned(1, 300));
    CHECK(tracker.earned(0, 305));
    CHECK_FALSE(tracker.earned(0, 306));
    tracker.hit(0, 10, 306);
    CHECK(tracker.earned(0, 306));
    tracker.forget(0);
    CHECK_FALSE(tracker.earned(0, 306));
}

TEST_CASE("accolades break ties by id and ignore short accuracy samples", "[match]") {
    game::MatchSummaryMsg result;
    for (int id = 2; id >= 0; --id) {
        auto& row = result.rows.emplace_back();
        row.id = static_cast<std::uint8_t>(id);
        row.shots = 20u * row.id;
        row.hits = row.shots / 2;
        row.damage = 100;
        row.objectives = 3;
    }
    result.rows.back().shots = result.rows.back().hits = 19;
    game::award_accolades(result);
    CHECK(result.most_damage == 0);
    CHECK(result.best_accuracy == 1);
    CHECK(result.most_objectives == 0);
    result.rows.front().hits++;
    result.rows.front().damage++;
    result.rows.front().objectives++;
    game::award_accolades(result);
    CHECK(result.most_damage == 2);
    CHECK(result.best_accuracy == 2);
    CHECK(result.most_objectives == 2);
    result.rows.clear();
    game::award_accolades(result);
    CHECK(result.best_accuracy == game::kNoPlayer);
}

TEST_CASE("ballots keep next first and ties return to the rotation", "[match]") {
    CHECK(game::vote_options(0, 0, 0).empty());
    const auto order = game::vote_options(9, 8, 30);
    REQUIRE(order.size() == 9);
    CHECK(order == game::vote_options(9, 8, 30));
    CHECK(order.front() == 0);
    for (auto id : order) {
        CHECK(id < 9);
        CHECK(std::count(order.begin(), order.end(), id) == 1);
    }
    game::VoteTallyMsg tally;
    tally.choices.resize(3);
    CHECK(game::winning_option(tally) == 0);
    tally.choices[1].votes = 2;
    CHECK(game::winning_option(tally) == 1);
    tally.choices[2].votes = 2;
    CHECK(game::winning_option(tally) == 0);
    tally.choices[2].votes = 3;
    CHECK(game::winning_option(tally) == 2);
}
