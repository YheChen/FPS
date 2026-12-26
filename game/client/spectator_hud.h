#pragma once

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/client/mode_display.h"
#include "game/client/net_client.h"
#include "game/client/scoreboard.h"
#include "game/client/settings.h"
#include "game/client/spectator_view.h"
#include "game/client/ui.h"
#include "game/client/zombies_hud.h"
#include "game/shared/protocol.h"

namespace game {

inline void draw_spectator_hud(const NetClient& net, const SpectatorView& view,
                               const Settings& settings) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), screen.x / 900, screen.y / 420});
    if (s <= 0)
        return;
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto point = [&](float x, float y) { return ImVec2{x * s, y * s}; };
    const float cx = screen.x * 0.5f / s;
    const auto label = [&](float x, float y, float width, float size, ImU32 color,
                           std::string_view value) {
        const float measured = ui::measure(size * s, value, true).x;
        const float fit = std::min(1.0f, width * s / std::max(1.0f, measured));
        ui::text(draw, point(x, y), size * s * fit, color, value, {0.5f, 0.5f}, true);
    };

    // Keep the controls clear of the kill feed on the right and chat below.
    draw->AddRectFilled(point(16, 14), point(254, 110), ui::panel, 2 * s);
    draw->AddRectFilled(point(16, 14), point(19, 110), ui::accent);
    label(135, 30, 218, 19, ui::accent, "SPECTATING   /   30s DELAY");
    const auto scores =
        binding_name(settings.bindings[static_cast<std::size_t>(Action::Scoreboard)]);
    if (view.free()) {
        label(135, 54, 218, 16, ui::white, "WASD  Move      Mouse  Look");
        label(135, 74, 218, 16, ui::white, "Space  Up      Left Shift  Down");
        label(135, 94, 218, 16, ui::muted, std::format("F  Follow      {}  Scores", scores));
    } else {
        label(135, 54, 218, 16, ui::white, "V  View      F  Fly      Q / E  Cycle");
        label(135, 74, 218, 16, ui::white, "1-8 or Shift+1-8  Follow player");
        label(135, 94, 218, 16, ui::muted,
              std::format("{}  Scores      {}  Chat", scores,
                          binding_name(settings.bindings[static_cast<std::size_t>(Action::Chat)])));
    }
    draw->AddRectFilled(point(cx - 174, 14), point(cx + 174, 68), ui::panel, 2 * s);
    if (!net.has_snapshot()) {
        label(cx, 41, 320, 20, ui::white, "Waiting for the 30-second delay");
        return;
    }

    const auto mode = net.match_mode();
    const bool ladder = mode == MatchMode::GunGame;
    const bool wave = coop_mode(mode);
    const int seconds =
        mode == MatchMode::Search ? (net.round().ticks + 59) / 60 : net.match_seconds();
    auto timer = std::format("{:02}:{:02}", seconds / 60, seconds % 60);
    if (net.match_phase() == MatchPhase::Warmup)
        timer = "WARMUP";
    else if (mode == MatchMode::Oitc)
        timer = "LIVES";
    else if (ladder)
        timer = "RUNG";
    else if (mode == MatchMode::Zombies && net.economy().exfil_ticks)
        timer = zombies_ui::landing_clock(net.economy().exfil_ticks);
    else if (wave && !seconds)
        timer = mode == MatchMode::Zombies ? "ROUND" : "WAVE";
    label(cx, 31, 120, 25, ui::white, timer);
    label(cx, 55, 145, 15, ui::muted, mode_display(mode).heading);
    const auto id = view.follow();
    std::string left, right;
    if (mode == MatchMode::Oitc) {
        if (net.scores().contains(id))
            left = std::format("#{}   {}", id + 1, net.chamber_lives(id));
        right = std::format("{} LEFT", net.chamber_contenders());
    } else if (mode == MatchMode::Infected) {
        left = survivor_count(net.team_score(Team::A));
        right = std::format("{} INFECTED", net.team_score(Team::B));
    } else if (free_for_all(mode)) {
        std::uint16_t best = 0;
        for (const auto& [slot, stats] : net.scores()) {
            const auto score =
                ladder ? live_objective_score(mode, net.objectives(), slot) : stats.kills;
            if (id == slot)
                left = std::format("#{}   {}", id + 1, score);
            best = std::max(best, score);
        }
        right = std::format("BEST   {}", best);
    } else if (wave) {
        left = std::format("{}   {}", mode == MatchMode::Zombies ? "ROUND" : "WAVE",
                           net.team_score(Team::A));
        right = mode == MatchMode::Zombies && net.economy().exfil_ticks
                    ? "ESCAPE"
                    : std::format("{} LEFT", net.survival().remaining);
    } else {
        left = std::format("A   {}", net.team_score(Team::A));
        right = std::format("{}   B", net.team_score(Team::B));
    }
    label(cx - 122, 41, 90, 22, ui::accent, left);
    label(cx + 122, 41, 90, 22, ui::white, right);

    draw->AddRectFilled(point(cx - 174, 70), point(cx + 174, 110), ui::panel);
    if (const auto it = net.players().find(id); it != net.players().end()) {
        const auto& player = it->second;
        const auto status = player.alive
                                ? std::format("{} HP   /   {} ARMOR", player.health, player.armor)
                            : net.downed(id) ? "DOWNED"
                                             : "ELIMINATED";
        label(cx - 77, 90, 178, 19, ui::white,
              std::format("{}  {}", PlayerShortcut{id}.label(), player.name));
        label(cx + 92, 81, 144, 14, ui::muted,
              view.first_person() ? "FIRST PERSON" : "THIRD PERSON");
        label(cx + 92, 99, 144, 16, player.alive ? ui::accent : ui::danger, status);
        if (view.first_person())
            ui::draw_reticle(*draw, {screen.x * 0.5f, screen.y * 0.5f}, 5 * s, 1.0f, settings);
    } else {
        label(cx, 90, 316, 18, ui::white, view.free() ? "FREE CAMERA" : "Waiting for players");
    }
}

}  // namespace game
