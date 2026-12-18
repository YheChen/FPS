#include "game/client/challenge_feed.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>

#include "game/shared/challenges.h"
#include "game/shared/protocol.h"

namespace {

TEST_CASE("loading an existing profile keeps its titles without replaying notices",
          "[challenges][client]") {
    game::ChallengeFeed feed;
    CHECK_FALSE(feed.progress());
    game::ChallengeProgress state;
    state.day = 20'804;
    for (std::size_t i = 0; i < game::kAchievementCount; ++i) {
        state.achievements[i] = game::achievement_definition(i).goal;
        state.earned[i] = state.day;
    }
    feed.receive({state, 0});
    REQUIRE(feed.progress() == state);
    CHECK(game::badge_name(game::challenge_badge(*feed.progress())) == "LEGEND");
    CHECK_FALSE(feed.show(0));
}

TEST_CASE("bundled rewards keep their titles through a rotation and all get screen time",
          "[challenges][client]") {
    game::ChallengeFeed feed;
    game::ChallengeProgress state;
    state.day = 20'804;
    feed.receive({state, 0});
    const auto& daily = game::challenge_definition(state.day, 0);
    const auto& weekly = game::challenge_definition(state.day, game::kDailyCount);
    const auto last = game::kAchievementCount - 1;
    const auto& permanent = game::achievement_definition(last);
    state.challenges[0] = daily.goal;
    state.challenges[game::kDailyCount] = weekly.goal;
    state.achievements[last] = permanent.goal;
    state.earned[last] = state.day;
    feed.receive({state, game::completed_challenges(state)});
    game::rotate_challenges(state, state.day + 7);
    feed.receive({state, 0});
    CHECK(feed.progress() == state);

    for (const auto* definition : {&daily, &weekly, &permanent}) {
        const auto start = feed.show(1);
        REQUIRE(start);
        CHECK(start->title == definition->title);
        CHECK(start->xp == definition->xp);
        const auto end = feed.show(2);
        REQUIRE(end);
        CHECK(end->title == definition->title);
    }
    const auto title = feed.show(3);
    REQUIRE(title);
    CHECK(title->title == "SCOUT");
    CHECK(title->xp == 0);
    CHECK_FALSE(feed.show(0));
}

TEST_CASE("challenge dates display the server's UTC day including leap days",
          "[challenges][client]") {
    CHECK(game::challenge_date(1) == "1970-01-02");
    CHECK(game::challenge_date(19'782) == "2024-02-29");
    CHECK(game::challenge_date(game::kLastChallengeDay) == "9999-12-31");
}

}  // namespace
