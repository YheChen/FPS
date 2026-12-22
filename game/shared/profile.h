#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace game {

inline constexpr std::uint8_t kMaxProfileLevel = 50;
inline constexpr std::uint32_t kWinXp = 200;
inline constexpr std::uint32_t kXpPerLevel = 1'000;

// The counters come from one player's match summary. Keep the result in XP
// so changing the level thresholds never requires migrating the stats file.
std::uint32_t profile_xp(std::uint16_t kills, std::uint16_t assists, std::uint16_t objectives,
                         bool won, bool finished);
std::uint8_t profile_level(std::uint32_t xp);

struct NameCardColor {
    std::uint8_t r = 181;
    std::uint8_t g = 194;
    std::uint8_t b = 208;

    bool operator==(const NameCardColor&) const = default;
};

struct NameCardColors {
    // The highest unlocked tier applies automatically. Missing data leaves
    // the card silver, including for players without a profile.
    NameCardColor for_level(std::uint8_t level) const;

    std::array<std::optional<NameCardColor>, kMaxProfileLevel> unlocks{};
};

// Each line in name_cards.txt gives the unlock level and three RGB bytes.
NameCardColors parse_name_card_colors(std::string_view text);

}  // namespace game
