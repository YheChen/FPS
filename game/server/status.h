#pragma once

#include <string>
#include <string_view>

#include "game/shared/protocol.h"

namespace game {

class StatsStore;

// Includes the surrounding quotes. Accepts arbitrary bytes from the wire or disk.
std::string json_string(std::string_view text);
std::string leaderboard_json(const StatsStore& stats, MatchMode mode = MatchMode::Tdm);
std::string ratings_json(const StatsStore& stats);

}  // namespace game
