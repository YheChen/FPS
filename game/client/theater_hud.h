#pragma once

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <format>
#include <string>
#include <string_view>

#include "game/client/match_panels.h"
#include "game/client/mode_display.h"
#include "game/client/settings.h"
#include "game/client/theater.h"
#include "game/client/ui.h"
#include "game/client/zombies_hud.h"
#include "game/server/match_replay.h"
#include "game/shared/party.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// Replay has no local player. Use the authoritative state at the cursor for
// both the observer's score strip and the followed player's equipment.
inline void draw_theater_hud(const MatchReplay& player, const Theater& theater,
                             const std::deque<KillFeedEntry>& feed, const Settings& settings = {}) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), screen.x / 824, screen.y / 480});
    if (s <= 0)
        return;
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto score = player.score();
    const auto id =
        theater.view == ReplayView::Free ? kNoPlayer : static_cast<std::uint8_t>(theater.follow);
    const auto actor = player.actor(id);
    const ImVec2 center{screen.x * 0.5f, screen.y * 0.5f};
    const auto at = [&](float x, float y) { return ImVec2{center.x + x * s, y * s}; };
    constexpr ImVec2 middle{0.5f, 0.5f};
    draw->AddRectFilled(at(-190, 14), at(190, 70), ui::panel, 2 * s);
    const bool ladder = score.mode == MatchMode::GunGame;
    const bool wave = coop_mode(score.mode);
    const auto seconds = score.seconds_remaining;
    auto timer = std::format("{:02}:{:02}", seconds / 60, seconds % 60);
    if (score.phase == MatchPhase::Ended)
        timer = "FINAL";
    else if (score.phase == MatchPhase::Warmup)
        timer = "WARMUP";
    else if (score.mode == MatchMode::Oitc)
        timer = "LIVES";
    else if (ladder)
        timer = "RUNG";
    else if (score.mode == MatchMode::Zombies && player.game().economy().exfil_ticks)
        timer = zombies_ui::landing_clock(player.game().economy().exfil_ticks);
    else if (wave && !seconds)
        timer = "LIVE";
    ui::text(draw, at(0, 31), 25 * s, ui::white, timer, middle, true);
    ui::text(draw, at(0, 56), 15 * s, ui::muted, mode_display(score.mode).heading, middle, true);

    const auto side = [&](float x, std::string_view label, ImU32 color) {
        ui::text(draw, at(x, 42), 22 * s, color, label, middle, true);
    };
    if (score.mode == MatchMode::Oitc) {
        int contenders = 0;
        for (std::uint8_t slot = 0; slot < kMaxPlayers; ++slot) {
            const auto entry = player.actor(slot);
            if (entry.active && lives_left(entry.stats.deaths))
                ++contenders;
        }
        if (actor.active)
            side(-130, std::format("#{}   {}", id + 1, lives_left(actor.stats.deaths)), ui::accent);
        side(130, std::format("{} LEFT", contenders), ui::white);
    } else if (score.mode == MatchMode::Infected) {
        ui::text(draw, at(-130, 42), 16 * s, ui::accent, survivor_count(score.score_a), middle,
                 true);
        ui::text(draw, at(130, 42), 16 * s, ui::white, std::format("{} INFECTED", score.score_b),
                 middle, true);
    } else if (free_for_all(score.mode)) {
        const auto points = [&](std::uint8_t slot, const ReplayActor& entry) {
            return ladder ? live_objective_score(score.mode, player.objectives(), slot)
                          : entry.stats.kills;
        };
        std::uint16_t best = 0;
        for (std::uint8_t slot = 0; slot < kMaxPlayers; ++slot) {
            const auto entry = player.actor(slot);
            if (entry.active)
                best = std::max(best, points(slot, entry));
        }
        if (actor.active)
            side(-130, std::format("#{}   {}", id + 1, points(id, actor)), ui::accent);
        side(130, std::format("BEST   {}", best), ui::white);
    } else if (wave) {
        side(-130,
             std::format("{}   {}", score.mode == MatchMode::Zombies ? "ROUND" : "WAVE",
                         score.score_a),
             ui::accent);
        if (score.mode == MatchMode::Zombies && player.game().economy().exfil_ticks)
            side(130, "ESCAPE", ui::accent);
        else if (actor.active)
            side(130, std::format("KILLS   {}", actor.stats.kills), ui::white);
    } else {
        side(-130, std::format("A   {}", score.score_a), ui::accent);
        side(130, std::format("{}   B", score.score_b), ui::white);
    }

    if (actor.active) {
        const auto& kit = actor.loadout;
        const auto& gun = kit.weapons[kit.slot];
        const auto ammo = gun.reloading()          ? "RELOADING"
                          : kit.slot == kKnifeSlot ? "MELEE"
                                                   : std::to_string(gun.ammo);
        const auto status =
            actor.alive ? std::format("{:.0f} HP    /    {:.0f} ARMOR    /    {}  {}",
                                      std::ceil(actor.health.current),
                                      std::ceil(actor.health.armor), kWeaponNames[kit.slot], ammo)
                        : std::format("ELIMINATED    /    {} KILLS    /    {} DEATHS",
                                      actor.stats.kills, actor.stats.deaths);
        draw->AddRectFilled(at(-190, 72), at(190, 104), ui::panel);
        ui::text(draw, at(0, 88), 18 * s, actor.alive ? ui::white : ui::danger, status, middle,
                 true);
        if (actor.alive && theater.view == ReplayView::First)
            ui::draw_reticle(*draw, center, 5 * s, 1.0f, settings);
    }

    // Entries keep the names they had at the event, even if a player left
    // or a different player took the slot before the next frame.
    const float right = screen.x - 16 * s;
    const float limit = std::min(390 * s, right - center.x - 198 * s);
    float y = 14 * s;
    for (const auto& event : feed) {
        if (event.ttl <= 0)
            continue;
        if (y + 30 * s > screen.y - 150 * s)
            break;
        const auto message =
            !event.announcement.empty() ? event.announcement
            : event.killer == kNoPlayer
                ? event.victim_name + " died"
                : std::format("{}  {}  {}", event.killer_name,
                              event.headshot ? "HEADSHOT" : "killed", event.victim_name);
        const auto color = !event.announcement.empty() || event.killer == id ? ui::accent
                           : event.victim == id                              ? ui::danger
                                                                             : ui::white;
        const float width = ui::measure(17 * s, message).x;
        const float fit = std::min(1.0f, (limit - 24 * s) / std::max(1.0f, width));
        draw->AddRectFilled({right - width * fit - 24 * s, y}, {right, y + 30 * s}, ui::panel);
        ui::text(draw, {right - 12 * s, y + 15 * s}, 17 * s * fit, color, message, {1, 0.5f});
        y += 34 * s;
    }
}

}  // namespace game
