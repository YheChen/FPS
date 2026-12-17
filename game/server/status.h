#pragma once

#include <string>
#include <string_view>

namespace game {

class StatsStore;

// Includes the surrounding quotes. Accepts arbitrary bytes from the wire or disk.
std::string json_string(std::string_view text);
std::string leaderboard_json(const StatsStore& stats);

}  // namespace game
