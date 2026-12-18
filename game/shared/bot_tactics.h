#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

inline constexpr float kGunshotRange = 40.0f;

// A mode can override both the usual range preference and --bot-weapon.
inline std::optional<std::uint8_t> forced_bot_weapon(MatchMode mode, const Loadout& loadout) {
    // A duel bot keeps the round weapon it spawned holding.
    if (mode == MatchMode::GunGame || mode == MatchMode::Duel)
        return loadout.slot;
    if (mode == MatchMode::Oitc)
        return loadout.weapons[kPistolSlot].ammo > 0 ? kPistolSlot : kKnifeSlot;
    return std::nullopt;
}

// A sound is a point in time, never a handle to a hidden player.
struct BotMemory {
    std::optional<glm::vec3> noise;
    std::uint32_t heard_at = 0;
    std::optional<glm::vec3> last_seen;
    std::uint32_t seen_at = 0;
    std::optional<glm::vec3> cover;
    glm::vec3 peek{0.0f};
    std::uint32_t hid_at = 0;
    std::uint32_t peek_at = 0;
    std::uint32_t next_cover_check = 0;
};

inline std::optional<glm::vec3> retreat_goal(glm::vec3 position,
                                             std::span<const PickupSpawn> supplies,
                                             std::span<const std::uint16_t> timers,
                                             std::optional<glm::vec3> teammate) {
    auto best = teammate;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < supplies.size() && i < timers.size(); ++i) {
        const auto& supply = supplies[i];
        if (timers[i] != 0 ||
            (supply.kind != PickupKind::SmallHealth && supply.kind != PickupKind::LargeHealth))
            continue;
        const float distance = glm::distance(supply.position, position);
        if (distance < nearest) {
            best = supply.position;
            nearest = distance;
        }
    }
    return best;
}

inline bool needs_cover(float health, bool reloading, int threats) {
    return threats > 0 && (reloading || health < 75.0f || threats > 1);
}

enum class FlagDuty { Attack, Guard, Carry, Escort, Recover };

// Give one living bot the escort, then assign the closest two remaining
// bots to recovery. A player slot breaks equal-distance ties.
inline std::array<FlagDuty, kMaxPlayers> flag_duties(const ObjectiveState& state,
                                                     const Contestants& bots, Team side) {
    const auto& ours = state.flags[static_cast<std::size_t>(side)];
    const auto& theirs = state.flags[static_cast<std::size_t>(other_team(side))];
    std::array<FlagDuty, kMaxPlayers> duties{};
    const auto assign = [&](glm::vec3 point, FlagDuty duty) {
        float nearest = std::numeric_limits<float>::max();
        std::uint8_t best = kNoPlayer;
        for (std::uint8_t id = 0; id < bots.size(); ++id) {
            if (!bots[id].alive || bots[id].team != side || duties[id] != FlagDuty::Attack)
                continue;
            const float distance = glm::distance(point, bots[id].position);
            if (distance < nearest) {
                nearest = distance;
                best = id;
            }
        }
        if (best != kNoPlayer)
            duties[best] = duty;
    };
    if (theirs.carrier != kNoPlayer) {
        duties[theirs.carrier] = FlagDuty::Carry;
        assign(theirs.position, FlagDuty::Escort);
    }
    if (ours.status != FlagStatus::Home) {
        assign(ours.position, FlagDuty::Recover);
        assign(ours.position, FlagDuty::Recover);
    } else {
        int available = 0;
        for (std::uint8_t id = 0; id < bots.size(); ++id)
            if (bots[id].alive && bots[id].team == side && duties[id] == FlagDuty::Attack)
                ++available;
        if (available >= 3 || (available > 0 && theirs.carrier != kNoPlayer))
            assign(ours.position, FlagDuty::Guard);
    }
    return duties;
}

}  // namespace game
