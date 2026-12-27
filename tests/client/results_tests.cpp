#include "game/client/results.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

namespace {

using namespace game;

TEST_CASE("Match MVP uses the frozen winning side, mode and individual winner",
          "[client][results]") {
    MatchSummaryMsg summary;
    CHECK(match_mvp(MatchMode::Tdm, summary) == kNoPlayer);
    summary.rows = {
        {.id = 3, .name = "Red", .team = Team::B, .kills = 30},
        {.id = 1, .name = "Blue", .team = Team::A, .kills = 2, .damage = 300},
        {.id = 0, .name = "Scout", .team = Team::A, .assists = 2, .damage = 50, .objectives = 1}};
    summary.winner = static_cast<std::uint8_t>(Team::A);
    CHECK(match_mvp(MatchMode::Ctf, summary) == 0);
    CHECK(match_mvp(MatchMode::Hardpoint, summary) == 1);
    summary.rows[2].objectives = 10;
    CHECK(match_mvp(MatchMode::Hardpoint, summary) == 0);
    summary.winner = 1;
    CHECK(match_mvp(MatchMode::GunGame, summary) == 1);
    CHECK(match_mvp(MatchMode::Oitc, summary) == 1);
    CHECK(match_mvp(MatchMode::Survival, summary) == 0);
    CHECK(match_mvp(MatchMode::Zombies, summary) == 0);
    summary.escaped_mask = 2;
    CHECK(match_mvp(MatchMode::Zombies, summary) == 1);
}

TEST_CASE("MVP breaks ties by damage then slot even when rows are reordered", "[client][results]") {
    MatchSummaryMsg summary;
    summary.rows = {{.id = 8, .name = "Scout"}, {.id = 3, .name = "Scout"}};
    CHECK(match_mvp(MatchMode::Tdm, summary) == kNoPlayer);
    summary.rows[0].damage = 30;
    CHECK(match_mvp(MatchMode::Tdm, summary) == 8);
    summary.rows[1].damage = 30;
    CHECK(match_mvp(MatchMode::Tdm, summary) == 3);
    std::reverse(summary.rows.begin(), summary.rows.end());
    CHECK(match_mvp(MatchMode::Tdm, summary) == 3);
}

TEST_CASE("Summary progress freezes profile totals across replays and repeated updates",
          "[client][results]") {
    ResultsProgress results;
    ChallengeProgress goals;
    goals.day = 20400;
    results.observe_xp(990);
    results.observe_challenges(goals);
    results.phase(MatchPhase::Playing);
    results.observe_xp(1040);
    results.phase(MatchPhase::Ended);
    goals.challenges[0] = challenge_definition(goals.day, 0).goal;
    results.observe_challenges(goals);
    results.observe_xp(1350);
    results.finish();
    REQUIRE(results.xp());
    CHECK(results.xp()->level == 1);
    CHECK(results.xp()->total == 990);
    CHECK(results.xp()->gained == 0);
    REQUIRE(results.goal(0));
    CHECK(results.goal(0)->fill == 0.0f);
    CHECK_FALSE(results.goal(kChallengeCount));
    results.advance(0.4f);
    CHECK(results.xp()->level == 2);
    CHECK(results.xp()->total > 990u);
    CHECK(results.xp()->total < 1350u);
    CHECK(results.goal(0)->fill > 0.0f);
    CHECK(results.goal(0)->fill < 1.0f);
    const auto shown = results.xp()->total;
    results.phase(MatchPhase::Ended);
    results.observe_xp(1350);
    results.finish();
    CHECK(results.xp()->total == shown);
    results.advance(2);
    CHECK(results.goal(0)->fill == 1.0f);
    CHECK(results.goal(0)->count == goals.challenges[0]);
    CHECK(results.xp()->total == 1350u);
    CHECK(results.xp()->gained == 360u);
    results.observe_xp(1400);
    results.finish();
    results.advance(2);
    CHECK(results.xp()->gained == 360u);
    results.phase(MatchPhase::Warmup);
    CHECK_FALSE(results.xp());
    results.phase(MatchPhase::Playing);
    results.observe_xp(1520);
    results.phase(MatchPhase::Ended);
    results.finish();
    results.advance(2);
    REQUIRE(results.xp());
    CHECK(results.xp()->gained == 120u);
    CHECK_FALSE(results.goal(0)->changed);
}

TEST_CASE("Result identity requires an active match even after a slot and name are reused",
          "[client][results]") {
    ResultsProgress results;
    MatchSummaryMsg summary;
    summary.rows = {{.id = 7, .name = "Scout"}};
    results.observe_xp(999);
    results.phase(MatchPhase::Ended);
    results.finish();
    CHECK_FALSE(results.personal(summary, 7, "Scout"));
    CHECK_FALSE(results.xp());
    results.phase(MatchPhase::Playing);
    results.phase(MatchPhase::Ended);
    results.finish();
    CHECK_FALSE(results.personal(summary, 7, "Ranger"));
    CHECK_FALSE(results.personal(summary, 6, "Scout"));
    CHECK(results.personal(summary, 7, "Scout") == &summary.rows.front());
}

TEST_CASE("Changing rotations clears only expired bars, max XP stays finite", "[client][results]") {
    ResultsProgress results;
    ChallengeProgress goals;
    goals.day = 21004;  // Monday
    goals.challenges[0] = 1;
    goals.challenges[kDailyCount] = 1;
    results.observe_challenges(goals);
    const auto maximum = std::numeric_limits<std::uint32_t>::max();
    results.observe_xp(maximum - 10);
    results.phase(MatchPhase::Playing);
    ++goals.day;
    results.observe_challenges(goals);
    results.observe_xp(maximum);
    results.phase(MatchPhase::Ended);
    results.finish();
    REQUIRE(results.goal(0));
    CHECK(results.goal(0)->count == 0);
    CHECK(results.goal(kDailyCount)->count == 1);
    results.advance(3);
    CHECK(results.goal(0)->count == 1);
    CHECK(results.goal(0)->changed);
    CHECK_FALSE(results.goal(kDailyCount)->changed);
    REQUIRE(results.xp());
    CHECK(results.xp()->gained == 10);
    CHECK(results.xp()->total == maximum);
    CHECK(results.xp()->level == kMaxProfileLevel);
    CHECK(results.xp()->fill == 1.0f);
}

TEST_CASE("Results fit badges, votes and buttons even with a full roster", "[client][results]") {
    for (std::size_t rows : {std::size_t{1}, std::size_t{8}, std::size_t{kMaxPlayers}}) {
        for (bool spectator : {true, false}) {
            for (bool series : {true, false}) {
                const auto layout = results_layout(844, 390, 1, rows, spectator, series);
                CHECK(layout.row_height >= 24.0f);
                CHECK(layout.row_top + layout.row_height * static_cast<float>(rows) < layout.vote);
                if (!spectator || series)
                    CHECK(layout.vote + 90 <= layout.height - 54);
                CHECK(layout.y > 0.0f);
                CHECK(layout.y + layout.height * layout.scale < 390.0f);
                CHECK(layout.x > 0.0f);
                CHECK(layout.x + 960 * layout.scale < 844.0f);
            }
        }
    }
}

}  // namespace
