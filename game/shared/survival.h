#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/bot.h"
#include "game/shared/move_config.h"
#include "game/shared/nav.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/search.h"

namespace game {

inline constexpr std::uint16_t kSurvivalBreakTicks = 20 * 60;
inline constexpr std::uint16_t kBleedTicks = 15 * 60;
inline constexpr std::uint16_t kReviveTicks = 3 * 60;
inline constexpr float kReviveRadius = 2.5f;

struct SurvivalEnemy {
    BotSkill skill;
    std::uint8_t weapon;
    bool boss;
};

// Wave zero is the lobby. Count the extra boss even when it takes several
// batches of player slots to field the whole wave.
constexpr std::uint16_t survival_wave_size(std::uint16_t wave) {
    return wave == 0 ? 0 : static_cast<std::uint16_t>(4 + 2 * wave + (wave % 5 == 0 ? 1 : 0));
}

// Zero-based ordinal within the wave, independent of which slot frees up.
SurvivalEnemy survival_enemy(std::uint16_t wave, std::uint16_t index);

bool safe_survival_spawn(const eng::PhysicsWorld& world, glm::vec3 position,
                         std::span<const glm::vec3> humans, const MoveConfig& movement = kMove);

// All positions are feet. Try the map's spawns first, then sample reachable
// floor. If none pass, keep the enemy queued and retry with a fresh seed.
std::optional<glm::vec3> survival_spawn(const eng::PhysicsWorld& world, const NavGrid& nav,
                                        std::span<const glm::vec3> markers,
                                        std::span<const glm::vec3> humans,
                                        std::span<const glm::vec3> enemies, std::uint32_t seed,
                                        const MoveConfig& movement = kMove);

struct Downed {
    std::uint16_t bleed_ticks = 0;
    std::uint16_t revive_ticks = 0;
    std::uint8_t reviver = kNoPlayer;
};

enum class ReviveResult { Waiting, Revived, BledOut };

// Start at Downed{kBleedTicks}. On each following tick, after combat, pass
// the same inputs to each casualty in slot order. One Use can help one ally.
// Zombies passes the per-player perk masks so Relay doubles the helper's progress.
ReviveResult advance_revive(Downed& down, glm::vec3 position, const Contestants& players,
                            std::array<Interaction, kMaxPlayers>& inputs,
                            std::span<const std::uint8_t> perks = {});

}  // namespace game
