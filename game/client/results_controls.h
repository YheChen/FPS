#pragma once

#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string_view>
#include "engine/platform/input.h"
#include "game/client/net_client.h"
#include "game/client/results.h"
#include "game/client/results_actions.h"
#include "game/client/ui.h"

namespace game {
inline ResultsAction draw_results_controls(NetClient& net, const eng::InputState& input, bool local,
                                           bool can_replay, bool enabled, bool controller,
                                           bool touch) {
    if (net.spectator() || net.match_phase() != MatchPhase::Ended || !net.summary())
        return ResultsAction::None;
    const auto display = ImGui::GetIO().DisplaySize;
    const bool series =
        net.competition().stage != SeriesStage::Off || (!local && net.room_settings().best_of);
    const auto layout = results_layout(display.x, display.y, ui::scale(),
                                       net.summary()->rows.size(), false, series);
    const float s = layout.scale;
    if (s <= 0)
        return ResultsAction::None;
    const auto& choices = net.vote_choices();
    const auto humans = std::count_if(net.players().begin(), net.players().end(),
                                      [](const auto& entry) { return !entry.second.bot; });
    const bool can_start = net.room_owner() && (net.in_party() || humans == 1);
    const auto actions = results_actions(local, can_start, net.in_party(), net.party().in_lobby,
                                         series, choices, net.server_map(), net.match_mode());
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto point = [&](float x, float y) { return ImVec2{layout.x + x * s, layout.y + y * s}; };
    const auto contains = [](ImVec2 lo, ImVec2 hi, ImVec2 p) {
        return p.x >= lo.x && p.y >= lo.y && p.x < hi.x && p.y < hi.y;
    };
    const auto mouse = ImGui::GetIO().MousePos;
    const auto clicked = [&](ImVec2 lo, ImVec2 hi) {
        if (!enabled)
            return false;
        if (input.was_pressed(eng::MouseButton::Left) && contains(lo, hi, mouse))
            return true;
        return std::any_of(input.fingers().begin(), input.fingers().end(), [&](const auto& event) {
            return event.phase == eng::FingerPhase::Down &&
                   contains(lo, hi, {event.x * display.x, event.y * display.y});
        });
    };
    if (!series && !net.party().in_lobby) {
        for (std::size_t i = 0; i < choices.size(); ++i) {
            const float x = 22 + 308 * static_cast<float>(i);
            const auto lo = point(x, layout.vote + 20);
            const auto hi = point(x + 300, layout.vote + 90);
            if (contains(lo, hi, mouse))
                draw->AddRect(lo, hi, ui::accent);
            if (clicked(lo, hi)) {
                net.cast_vote(static_cast<std::uint8_t>(i));
                return ResultsAction::None;
            }
        }
    }
    const auto button = [&](float x, ResultsAction action, std::string_view label,
                            std::string_view shortcut, eng::PadButton pad) {
        if (action == ResultsAction::None)
            return false;
        const float y = layout.height - 54;
        const auto lo = point(x, y), hi = point(x + 300, y + 42);
        const bool hover = enabled && contains(lo, hi, mouse);
        const bool primary = action == actions.rematch || hover;
        draw->AddRectFilled(lo, hi, primary ? ui::accent : ui::ink, 3 * s);
        draw->AddRect(lo, hi, hover ? ui::white : ui::accent, 3 * s);
        const auto caption = controller && !touch ? std::format("[{}]  {}", shortcut, label)
                                                  : std::format("{}", label);
        const float font =
            19 * s * std::min(1.0f, 276 * s / std::max(1.0f, ui::measure(19 * s, caption, true).x));
        ui::text(draw, point(x + 150, y + 21), font, primary ? ui::ink : ui::white, caption,
                 {0.5f, 0.5f}, true);
        return (enabled && input.was_pressed(pad)) || clicked(lo, hi);
    };
    if (can_replay && button(22, ResultsAction::Replay, "REPLAY HIGHLIGHT", "X", eng::PadButton::X))
        return ResultsAction::Replay;
    if (button(330, actions.rematch, actions.vote ? "VOTE REMATCH" : "REMATCH", "Y",
               eng::PadButton::Y)) {
        if (actions.vote)
            net.cast_vote(*actions.vote);
        return actions.rematch;
    }
    const auto label = actions.lobby == ResultsAction::PartyLobby  ? "LOBBY WITH PARTY"
                       : actions.lobby == ResultsAction::OpenParty ? "PARTY ROOM"
                                                                   : "RETURN TO LOBBY";
    if (button(638, actions.lobby, label, "B", eng::PadButton::B))
        return actions.lobby;
    return ResultsAction::None;
}
}  // namespace game
