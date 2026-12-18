#include "game/server/status.h"

#include <cstddef>
#include <format>
#include <string>
#include <string_view>

#include "game/server/server_game.h"
#include "game/server/stats_store.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/rating.h"

namespace game {
namespace {

// Return zero for a malformed sequence. Constraining the first continuation
// byte excludes overlong encodings, surrogate code points and values above
// U+10FFFF. Never consume an ASCII character following a malformed prefix.
std::size_t utf8_length(std::string_view text) {
    const auto first = static_cast<unsigned char>(text.front());
    if (first < 0xc2 || first > 0xf4)
        return 0;
    const std::size_t length = first < 0xe0 ? 2u : first < 0xf0 ? 3u : 4u;
    if (text.size() < length)
        return 0;
    for (std::size_t i = 1; i < length; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte < 0x80 || byte > 0xbf)
            return 0;
    }
    const auto second = static_cast<unsigned char>(text[1]);
    if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
        (first == 0xf0 && second < 0x90) || (first == 0xf4 && second > 0x8f))
        return 0;
    return length;
}

std::string_view phase_name(MatchPhase phase) {
    switch (phase) {
        case MatchPhase::Warmup:
            return "warmup";
        case MatchPhase::Playing:
            return "playing";
        case MatchPhase::Ended:
            return "ended";
    }
    return "unknown";
}

}  // namespace

std::string json_string(std::string_view text) {
    std::string result{"\""};
    while (!text.empty()) {
        const auto byte = static_cast<unsigned char>(text.front());
        std::size_t consumed = 1;
        if (byte < 0x20 || byte == 0x7f) {
            result += std::format("\\u{:04x}", byte);
        } else if (byte < 0x80) {
            if (byte == '"' || byte == '\\')
                result += '\\';
            result += text.front();
        } else if (const auto length = utf8_length(text)) {
            result += text.substr(0, length);
            consumed = length;
        } else {
            result += "\\ufffd";
        }
        text.remove_prefix(consumed);
    }
    result += '"';
    return result;
}

std::string ServerGame::status_json() const {
    // The same timers and team scores as the in-game scoreboard, including
    // warmup, Search rounds and the countdown to the next match.
    const auto state = match_state();
    std::string result = std::format(
        R"({{"map":{},"mode":"{}","phase":"{}","seconds_remaining":{},"team_scores":[{},{}],"players":[)",
        json_string(map_name_), match_mode_name(state.mode), phase_name(state.phase),
        state.seconds_remaining, state.score_a, state.score_b);
    for (const auto& player : players_) {
        if (!player)
            continue;
        if (result.back() != '[')
            result += ',';
        result += std::format(R"({{"name":{},"team":"{}","kills":{},"deaths":{},"bot":{}}})",
                              json_string(player->name), player->team == Team::A ? "A" : "B",
                              player->stats.kills, player->stats.deaths, player->is_bot);
    }
    result += std::format(R"(],"protocol":{}}})", kProtocolVersion);
    return result;
}

std::string leaderboard_json(const StatsStore& stats, MatchMode mode) {
    std::string result{"["};
    const auto rows = mode == MatchMode::Survival  ? stats.top_waves(kLeaderboardSize)
                      : mode == MatchMode::Zombies ? stats.top_rounds(kLeaderboardSize)
                                                   : stats.top(kLeaderboardSize);
    for (const auto& record : rows) {
        if (result.back() != '[')
            result += ',';
        result +=
            std::format(R"({{"name":{},"kills":{},"deaths":{},"matches":{})",
                        json_string(record.name), record.kills, record.deaths, record.matches);
        if (mode == MatchMode::Survival)
            result += std::format(R"(,"best_wave":{})", record.best_wave);
        if (mode == MatchMode::Zombies)
            result += std::format(R"(,"best_round":{})", record.best_round);
        result += '}';
    }
    result += ']';
    return result;
}

std::string ServerGame::leaderboard_json() const {
    return stats_ ? game::leaderboard_json(*stats_, mode()) : "[]";
}

std::string ratings_json(const StatsStore& stats) {
    std::string result{"["};
    for (const auto& record : stats.top_ratings(kLeaderboardSize)) {
        if (result.back() != '[')
            result += ',';
        result += std::format(R"({{"name":{},"tier":{}}})", json_string(record.name),
                              json_string(rank_name(rank_tier(record.rating))));
    }
    result += ']';
    return result;
}

std::string ServerGame::ratings_json() const {
    return stats_ ? game::ratings_json(*stats_) : "[]";
}

}  // namespace game
