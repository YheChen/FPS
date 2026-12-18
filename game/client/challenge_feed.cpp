#include "game/client/challenge_feed.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "game/shared/protocol.h"

namespace game {

std::string challenge_date(std::uint32_t day) {
    const std::chrono::year_month_day date{std::chrono::sys_days{std::chrono::days{day}}};
    return std::format("{:04}-{:02}-{:02}", static_cast<int>(date.year()),
                       static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()));
}

std::string_view badge_name(std::uint8_t badge) {
    constexpr std::array names{"", "SCOUT", "RANGER", "ELITE", "LEGEND"};
    static_assert(names.size() == kMaxChallengeBadge + 1);
    return badge < names.size() ? names[badge] : "";
}

void ChallengeFeed::receive(const ChallengeProgressMsg& update) {
    const auto previous = progress_ ? challenge_badge(*progress_) : 0;
    progress_ = update.progress;
    if (!update.completed)
        return;

    // Resolve the title against this rotation. The next packet can arrive
    // after midnight, before the renderer has shown even the first notice.
    const auto queue = [&](ChallengeNotice notice) {
        if (notices_.size() < kChallengeCount + kAchievementCount + kMaxChallengeBadge)
            notices_.push_back(notice);
    };
    for (std::size_t i = 0; i < kChallengeCount + kAchievementCount; ++i) {
        if (!(update.completed & (std::uint64_t{1} << i)))
            continue;
        const auto& def = i < kChallengeCount ? challenge_definition(progress_->day, i)
                                              : achievement_definition(i - kChallengeCount);
        const auto category = i < kDailyCount       ? "DAILY COMPLETE"
                              : i < kChallengeCount ? "WEEKLY COMPLETE"
                                                    : "ACHIEVEMENT EARNED";
        queue({category, def.title, def.xp});
    }
    const auto badge = challenge_badge(*progress_);
    if (badge > previous)
        queue({"NEW SCOREBOARD TITLE", badge_name(badge), 0});
}

std::optional<ChallengeNotice> ChallengeFeed::show(float seconds) {
    if (notices_.empty())
        return std::nullopt;
    const auto notice = notices_.front();
    elapsed_ += seconds;
    if (elapsed_ >= 3.0f) {
        notices_.pop_front();
        elapsed_ = 0;
    }
    return notice;
}

}  // namespace game
