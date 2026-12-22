#include "game/shared/profile.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>

namespace game {

std::uint32_t profile_xp(std::uint16_t kills, std::uint16_t assists, std::uint16_t objectives,
                         bool won, bool finished) {
    return 100u * kills + 50u * assists + 150u * objectives + (won ? kWinXp : 0u) +
           (finished ? 100u : 0u);
}

std::uint8_t profile_level(std::uint32_t xp) {
    return static_cast<std::uint8_t>(
        std::min<std::uint32_t>(1u + xp / kXpPerLevel, kMaxProfileLevel));
}

NameCardColor NameCardColors::for_level(std::uint8_t level) const {
    for (std::size_t i = std::min(level, kMaxProfileLevel); i > 0; --i) {
        if (unlocks[i - 1]) {
            return *unlocks[i - 1];
        }
    }
    return {};
}

NameCardColors parse_name_card_colors(std::string_view text) {
    NameCardColors colors;
    std::istringstream lines{std::string{text}};
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream fields{line.substr(0, line.find('#'))};
        int level, r, g, b;
        char extra;
        if (!(fields >> level >> r >> g >> b) || fields >> extra || level < 1 ||
            level > kMaxProfileLevel || r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) {
            continue;
        }
        colors.unlocks[static_cast<std::size_t>(level - 1)] =
            NameCardColor{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
                          static_cast<std::uint8_t>(b)};
    }
    return colors;
}

}  // namespace game
