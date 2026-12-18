#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

#include "engine/platform/input.h"
#include "game/shared/protocol.h"

namespace game {

// Slots keep their shortcut as the roster is reordered by score. The second
// eight reuse the number keys so no movement, chat or menu key can mute anyone.
struct MuteShortcut {
    static constexpr std::uint8_t kDigits = 8;
    static_assert(kMaxPlayers <= 2 * kDigits);

    explicit constexpr MuteShortcut(std::uint8_t id)
        : digit(1 + id % kDigits), shifted(id >= kDigits) {}

    bool pressed(const eng::InputState& input) const {
        const bool shift =
            input.is_down(eng::Key::LeftShift) || input.is_down(eng::Key::RightShift);
        const auto key = static_cast<eng::Key>(static_cast<int>(eng::Key::Num1) + digit - 1);
        return shift == shifted && input.was_pressed(key);
    }

    std::string label() const { return std::format("[{}{}]", shifted ? "Shift+" : "", digit); }

    int digit;
    bool shifted;
};

// Preserve the original spacing in small matches. Leave at least two units
// above and below a 20-unit level badge, then let the panel grow.
constexpr float score_row_height(std::size_t players, float available) {
    return std::clamp(available / std::max(1.0f, static_cast<float>(players)), 24.0f, 34.0f);
}

}  // namespace game
