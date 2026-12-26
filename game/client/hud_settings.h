#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace game {

enum class HudElement : std::size_t { Vitals, Equipment, Hotbar, Objectives, Map, Count };
inline constexpr auto kHudElementCount = static_cast<std::size_t>(HudElement::Count);

struct HudPosition {
    // Percentages of the available travel from the element's usual anchor.
    float x = 0.0f;
    float y = 0.0f;
    bool operator==(const HudPosition&) const = default;
};

struct HudSettings {
    float scale = 1.0f;
    float opacity = 1.0f;
    bool minimal = false;
    bool performance = false;
    std::array<HudPosition, kHudElementCount> positions{};
    std::uint8_t team_palette = 0;
    std::uint8_t hit_colour = 0;
    std::uint8_t head_colour = 1;
    std::uint8_t kill_colour = 2;

    const HudPosition& position(HudElement element) const {
        return positions[static_cast<std::size_t>(element)];
    }

    bool operator==(const HudSettings&) const = default;
};

}  // namespace game
