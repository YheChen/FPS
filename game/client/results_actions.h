#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include "game/shared/protocol.h"

namespace game {
enum class ResultsAction {
    None,
    Replay,
    RestartLocal,
    RestartRoom,
    VoteRematch,
    OpenParty,
    PartyLobby,
    Leave
};

struct ResultsActions {
    ResultsAction rematch = ResultsAction::None;
    ResultsAction lobby = ResultsAction::Leave;
    std::optional<std::uint8_t> vote;
};

// Offer the same map AND mode in public play. A party guest can visit
// their roster without sending a disconnect or forcing a host decision.
inline ResultsActions results_actions(bool local, bool host, bool party, bool in_lobby, bool series,
                                      std::span<const VoteChoice> choices, std::string_view map,
                                      MatchMode mode) {
    ResultsActions actions;
    if (party)
        actions.lobby =
            host && !in_lobby && !series ? ResultsAction::PartyLobby : ResultsAction::OpenParty;
    if (series)
        return actions;
    if (local)
        actions.rematch = ResultsAction::RestartLocal;
    else if (host)
        actions.rematch = ResultsAction::RestartRoom;
    else {
        for (std::size_t i = 0; i < choices.size(); ++i) {
            if (choices[i].map == map && choices[i].mode == mode) {
                actions.rematch = ResultsAction::VoteRematch;
                actions.vote = static_cast<std::uint8_t>(i);
                break;
            }
        }
    }
    return actions;
}
}  // namespace game
