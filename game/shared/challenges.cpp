#include "game/shared/challenges.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>

#include "game/shared/rng.h"

namespace game {
namespace {

#include "game/shared/challenge_catalog.inc"

// A weekly can exclude at most one daily, so all draws have enough choices.
consteval bool distinct_metrics(std::span<const ChallengeDefinition> pool) {
    for (const auto& item : pool)
        if (std::ranges::count(pool, item.metric, &ChallengeDefinition::metric) != 1)
            return false;
    return true;
}

static_assert(std::size(kAchievements) == kAchievementCount);
static_assert(kChallengeCount + kAchievementCount <= 64);
static_assert(distinct_metrics(kWeeklies) && distinct_metrics(kDailies));
static_assert(std::size(kWeeklies) >= kChallengeCount - kDailyCount);
static_assert(std::size(kDailies) >= kChallengeCount);

constexpr std::uint32_t week(std::uint32_t day) {
    // Unix day zero was a Thursday, three days after Monday.
    return (day + 3u) / 7u;
}

using Rotation = std::array<const ChallengeDefinition*, kChallengeCount>;

Rotation rotation(std::uint32_t day) {
    Rotation slots{};
    // Partial Fisher-Yates draws, excluding metrics already in the other pool.
    // The weekly draw never depends on the day within the week.
    const auto draw = [&]<std::size_t N>(const ChallengeDefinition(&pool)[N], std::uint32_t seed,
                                         std::size_t begin, std::size_t end) {
        std::array<const ChallengeDefinition*, N> choices{};
        std::size_t count = 0;
        for (const auto& item : pool) {
            if (std::none_of(slots.begin(), slots.end(), [&](const auto* selected) {
                    return selected && selected->metric == item.metric;
                }))
                choices[count++] = &item;
        }
        for (auto i = begin; i < end; ++i) {
            seed = hash_u32(seed + 1u);
            const std::size_t pick = seed % count;
            slots[i] = choices[pick];
            choices[pick] = choices[--count];
        }
    };
    draw(kWeeklies, week(day), kDailyCount, kChallengeCount);
    draw(kDailies, day, 0, kDailyCount);
    return slots;
}

}  // namespace

const ChallengeDefinition& challenge_definition(std::uint32_t day, std::size_t slot) {
    return *rotation(day)[slot];
}

const ChallengeDefinition& achievement_definition(std::size_t slot) {
    return kAchievements[slot];
}

void rotate_challenges(ChallengeProgress& progress, std::uint32_t day) {
    // Never re-open a paid rotation if a clock moves backwards.
    if (day <= progress.day || day > kLastChallengeDay)
        return;
    const auto reset = week(day) == week(progress.day) ? kDailyCount : kChallengeCount;
    std::fill_n(progress.challenges.begin(), reset, 0);
    progress.day = day;
}

bool valid_challenges(const ChallengeProgress& progress) {
    if (progress.day == 0)
        return progress == ChallengeProgress{};
    if (progress.day > kLastChallengeDay)
        return false;
    const auto active = rotation(progress.day);
    for (std::size_t i = 0; i < kChallengeCount; ++i) {
        if (progress.challenges[i] > active[i]->goal)
            return false;
    }
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        const auto value = progress.achievements[i];
        const auto goal = kAchievements[i].goal;
        const auto earned = progress.earned[i];
        if (value > goal || earned > progress.day || (value == goal) != (earned != 0))
            return false;
    }
    return true;
}

std::uint64_t completed_challenges(const ChallengeProgress& progress) {
    std::uint64_t mask = 0;
    const auto active = rotation(progress.day);
    for (std::size_t i = 0; i < kChallengeCount; ++i) {
        if (progress.challenges[i] == active[i]->goal)
            mask |= std::uint64_t{1} << i;
    }
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        if (progress.earned[i])
            mask |= std::uint64_t{1} << (kChallengeCount + i);
    }
    return mask;
}

std::uint8_t challenge_badge(const ChallengeProgress& progress) {
    const auto earned = std::count_if(progress.earned.begin(), progress.earned.end(),
                                      [](auto day) { return day != 0; });
    return static_cast<std::uint8_t>(
        std::count_if(kBadgeThresholds.begin(), kBadgeThresholds.end(),
                      [earned](auto threshold) { return earned >= threshold; }));
}

ChallengeReward credit_challenges(ChallengeProgress& progress, Metric metric,
                                  std::uint16_t amount) {
    ChallengeReward reward;
    if (progress.day == 0 || progress.day > kLastChallengeDay || amount == 0)
        return reward;

    const bool best =
        metric == Metric::SurvivalWave || metric == Metric::ZombieRound || metric == Metric::Streak;
    const auto advance = [&](const ChallengeDefinition& definition, std::uint16_t& value,
                             std::size_t bit) {
        if (metric != definition.metric || value >= definition.goal)
            return false;
        const auto next = best ? std::max(value, amount) : std::uint32_t{value} + amount;
        value = static_cast<std::uint16_t>(std::min<std::uint32_t>(next, definition.goal));
        if (value < definition.goal)
            return false;
        reward.xp += definition.xp;
        reward.completed |= std::uint64_t{1} << bit;
        return true;
    };

    const auto active = rotation(progress.day);
    for (std::size_t i = 0; i < kChallengeCount; ++i)
        advance(*active[i], progress.challenges[i], i);
    for (std::size_t i = 0; i < kAchievementCount; ++i) {
        if (advance(kAchievements[i], progress.achievements[i], kChallengeCount + i))
            progress.earned[i] = progress.day;
    }
    return reward;
}

}  // namespace game
