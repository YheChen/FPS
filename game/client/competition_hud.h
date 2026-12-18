#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/client/net_client.h"
#include "game/shared/protocol.h"
#include "game/shared/series.h"

// The Session menu and the in-game prompts reflect the same acknowledged
// state. Never mark a player ready or remove a map on a local click.
namespace game::competition_ui {

inline bool ready(const NetClient& net, std::uint8_t id) {
    return (net.competition().ready & ready_bit(id)) != 0;
}

inline std::string ready_count(const NetClient& net) {
    int count = 0;
    int humans = 0;
    for (const auto& [id, player] : net.players()) {
        if (!player.bot && !player.name.empty()) {
            ++humans;
            if (ready(net, id))
                ++count;
        }
    }
    return std::format("{} / {} READY", count, humans);
}

inline std::string turn(const CompetitionStateMsg& state) {
    return std::format("TEAM {} TO {}", team_name(state.turn),
                       state.stage == SeriesStage::Ban ? "BAN" : "PICK");
}

inline std::string_view arena(std::string_view path) {
    if (path.starts_with("maps/"))
        path.remove_prefix(5);
    if (path.ends_with(".glb"))
        path.remove_suffix(4);
    return path;
}

inline std::string score(const CompetitionStateMsg& state) {
    return std::format("TEAM A   {}   /   {}   TEAM B", state.score[0], state.score[1]);
}

inline std::string pause_status(const CompetitionStateMsg& state) {
    const auto team = team_name(static_cast<Team>(state.pause_team));
    if (state.pause_ticks == 0)
        return std::format("TEAM {}   /   PAUSE AFTER ROUND", team);
    return std::format("TEAM {}   /   PAUSED   {}s", team, (state.pause_ticks + 59) / 60);
}

}  // namespace game::competition_ui
