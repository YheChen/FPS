#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

#include "game/shared/zombies.h"

namespace game {

// Human seats are counted independently of the previous match's bots.
// The host may change the mode while a full team is still in the lobby.
constexpr std::uint8_t zombie_bot_limit(std::size_t humans) {
    if (humans >= kMaxZombiePlayers)
        return 0;
    return static_cast<std::uint8_t>(
        std::min<std::size_t>(kMaxZombieBots, kMaxZombiePlayers - humans));
}

inline std::string zombie_bot_label(std::uint8_t bots, std::size_t humans, bool offline) {
    if (offline)
        return bots ? std::format("{} {}", bots, bots == 1 ? "bot" : "bots") : "Solo";
    if (humans + bots > kMaxZombiePlayers)
        return "Team full";
    const auto seats = kMaxZombiePlayers - humans - bots;
    return std::format("{}   /   {} {} open", bots, seats, seats == 1 ? "seat" : "seats");
}

}  // namespace game
