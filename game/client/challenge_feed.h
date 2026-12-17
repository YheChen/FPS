#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

#include "game/shared/challenges.h"

namespace game {

struct ChallengeProgressMsg;

std::string challenge_date(std::uint32_t day);
std::string_view badge_name(std::uint8_t badge);

struct ChallengeNotice {
    std::string_view category;
    std::string_view title;
    std::uint16_t xp;
};

// Per connection. Restoring a profile loads its history silently. Only newly
// awarded slots produce notices, including several from the same event.
class ChallengeFeed {
public:
    void receive(const ChallengeProgressMsg& update);
    const std::optional<ChallengeProgress>& progress() const { return progress_; }
    // Advance only while the HUD is visible, never under menus or highlights.
    std::optional<ChallengeNotice> show(float seconds);

private:
    std::optional<ChallengeProgress> progress_;
    std::deque<ChallengeNotice> notices_;
    float elapsed_ = 0;
};

}  // namespace game
