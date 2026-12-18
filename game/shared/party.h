#pragma once

#include <cstdint>
#include <span>

#include "game/shared/protocol.h"
#include "game/shared/rng.h"

namespace game {

inline constexpr std::uint32_t kInfectionTicks = 180 * 60;

inline std::uint8_t first_infected(std::uint32_t tick, std::span<const std::uint8_t> roster) {
    return roster.empty() ? kNoPlayer : roster[hash_u32(tick) % roster.size()];
}

// One second of radar, starting immediately and recurring every ten seconds.
constexpr std::uint16_t infection_reveal(std::uint32_t lone_ticks) {
    auto elapsed = lone_ticks % 600;
    return elapsed < 60 ? static_cast<std::uint16_t>(60 - elapsed) : 0;
}

constexpr std::uint8_t lives_left(std::uint16_t deaths) {
    return deaths < kChamberLives ? static_cast<std::uint8_t>(kChamberLives - deaths) : 0;
}

}  // namespace game
