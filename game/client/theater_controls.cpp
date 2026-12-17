#include "game/client/theater_controls.h"

#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "game/shared/objectives.h"
#include "game/shared/player_movement.h"

namespace game {

std::optional<std::vector<RecentMatch>> parse_recent_matches(std::string_view json) {
    if (json.empty() || json.size() > kMaxListingBytes)
        return std::nullopt;
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
    auto* root = yyjson_doc_get_root(doc.get());
    if (!yyjson_is_arr(root) || yyjson_arr_size(root) > 20)
        return std::nullopt;
    std::vector<RecentMatch> result;
    auto entries = yyjson_arr_iter_with(root);
    while (auto* entry = yyjson_arr_iter_next(&entries)) {
        const auto field = [entry](const char* name) {
            auto* v = yyjson_obj_get(entry, name);
            return yyjson_is_str(v) ? std::string_view(yyjson_get_str(v), yyjson_get_len(v))
                                    : std::string_view{};
        };
        const auto id = field("id");
        auto* playable = yyjson_obj_get(entry, "playable");
        // This value becomes a path segment on the next request.
        if (id.size() != 13 || id.find_first_not_of("0123456789") != id.npos ||
            !yyjson_is_bool(playable) ||
            std::any_of(result.begin(), result.end(), [id](const auto& m) { return id == m.id; }))
            return std::nullopt;
        RecentMatch match;
        match.id = id;
        if (yyjson_get_bool(playable)) {
            const auto map = field("map");
            auto* ticks = yyjson_obj_get(entry, "ticks");
            auto mode = match_mode_from_name(field("mode"));
            if (mode && valid_replay_map(map) && yyjson_is_uint(ticks) &&
                yyjson_get_uint(ticks) <= kMaxReplayTicks) {
                match.map = map;
                match.mode = *mode;
                match.ticks = static_cast<std::uint32_t>(yyjson_get_uint(ticks));
                match.playable = true;
            }
        }
        result.push_back(std::move(match));
    }
    return result;
}

std::uint32_t timeline_tick(const Replay& replay, float fraction) {
    const auto duration = static_cast<float>(replay.end_tick - replay.start_tick);
    return replay.start_tick +
           static_cast<std::uint32_t>(std::round(duration * std::clamp(fraction, 0.0f, 1.0f)));
}

void TheaterControls::toggle(const Replay& replay, std::uint32_t tick) {
    if (!seek && tick == replay.end_tick) {
        seek = replay.start_tick;
        paused = false;
    } else {
        paused = !paused;
    }
}

void TheaterControls::cycle(const ReplayNames& names, int direction) {
    for (int i = 0; i < kMaxPlayers; ++i) {
        follow = (follow + kMaxPlayers + direction) % kMaxPlayers;
        if (!names[static_cast<std::size_t>(follow)].empty())
            break;
    }
}

void TheaterControls::update(const Replay& replay, std::uint32_t tick, const ReplayNames& names,
                             const eng::InputState& input) {
    using eng::Key;
    if (names[static_cast<std::size_t>(follow)].empty() && !seek)
        cycle(names, 1);
    if (input.was_pressed(Key::Space))
        toggle(replay, tick);
    if (input.was_pressed(Key::Num1))
        view = ReplayView::First;
    if (input.was_pressed(Key::Num2))
        view = ReplayView::Third;
    if (input.was_pressed(Key::Num3))
        view = ReplayView::Free;
    if (view != ReplayView::Free) {
        if (input.was_pressed(Key::Q))
            cycle(names, -1);
        if (input.was_pressed(Key::E))
            cycle(names, 1);
    }
    if (input.was_pressed(Key::Up))
        speed = std::min(speed * 2, 4.0f);
    if (input.was_pressed(Key::Down))
        speed = std::max(speed * 0.5f, 0.25f);

    // Repeated keys advance from the requested position even while the
    // simulation is still catching up to an earlier request.
    const auto from = seek.value_or(tick);
    constexpr auto jump = static_cast<std::uint32_t>(5 * kTickRate);
    if (input.was_pressed(Key::Left))
        seek = from - std::min(jump, from - replay.start_tick);
    if (input.was_pressed(Key::Right))
        seek = from + std::min(jump, replay.end_tick - from);
}

}  // namespace game
