#pragma once

#include <cstdint>
#include <span>

namespace game {

struct SkillRating {
    double mean = 1500.0;
    double deviation = 350.0;
    std::uint32_t matches = 0;

    bool operator==(const SkillRating&) const = default;
};

enum class RankTier : std::uint8_t { Unranked, Bronze, Silver, Gold, Platinum, Diamond };

RankTier rank_tier(const SkillRating& rating);
const char* rank_name(RankTier tier);
bool valid_rating(const SkillRating& rating);

// Use the pre-match ratings for everyone. A result is 1 for a win, 0 for
// a loss or 0.5 for a tie. FFA supplies one result per opponent in order.
SkillRating rate_team(const SkillRating& self, std::span<const SkillRating> own_including_self,
                      std::span<const SkillRating> opponents, double result);
SkillRating rate_ffa(const SkillRating& self, std::span<const SkillRating> opponents,
                     std::span<const double> results);

// A set bit puts that player on A. Choose floor(n / 2) humans on A to
// minimize the gap between team averages, for up to 16 humans.
std::uint16_t balanced_split(std::span<const SkillRating> humans);

}  // namespace game
