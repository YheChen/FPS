#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "game/shared/protocol.h"

namespace game {

constexpr bool series_mode(MatchMode mode) {
    return !free_for_all(mode) && mode != MatchMode::Survival && mode != MatchMode::Infected;
}

constexpr std::uint16_t ready_bit(std::uint8_t slot) {
    static_assert(kMaxPlayers <= 16);
    return slot < kMaxPlayers ? static_cast<std::uint16_t>(1u << slot) : std::uint16_t{0};
}

constexpr bool everyone_ready(std::uint16_t humans, std::uint16_t ready) {
    return humans != 0 && (ready & humans) == humans;
}

constexpr bool veto_in_progress(SeriesStage stage) {
    return stage == SeriesStage::Ban || stage == SeriesStage::Pick;
}

inline std::size_t remaining_maps(const CompetitionStateMsg& state) {
    return state.maps.size() - static_cast<std::size_t>(std::popcount(state.banned));
}

inline bool series_map_available(const CompetitionStateMsg& state, std::uint8_t map) {
    if (!veto_in_progress(state.stage) || map >= state.maps.size() || map >= kMaxSeriesMaps ||
        (state.banned & (1u << map)) != 0)
        return false;

    // Small rotations can still host a best of five. Exhaust the available
    // pool before repeating any pick, even on the second pass.
    const auto pool = remaining_maps(state);
    if (pool == 0)
        return false;
    const auto count = state.picks.size();
    for (auto i = count - count % pool; i < count; ++i)
        if (state.picks[i] == map)
            return false;
    return true;
}

// Team A starts. Keep alternating across the boundary between banning
// excess maps and choosing the order of the survivors.
inline bool choose_series_map(CompetitionStateMsg& state, std::uint8_t best_of, Team team,
                              std::uint8_t map) {
    if (state.turn != team || !series_map_available(state, map))
        return false;
    if (state.stage == SeriesStage::Ban) {
        state.banned |= static_cast<std::uint16_t>(1u << map);
        if (remaining_maps(state) == best_of)
            state.stage = SeriesStage::Pick;
    } else {
        state.picks.push_back(map);
        if (state.picks.size() == best_of)
            state.stage = SeriesStage::Playing;
    }
    state.turn = other_team(team);
    return true;
}

// Keep the completed map's index on the results screen. The next index
// equals the number of decisive maps, so a draw replays the same pick.
inline std::uint8_t next_series_index(const CompetitionStateMsg& state) {
    return static_cast<std::uint8_t>(state.score[0] + state.score[1]);
}

inline void score_series_map(CompetitionStateMsg& state, std::uint8_t winner) {
    if (state.stage != SeriesStage::Playing || winner >= state.score.size() ||
        next_series_index(state) != state.index)
        return;
    if (++state.score[winner] > state.picks.size() / 2)
        state.stage = SeriesStage::Finished;
}

inline bool spend_pause(CompetitionStateMsg& state, Team team) {
    auto& left = state.pauses[static_cast<std::size_t>(team)];
    if (state.pause_team != kNoPlayer || left == 0)
        return false;
    --left;
    return true;
}

}  // namespace game
