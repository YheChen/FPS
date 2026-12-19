#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "game/shared/profile.h"

namespace game {

// IDs are stable across saves and the wire. Zero means stock or no art.
struct Cosmetics {
    std::uint8_t skin = 0;
    std::uint8_t emblem = 0;
    std::uint8_t spray = 0;

    bool operator==(const Cosmetics&) const = default;
};

enum class CosmeticKind : std::uint8_t { Skin, Emblem, Spray };
struct CosmeticItem {
    std::string_view name;
    std::uint8_t level;
};

inline constexpr float kSprayDiameter = 1.15f;
inline constexpr std::uint8_t kCosmeticCount = 3;
inline constexpr std::uint16_t kAllCosmetics = (1u << (3 * kCosmeticCount)) - 1u;
inline constexpr std::array<std::array<CosmeticItem, kCosmeticCount + 1>, 3> kCosmeticCatalog{{
    {{{"Stock", 1}, {"Copper", 2}, {"Lagoon", 5}, {"Orchid", 10}}},
    {{{"None", 1}, {"Bolt", 2}, {"Peak", 5}, {"Crown", 10}}},
    {{{"None", 1}, {"Bolt", 2}, {"Peak", 5}, {"Crown", 10}}},
}};

constexpr bool valid_cosmetics(Cosmetics choice) {
    return choice.skin <= kCosmeticCount && choice.emblem <= kCosmeticCount &&
           choice.spray <= kCosmeticCount;
}

// Three bits per category, excluding the always-available stock choice.
constexpr std::uint16_t cosmetic_bit(CosmeticKind kind, std::uint8_t id) {
    if (kind > CosmeticKind::Spray || id == 0 || id > kCosmeticCount)
        return 0;
    return static_cast<std::uint16_t>(1u
                                      << (static_cast<unsigned>(kind) * kCosmeticCount + id - 1u));
}

inline std::uint16_t earned_cosmetics(std::uint32_t xp) {
    const auto level = profile_level(xp);
    std::uint16_t owned = 0;
    for (std::size_t kind = 0; kind < kCosmeticCatalog.size(); ++kind) {
        for (std::uint8_t id = 1; id <= kCosmeticCount; ++id) {
            if (level >= kCosmeticCatalog[kind][id].level)
                owned |= cosmetic_bit(static_cast<CosmeticKind>(kind), id);
        }
    }
    return owned;
}

constexpr bool owns_cosmetics(std::uint16_t owned, Cosmetics choice) {
    if (!valid_cosmetics(choice) || owned > kAllCosmetics)
        return false;
    const auto need = cosmetic_bit(CosmeticKind::Skin, choice.skin) |
                      cosmetic_bit(CosmeticKind::Emblem, choice.emblem) |
                      cosmetic_bit(CosmeticKind::Spray, choice.spray);
    return (owned & need) == need;
}

}  // namespace game
