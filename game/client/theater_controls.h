#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/platform/input.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"

namespace game {

struct RecentMatch {
    std::string id;
    std::string map;
    MatchMode mode = MatchMode::Tdm;
    std::uint32_t ticks = 0;
    bool playable = false;
};

inline constexpr std::size_t kMaxListingBytes = 64 * 1024;
std::optional<std::vector<RecentMatch>> parse_recent_matches(std::string_view json);

enum class ReplayView { First, Third, Free };
using ReplayNames = std::array<std::string, kMaxPlayers>;

struct TheaterControls {
    bool paused = false;
    float speed = 1.0f;
    int follow = 0;
    ReplayView view = ReplayView::First;
    // All positions are absolute server ticks, including on later matches
    // of the same server run. The playback loop clears seek on arrival.
    std::optional<std::uint32_t> seek;
    std::string error;

    void reset() { *this = {}; }
    void toggle(const Replay& replay, std::uint32_t tick);
    void cycle(const ReplayNames& names, int direction);
    void update(const Replay& replay, std::uint32_t tick, const ReplayNames& names,
                const eng::InputState& input);
};

std::uint32_t timeline_tick(const Replay& replay, float fraction);

}  // namespace game
