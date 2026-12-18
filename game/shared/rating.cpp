#include "game/shared/rating.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>

namespace game {
namespace {

constexpr double kMaxMean = 3000.0;
constexpr double kMinDeviation = 35.0;
constexpr double kPerformanceNoise = 175.0;

struct Performance {
    double mean = 0.0;
    double variance = 0.0;
};

// Individual performance is Gaussian skill plus independent match noise.
// Compare averages so a bot slot doesn't count as a zero-rated human.
Performance performance(std::span<const SkillRating> side) {
    Performance team;
    for (const auto& player : side) {
        team.mean += player.mean;
        team.variance +=
            player.deviation * player.deviation + kPerformanceNoise * kPerformanceNoise;
    }
    const double count = static_cast<double>(side.size());
    return {team.mean / count, team.variance / (count * count)};
}

struct Correction {
    double shift = 0.0;
    double variance_drop = 0.0;
};

// TrueSkill-style update. Condition the Gaussian performance difference D
// on its sign (win/loss), or D = 0 (draw). The player's share of the
// correction is proportional to Cov(skill, D) = skill variance / team size.
Correction compare(const SkillRating& self, std::span<const SkillRating> own,
                   std::span<const SkillRating> opponents, double result) {
    const auto us = performance(own);
    const auto them = performance(opponents);
    const double scale = std::sqrt(us.variance + them.variance);
    const double share =
        self.deviation * self.deviation / (static_cast<double>(own.size()) * scale);
    const double gap = (us.mean - them.mean) / scale;
    if (result == 0.5)
        return {-share * gap, share * share};

    const double sign = result == 1.0 ? 1.0 : -1.0;
    const double t = sign * gap;
    // Normal density / CDF. erfc keeps the small tail for unlikely upsets.
    const double density = std::exp(-0.5 * t * t) / std::sqrt(2.0 * std::numbers::pi);
    const double cdf = 0.5 * std::erfc(-t / std::numbers::sqrt2);
    // Beyond the 16-seat game's range the CDF can underflow. Use the
    // leading terms of the inverse Mills ratio in that tail.
    const double v = cdf >= std::numeric_limits<double>::min() ? density / cdf : -t - 1.0 / t;
    return {sign * share * v, share * share * v * (v + t)};
}

SkillRating update(SkillRating self, Correction change) {
    self.mean = std::clamp(self.mean + change.shift, 0.0, kMaxMean);
    const double variance = self.deviation * self.deviation - change.variance_drop;
    self.deviation = std::sqrt(std::max(variance, kMinDeviation * kMinDeviation));
    if (self.matches < std::numeric_limits<std::uint32_t>::max())
        ++self.matches;
    return self;
}

bool valid_result(double result) {
    return result == 0.0 || result == 0.5 || result == 1.0;
}

}  // namespace

bool valid_rating(const SkillRating& rating) {
    return rating.mean >= 0.0 && rating.mean <= kMaxMean && rating.deviation >= kMinDeviation &&
           rating.deviation <= SkillRating{}.deviation;
}

RankTier rank_tier(const SkillRating& rating) {
    if (rating.matches < 10 || !valid_rating(rating))
        return RankTier::Unranked;
    if (rating.mean < 1200.0)
        return RankTier::Bronze;
    if (rating.mean < 1400.0)
        return RankTier::Silver;
    if (rating.mean < 1600.0)
        return RankTier::Gold;
    if (rating.mean < 1800.0)
        return RankTier::Platinum;
    return RankTier::Diamond;
}

const char* rank_name(RankTier tier) {
    switch (tier) {
        case RankTier::Bronze:
            return "Bronze";
        case RankTier::Silver:
            return "Silver";
        case RankTier::Gold:
            return "Gold";
        case RankTier::Platinum:
            return "Platinum";
        case RankTier::Diamond:
            return "Diamond";
        case RankTier::Unranked:
            return "Unranked";
    }
    return "Unranked";
}

SkillRating rate_team(const SkillRating& self, std::span<const SkillRating> own_including_self,
                      std::span<const SkillRating> opponents, double result) {
    if (own_including_self.empty() || opponents.empty() || !valid_result(result) ||
        !valid_rating(self) ||
        !std::all_of(own_including_self.begin(), own_including_self.end(), valid_rating) ||
        !std::all_of(opponents.begin(), opponents.end(), valid_rating))
        return self;
    return update(self, compare(self, own_including_self, opponents, result));
}

SkillRating rate_ffa(const SkillRating& self, std::span<const SkillRating> opponents,
                     std::span<const double> results) {
    if (opponents.empty() || opponents.size() != results.size() || !valid_rating(self))
        return self;
    // Placements in one match are correlated. Average the pairwise changes
    // against the same prior so a 16-player lobby still counts as one match.
    Correction total;
    for (std::size_t i = 0; i < opponents.size(); ++i) {
        if (!valid_rating(opponents[i]) || !valid_result(results[i]))
            return self;
        const auto change = compare(self, {&self, 1}, opponents.subspan(i, 1), results[i]);
        total.shift += change.shift;
        total.variance_drop += change.variance_drop;
    }
    const double count = static_cast<double>(opponents.size());
    return update(self, {total.shift / count, total.variance_drop / count});
}

std::uint16_t balanced_split(std::span<const SkillRating> humans) {
    const auto n = humans.size();
    if (n < 2 || n > std::numeric_limits<std::uint16_t>::digits)
        return 0;
    double total = 0.0;
    for (const auto& human : humans)
        total += human.mean;

    // With fixed sizes, minimizing the distance from A's target sum also
    // minimizes the gap between team averages. Visit equal splits just once
    // by keeping player zero on A when the teams are interchangeable.
    const auto size_a = n / 2;
    const double target = total * static_cast<double>(size_a) / static_cast<double>(n);
    double best_gap = std::numeric_limits<double>::infinity();
    std::uint16_t best = 0;
    const auto search = [&](const auto& visit, std::size_t start, std::size_t needed, unsigned mask,
                            double sum) -> void {
        if (needed == 0) {
            const double gap = std::abs(sum - target);
            if (gap < best_gap) {
                best_gap = gap;
                best = static_cast<std::uint16_t>(mask);
            }
            return;
        }
        for (std::size_t i = start; i <= n - needed && best_gap > 0.0; ++i)
            visit(visit, i + 1, needed - 1, mask | (1u << i), sum + humans[i].mean);
    };
    if (n % 2 == 0)
        search(search, 1, size_a - 1, 1u, humans[0].mean);
    else
        search(search, 0, size_a, 0u, 0.0);
    return best;
}

}  // namespace game
