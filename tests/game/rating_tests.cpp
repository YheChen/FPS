#include "game/shared/rating.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <span>
#include <string_view>

namespace {

using game::RankTier;
using game::SkillRating;

TEST_CASE("a two-on-two result moves evenly matched teams symmetrically", "[rating]") {
    const std::array<SkillRating, 2> side{};
    const auto win = game::rate_team(side[0], side, side, 1.0);
    const auto loss = game::rate_team(side[0], side, side, 0.0);
    const auto draw = game::rate_team(side[0], side, side, 0.5);
    CHECK(win.matches == 1);
    CHECK(win.mean == Catch::Approx(1624.888688));
    CHECK(loss.mean == Catch::Approx(1375.111312));
    CHECK(draw.mean == 1500.0);
    CHECK(win.deviation == Catch::Approx(326.959960));
    CHECK(loss.deviation == win.deviation);
    CHECK(draw.deviation == Catch::Approx(313.049517));
}

TEST_CASE("upsets teach more than expected wins and uncertain teammates move more", "[rating]") {
    const std::array<SkillRating, 2> own{{{}, {1500.0, 100.0, 40}}};
    const std::array<SkillRating, 2> strong{{{1800.0}, {1800.0}}};
    const std::array<SkillRating, 2> weak{{{1200.0}, {1200.0}}};
    const auto upset = game::rate_team(own[0], own, strong, 1.0);
    CHECK(upset.mean > game::rate_team(own[0], own, weak, 1.0).mean);
    CHECK(upset.mean > game::rate_team(own[1], own, strong, 1.0).mean);
    CHECK(game::rate_team(own[0], own, strong, 0.5).mean > own[0].mean);
    CHECK(game::rate_team(own[0], own, weak, 0.5).mean < own[0].mean);
}

TEST_CASE("uncertainty shrinks over repeated matches and retains a floor", "[rating]") {
    std::array<SkillRating, 2> side{};
    for (std::uint32_t i = 1; i <= 200; ++i) {
        const auto next = game::rate_team(side[0], side, side, 0.5);
        CHECK(next.matches == i);
        CHECK(game::valid_rating(next));
        if (side[0].deviation > 35.0)
            CHECK(next.deviation < side[0].deviation);
        side.fill(next);
    }
    CHECK(side[0].deviation == 35.0);
}

TEST_CASE("FFA scores each placement against all opponents as one match", "[rating]") {
    const std::array<SkillRating, 3> rivals{};
    const auto first = game::rate_ffa({}, rivals, std::array{1.0, 1.0, 1.0});
    const auto tied = game::rate_ffa({}, rivals, std::array{0.0, 0.5, 1.0});
    const auto last = game::rate_ffa({}, rivals, std::array{0.0, 0.0, 0.0});
    CHECK(first.matches == 1);
    CHECK(first.mean > tied.mean);
    CHECK(tied.mean == 1500.0);
    CHECK(last.mean < tied.mean);
    CHECK(tied.deviation < SkillRating{}.deviation);
    const auto duel = game::rate_ffa({}, std::span{rivals}.first(1), std::array{1.0});
    CHECK(first.mean == Catch::Approx(duel.mean));
    CHECK(first.deviation == Catch::Approx(duel.deviation));
}

TEST_CASE("ratings stay finite for extreme upsets and reject malformed observations", "[rating]") {
    constexpr auto max_count = std::numeric_limits<std::uint32_t>::max();
    std::array<SkillRating, 8> low;
    std::array<SkillRating, 8> high;
    low.fill({0.0, 35.0, max_count});
    high.fill({3000.0, 35.0, max_count});
    const auto upset = game::rate_team(low[0], low, high, 1.0);
    CHECK(game::valid_rating(upset));
    CHECK(upset.mean > 0.0);
    CHECK(upset.matches == max_count);
    std::array<SkillRating, 16> underdogs;
    underdogs.fill(low[0]);
    CHECK(game::valid_rating(game::rate_team(low[0], underdogs, high, 1.0)));
    CHECK(game::rate_team(high[0], high, high, 1.0).mean == 3000.0);
    CHECK(game::rate_team(low[0], low, low, 0.0).mean == 0.0);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(game::valid_rating({nan}));
    CHECK_FALSE(game::valid_rating({1500.0, 0.0}));
    CHECK_FALSE(game::valid_rating({1500.0, std::numeric_limits<double>::infinity()}));
    CHECK(game::rate_team(low[0], low, {}, 1.0) == low[0]);
    CHECK(game::rate_team(low[0], low, high, nan) == low[0]);
    CHECK(game::rate_ffa({}, high, std::array{1.0}) == SkillRating{});
    CHECK(game::rate_ffa({}, std::span{high}.first(1), std::array{-1.0}) == SkillRating{});
}

TEST_CASE("rank tiers unlock on the tenth match and include their lower bound", "[rating]") {
    CHECK(game::rank_tier({2000.0, 150.0, 9}) == RankTier::Unranked);
    CHECK(game::rank_tier({1199.9, 150.0, 10}) == RankTier::Bronze);
    CHECK(game::rank_tier({1200.0, 150.0, 10}) == RankTier::Silver);
    CHECK(game::rank_tier({1400.0, 150.0, 10}) == RankTier::Gold);
    CHECK(game::rank_tier({1600.0, 150.0, 10}) == RankTier::Platinum);
    CHECK(game::rank_tier({1800.0, 150.0, 10}) == RankTier::Diamond);
    CHECK(std::string_view{game::rank_name(RankTier::Diamond)} == "Diamond");
}

double average_gap(std::span<const SkillRating> humans, unsigned mask) {
    double a = 0.0;
    double b = 0.0;
    for (std::size_t i = 0; i < humans.size(); ++i) {
        if ((mask & (1u << i)) != 0)
            a += humans[i].mean;
        else
            b += humans[i].mean;
    }
    const double count_a = std::popcount(mask);
    return std::abs(a / count_a - b / (static_cast<double>(humans.size()) - count_a));
}

TEST_CASE("the human split minimizes the difference of averages for even and odd counts",
          "[rating]") {
    const SkillRating lobby[] = {{1710}, {1100}, {930}, {1560}, {1910}, {1300}, {1460}, {1250}};
    CHECK(game::balanced_split({}) == 0);
    for (std::size_t n = 2; n <= std::size(lobby); ++n) {
        const auto humans = std::span{lobby}.first(n);
        const auto split = game::balanced_split(humans);
        REQUIRE(std::popcount(split) == static_cast<int>(n / 2));
        REQUIRE(split < (1u << n));
        double best = std::numeric_limits<double>::infinity();
        for (unsigned mask = 1; mask < (1u << n); ++mask)
            if (std::popcount(mask) == static_cast<int>(n / 2))
                best = std::min(best, average_gap(humans, mask));
        CHECK(average_gap(humans, split) == Catch::Approx(best));
    }
}

TEST_CASE("a full lobby searches all 6435 distinct splits and breaks ties consistently",
          "[rating]") {
    std::array<SkillRating, 16> lobby{};
    CHECK(game::balanced_split(lobby) == 0x00ff);
    for (std::size_t i = 0; i < lobby.size(); ++i)
        lobby[i].mean = 1000.0 + 50.0 * static_cast<double>(i);
    lobby.back().mean += 1.0;  // Odd total forces a nonzero best gap.
    const auto split = game::balanced_split(lobby);
    REQUIRE(std::popcount(split) == 8);
    CHECK(average_gap(lobby, split) == 0.125);
    CHECK(game::balanced_split(lobby) == split);
}

}  // namespace
