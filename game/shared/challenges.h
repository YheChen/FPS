#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace game {

inline constexpr std::size_t kDailyCount = 3;
inline constexpr std::size_t kChallengeCount = 6;
inline constexpr std::size_t kAchievementCount = 46;
inline constexpr std::uint32_t kLastChallengeDay = 2'932'896;  // 9999-12-31
inline constexpr std::array<std::uint8_t, 4> kBadgeThresholds{1, 5, 15, 30};
inline constexpr std::uint8_t kMaxChallengeBadge =
    static_cast<std::uint8_t>(kBadgeThresholds.size());

enum class Metric : std::uint8_t {
    Kill,
    RifleKill,
    SmgKill,
    ShotgunKill,
    SniperKill,
    KnifeKill,
    PistolKill,
    LmgKill,
    RocketKill,
    GrenadeKill,
    HeadshotKill,
    Assist,
    FlagCapture,
    BombPlant,
    BombDefuse,
    SurvivalWave,
    Streak,
    TripleKill,
    Match,
    Win,
    FlawlessWin,
    FlagReturn,
    PointCapture,
    TagConfirm,
    ZombieRound,
    ZombieRevive,
    ZombieEscape,
    ZombieSquadEscape,
};

struct ChallengeDefinition {
    Metric metric;
    std::uint16_t goal;
    std::uint16_t xp;
    std::string_view title;
    std::string_view description;
};

struct ChallengeProgress {
    // UTC days since the Unix epoch. Zero means no rotation / not yet earned.
    std::uint32_t day = 0;
    std::array<std::uint16_t, kChallengeCount> challenges{};
    std::array<std::uint16_t, kAchievementCount> achievements{};
    std::array<std::uint32_t, kAchievementCount> earned{};
    bool operator==(const ChallengeProgress&) const = default;
};

struct ChallengeReward {
    std::uint32_t xp = 0;
    // Newly completed daily (0..2), weekly (3..5) and permanent (6..49) slots.
    std::uint64_t completed = 0;
};

const ChallengeDefinition& challenge_definition(std::uint32_t day, std::size_t slot);
const ChallengeDefinition& achievement_definition(std::size_t slot);
void rotate_challenges(ChallengeProgress& progress, std::uint32_t day);
bool valid_challenges(const ChallengeProgress& progress);
std::uint64_t completed_challenges(const ChallengeProgress& progress);
std::uint8_t challenge_badge(const ChallengeProgress& progress);

// The server filters events before calling this. SurvivalWave, ZombieRound and Streak
// report the current value, all other metrics report an increment.
ChallengeReward credit_challenges(ChallengeProgress& progress, Metric metric,
                                  std::uint16_t amount = 1);

}  // namespace game
