#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include <glm/glm.hpp>

#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

// Duel (M104): a private 1v1 played in rounds, like an aim-map match.
//
// Each round both players spawn at opposite ends of the arena holding the
// same weapon, wait out a short freeze, and fight with one life each. The
// survivor takes the round; a simultaneous death or the clock running out
// scores nothing. First to seven.
//
// Pure and header-only so the round flow is unit-tested without a server.
// The server owns one RoundView and advances it once per tick, after all
// movement and combat, exactly as Search does.
namespace game {

inline constexpr std::uint16_t kDuelRoundsToWin = default_score_limit(MatchMode::Duel);
inline constexpr std::uint16_t kDuelFreezeTicks = 3 * 60;
inline constexpr std::uint16_t kDuelRoundTicks = 60 * 60;
inline constexpr std::uint16_t kDuelResultTicks = 3 * 60;

// The round's weapon, cycling from a pistol opener through every gun. Both
// players always get the same one, so a round is decided by aim rather than
// by who found the better pickup. The rocket launcher is left out: splash
// damage turns a 1v1 into a coin toss.
inline constexpr std::array<std::uint8_t, 6> kDuelWeapons{kPistolSlot, kRifleSlot,   kSniperSlot,
                                                          kSmgSlot,    kShotgunSlot, kLmgSlot};

constexpr std::uint8_t duel_weapon(std::uint8_t round, std::uint8_t allowed = 0xff) {
    const std::size_t index = round == 0 ? 0u : static_cast<std::size_t>(round - 1);
    if (allowed == 0xff)
        return kDuelWeapons[index % kDuelWeapons.size()];
    // Preserve the normal order of the guns that remain. A host may also
    // explicitly choose a knife or launcher duel.
    std::array<std::uint8_t, kMaxWeapons> cycle{};
    std::size_t count = 0;
    for (const auto slot : kDuelWeapons)
        if (owns_weapon(allowed, slot))
            cycle[count++] = slot;
    for (const auto slot : {kKnifeSlot, kRocketSlot})
        if (owns_weapon(allowed, slot))
            cycle[count++] = slot;
    return count ? cycle[index % count] : kPistolSlot;
}

// The round weapon plus a knife and the pistol as a sidearm.
constexpr std::uint8_t duel_owned(std::uint8_t weapon) {
    return static_cast<std::uint8_t>((1u << weapon) | (1u << kKnifeSlot) | (1u << kPistolSlot));
}

constexpr bool duel_finished(std::uint16_t a, std::uint16_t b, std::uint16_t score_limit = 0) {
    const auto goal = score_limit ? score_limit : kDuelRoundsToWin;
    return a >= goal || b >= goal;
}

// Only an elimination with a survivor is worth a point.
constexpr bool duel_scored(const RoundView& round) {
    return round.phase == RoundPhase::Result && round.reason == RoundReason::Elimination;
}

// Round numbers saturate rather than wrap: draws can, in principle, keep a
// match going forever, and the snapshot validator rejects round zero.
constexpr std::uint8_t next_duel_round(std::uint8_t number) {
    return number >= 254 ? std::uint8_t{254} : static_cast<std::uint8_t>(number + 1);
}

// The two spawns furthest apart: the ends of every duel. The server seats one
// player at each, and each client turns its player to face the other end.
inline std::optional<std::pair<glm::vec3, glm::vec3>> duel_starts(
    std::span<const glm::vec3> spawns) {
    if (spawns.size() < 2)
        return std::nullopt;
    std::pair<glm::vec3, glm::vec3> best{spawns[0], spawns[1]};
    float distance = -1.0f;
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        for (std::size_t j = i + 1; j < spawns.size(); ++j) {
            const float d = glm::distance(spawns[i], spawns[j]);
            if (d > distance) {
                distance = d;
                best = {spawns[i], spawns[j]};
            }
        }
    }
    return best;
}

// Where a player spawned at `position` should look: the far end. Picks the
// nearer end as "here", so it needs neither the round number nor the team.
inline std::optional<glm::vec3> duel_facing(std::span<const glm::vec3> spawns,
                                            const glm::vec3& position) {
    const auto starts = duel_starts(spawns);
    if (!starts)
        return std::nullopt;
    const bool at_first =
        glm::distance(position, starts->first) <= glm::distance(position, starts->second);
    return at_first ? starts->second : starts->first;
}

inline void start_duel_round(RoundView& round, std::uint8_t number) {
    round = {};
    round.number = number == 0 ? std::uint8_t{1} : number;
    // Not meaningful in a duel, but the snapshot validator checks it.
    round.attackers = round_attackers(round.number);
    round.phase = RoundPhase::Buy;
    round.ticks = kDuelFreezeTicks;
}

// Called once per tick after damage. The freeze holds until both sides have
// somebody alive, so a lobby waiting for its second player never starts.
inline void advance_duel(RoundView& round, const Contestants& players) {
    if (round.phase == RoundPhase::Result) {
        if (round.ticks > 0)
            --round.ticks;
        return;
    }

    bool alive_a = false;
    bool alive_b = false;
    for (const auto& player : players) {
        if (!player.alive)
            continue;
        (player.team == Team::A ? alive_a : alive_b) = true;
    }

    if (round.phase == RoundPhase::Buy) {
        if (alive_a && alive_b && round.ticks > 0 && --round.ticks == 0) {
            round.phase = RoundPhase::Live;
            round.ticks = kDuelRoundTicks;
        }
        return;
    }

    const auto finish = [&](RoundReason reason, Team winner) {
        round.phase = RoundPhase::Result;
        round.reason = reason;
        round.winner = winner;
        round.ticks = kDuelResultTicks;
    };
    if (!alive_a && !alive_b) {
        finish(RoundReason::Draw, Team::A);
    } else if (!alive_a || !alive_b) {
        finish(RoundReason::Elimination, alive_a ? Team::A : Team::B);
    } else if (round.ticks == 0 || --round.ticks == 0) {
        finish(RoundReason::Timeout, Team::A);
    }
}

}  // namespace game
