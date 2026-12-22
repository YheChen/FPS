#include "game/shared/challenges.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string_view>

namespace {

using game::ChallengeProgress;
using game::Metric;

constexpr std::uint32_t kMonday = 20'801;  // 2026-12-14 UTC

TEST_CASE("challenge draws are fixed by UTC date and contain six distinct actions",
          "[challenges]") {
    constexpr std::array thursday{Metric::SmgKill,   Metric::PistolKill, Metric::RocketKill,
                                  Metric::BombPlant, Metric::Match,      Metric::Streak};
    std::set<std::string_view> pool;
    for (auto day = kMonday; day < kMonday + 365; ++day) {
        std::set<Metric> actions;
        for (std::size_t i = 0; i < game::kChallengeCount; ++i) {
            const auto& item = game::challenge_definition(day, i);
            actions.insert(item.metric);
            pool.insert(item.title);
            if (day == kMonday + 3 || (i >= game::kDailyCount && day < kMonday + 7))
                CHECK(item.metric == thursday[i]);
        }
        CHECK(actions.size() == 6);
    }
    CHECK(pool.size() == 30);
    for (std::size_t i = 0; i < thursday.size(); ++i)
        CHECK(game::challenge_definition(kMonday + 3, i).metric == thursday[i]);
}

TEST_CASE("weapon and objective events credit only matching goals and pay once", "[challenges]") {
    ChallengeProgress state;
    game::rotate_challenges(state, kMonday + 3);
    CHECK(game::credit_challenges(state, Metric::RifleKill).xp == 0);
    CHECK(game::credit_challenges(state, Metric::SmgKill, 9).xp == 0);
    CHECK(state.challenges[0] == 9);
    CHECK(state.achievements[3] == 1);
    CHECK(state.achievements[4] == 9);
    const auto daily = game::credit_challenges(state, Metric::SmgKill);
    CHECK(daily.xp == 150);
    CHECK(daily.completed == 1);
    CHECK(game::credit_challenges(state, Metric::SmgKill).xp == 0);
    CHECK(state.challenges[0] == 10);
    CHECK(state.achievements[4] == 11);

    // One plant can finish both the weekly and a permanent achievement.
    CHECK(game::credit_challenges(state, Metric::BombPlant, 2).completed == 0);
    const auto both = game::credit_challenges(state, Metric::BombPlant);
    CHECK(both.xp == 500 + 200);
    CHECK(both.completed == ((1u << 3) | (1u << (game::kChallengeCount + 19))));
    CHECK(game::completed_challenges(state) == (daily.completed | both.completed));
    CHECK(state.earned[19] == state.day);
    game::rotate_challenges(state, state.day + 1);
    const auto again = game::credit_challenges(state, Metric::BombPlant);
    CHECK(again.xp == 0);
    CHECK(again.completed == 0);
    CHECK(state.earned[19] == kMonday + 3);
    CHECK(game::valid_challenges(state));
}

TEST_CASE("daily progress resets at midnight, weeklies only on Monday and achievements never",
          "[challenges]") {
    ChallengeProgress state;
    game::rotate_challenges(state, kMonday + 5);
    game::credit_challenges(state, Metric::Kill, 15);
    game::credit_challenges(state, Metric::Match, 2);
    const auto saturday = state;
    REQUIRE(saturday.challenges[0] == 15);
    REQUIRE(saturday.challenges[4] == 2);
    game::rotate_challenges(state, kMonday + 5);
    CHECK(state == saturday);
    game::rotate_challenges(state, kMonday + 6);
    CHECK(state.challenges[0] == 0);
    CHECK(state.challenges[4] == 2);
    // Sunday's draw repeats the kill challenge, so it can pay again.
    CHECK(game::credit_challenges(state, Metric::Kill, 15).xp == 150);
    game::rotate_challenges(state, kMonday + 7);
    CHECK(state.challenges == ChallengeProgress{}.challenges);
    CHECK(state.achievements[1] == 30);
    CHECK(state.earned == saturday.earned);
    CHECK(game::valid_challenges(state));
}

TEST_CASE("neither shorter streaks nor fresh Survival runs add to a personal best",
          "[challenges]") {
    ChallengeProgress state;
    game::rotate_challenges(state, kMonday);
    game::credit_challenges(state, Metric::Streak, 4);
    CHECK(game::credit_challenges(state, Metric::Streak, 3).xp == 0);
    CHECK(state.challenges[5] == 4);
    CHECK(state.achievements[30] == 4);
    CHECK(game::credit_challenges(state, Metric::Streak, 5).xp == 500 + 250);

    game::rotate_challenges(state, kMonday + 14);
    game::credit_challenges(state, Metric::SurvivalWave, 7);
    CHECK(game::credit_challenges(state, Metric::SurvivalWave, 4).xp == 0);
    CHECK(state.challenges[4] == 7);
    CHECK(state.achievements[28] == 7);
    CHECK(game::credit_challenges(state, Metric::SurvivalWave, 10).xp == 600 + 500);
    CHECK(game::valid_challenges(state));
}

TEST_CASE("Zombies tracks the best round across runs and counts five real rescues",
          "[challenges][zombies]") {
    ChallengeProgress state;
    game::rotate_challenges(state, kMonday);
    CHECK(game::credit_challenges(state, Metric::ZombieRound, 9).xp == 0);
    CHECK(game::credit_challenges(state, Metric::ZombieRound, 7).xp == 0);
    CHECK(state.achievements[40] == 9);
    CHECK(game::credit_challenges(state, Metric::ZombieRound, 10).xp == 300);
    CHECK(game::credit_challenges(state, Metric::ZombieRound, 20).xp == 600);
    CHECK(game::credit_challenges(state, Metric::ZombieRound, 30).xp == 1000);
    CHECK(game::credit_challenges(state, Metric::ZombieRound, 31).xp == 0);
    for (int i = 0; i < 4; ++i)
        CHECK(game::credit_challenges(state, Metric::ZombieRevive).xp == 0);
    CHECK(game::credit_challenges(state, Metric::ZombieRevive).xp == 350);
    CHECK(game::credit_challenges(state, Metric::ZombieRevive).xp == 0);
    CHECK(state.achievements[28] == 0);  // Survival progress remains independent.
    CHECK(game::valid_challenges(state));
}

TEST_CASE("even a maximum increment saturates at each goal and awards every completion bit once",
          "[challenges]") {
    ChallengeProgress state;
    game::rotate_challenges(state, kMonday);
    std::uint32_t expected = 0;
    for (std::size_t i = 0; i < game::kChallengeCount; ++i)
        expected += game::challenge_definition(state.day, i).xp;
    auto total = game::credit_challenges(state, Metric::Kill);
    for (std::size_t i = 0; i < game::kAchievementCount; ++i) {
        const auto& item = game::achievement_definition(i);
        expected += item.xp;
        const auto next =
            game::credit_challenges(state, item.metric, std::numeric_limits<std::uint16_t>::max());
        CHECK((total.completed & next.completed) == 0);
        total.completed |= next.completed;
        total.xp += next.xp;
        CHECK(state.achievements[i] == item.goal);
        CHECK(state.earned[i] == state.day);
    }
    CHECK(total.xp == expected);
    CHECK(total.completed ==
          (std::uint64_t{1} << (game::kChallengeCount + game::kAchievementCount)) - 1);
    CHECK(game::completed_challenges(state) == total.completed);
    CHECK(game::valid_challenges(state));
}

TEST_CASE("cosmetic titles unlock at 1, 5, 15 and 30 permanent achievements", "[challenges]") {
    ChallengeProgress state;
    game::rotate_challenges(state, kMonday);
    CHECK(game::challenge_badge(state) == 0);
    for (std::size_t i = 0; i < game::kAchievementCount; ++i) {
        state.achievements[i] = game::achievement_definition(i).goal;
        state.earned[i] = state.day;
        CHECK(game::challenge_badge(state) == (i < 4 ? 1 : i < 14 ? 2 : i < 29 ? 3 : 4));
    }
}

TEST_CASE("empty profiles accept no events and stale dates cannot reopen paid goals",
          "[challenges]") {
    ChallengeProgress state;
    CHECK(game::valid_challenges(state));
    CHECK(game::credit_challenges(state, Metric::Kill).xp == 0);
    CHECK(state == ChallengeProgress{});
    state.challenges[0] = 1;
    CHECK_FALSE(game::valid_challenges(state));
    state = {};
    game::rotate_challenges(state, kMonday);
    game::credit_challenges(state, Metric::BombPlant, 3);
    const auto paid = state;
    game::rotate_challenges(state, kMonday - 1);
    game::rotate_challenges(state, game::kLastChallengeDay + 1);
    CHECK(state == paid);
    CHECK(game::credit_challenges(state, Metric::BombPlant, 3).xp == 0);
}

}  // namespace
