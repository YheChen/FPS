#pragma once

#include <imgui.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "engine/physics/physics_world.h"
#include "game/client/hud_bindings.h"
#include "game/client/hud_layout.h"
#include "game/client/net_client.h"
#include "game/client/search_hud.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/client/zombie_hazards.h"
#include "game/client/zombies_hud.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/survival.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"

namespace game {

// Share the boss warning with spectators and bled-out players. Keep it
// below the space reserved for a revive, even while the target changes.
inline void draw_zombie_hazards(const NetClient& net, glm::vec3 feet, float yaw,
                                const Settings& settings, bool touch) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const auto hud = hud_layout({screen.x, screen.y}, ui::scale(), settings, touch);
    const float s = hud.score_scale;
    if (s <= 0.0f)
        return;
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto& boss = net.zombie_boss();
    if (boss.serial) {
        const auto info = zombies_ui::boss_bar(boss);
        const search_ui::Panel bar{
            draw, {hud.objectives.center(), hud.objectives.bottom() + 4 * s}, s};
        const ImU32 color = info.open ? IM_COL32(65, 250, 221, 255) : IM_COL32(255, 116, 78, 255);
        bar.box(-174, 0, 348, 36, ui::panel);
        ui::text(draw, bar.point(-160, 15), 18 * s, color, "BOSS", {0, 0.5f}, true);
        ui::text(draw, bar.point(0, 15), 16 * s, ui::white, info.warning, {0.5f, 0.5f}, true);
        ui::text(draw, bar.point(160, 15), 16 * s, color,
                 std::format("{}%", (boss.health + 9) / 10), {1, 0.5f}, true);
        bar.box(-174, 31, 348 * info.fill, 5, color);
    }

    // When there is a nearby pool show its extent relative to the player,
    // including pools behind them. Ignore acid on the loft overhead.
    const float radius = 52 * s;
    const ImVec2 at{70 * s, (screen.x < 660 * s ? 222.0f : 77.0f) * s};
    constexpr ImU32 green = IM_COL32(186, 248, 60, 255);
    const float scale = radius / (zombies_ui::kAcidRange + kAcidRadius);
    bool visible = false;
    for (const auto& patch : net.acid()) {
        const auto offset = zombies_ui::acid_blip(patch, feet, yaw);
        if (!offset)
            continue;
        if (!visible) {
            draw->AddCircleFilled(at, radius, ui::panel, 36);
            draw->AddCircle(at, radius, green, 36);
            visible = true;
        }
        const ImVec2 center{at.x + scale * offset->x, at.y + scale * offset->y};
        draw->AddCircleFilled(center, kAcidRadius * scale, IM_COL32(186, 248, 60, 138), 20);
        draw->AddCircle(center, kAcidRadius * scale, green, 20);
    }
    if (visible) {
        draw->AddTriangleFilled({at.x, at.y - 6 * s}, {at.x - 4 * s, at.y + 4 * s},
                                {at.x + 4 * s, at.y + 4 * s}, ui::white);
        ui::text(draw, {at.x, at.y + 36 * s}, 13 * s, ui::white, "ACID", {0.5f, 0.5f}, true);
    }
}

inline void draw_survival_hud(const NetClient& net, std::uint8_t watching, const Settings& settings,
                              bool touch, bool gamepad, const MapMarkers& map,
                              const eng::PhysicsWorld& world, const PlayerState& player,
                              glm::vec3 forward, const Loadout& loadout, const Arsenal& arsenal) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const auto hud = hud_layout({screen.x, screen.y}, ui::scale(), settings, touch);
    const float s = hud.score_scale;
    if (s <= 0 || !coop_mode(net.objectives().mode))
        return;
    const bool zombies = net.objectives().mode == MatchMode::Zombies;
    const auto& wave = net.survival();
    auto* draw = ImGui::GetBackgroundDrawList();
    const search_ui::Panel bar{draw, {hud.objectives.center(), hud.objectives.y}, s};
    const auto label = [&](float x, float y, float size, float width, ImU32 tint,
                           std::string_view text) {
        const float measured = ui::measure(size * s, text, true).x;
        const float fit = std::min(1.0f, width * s / std::max(1.0f, measured));
        ui::text(draw, bar.point(x, y), size * s * fit, tint, text, {0.5f, 0.5f}, true);
    };
    bar.box(-174, 0, 348, 52, ui::panel);
    bar.box(-174, 0, 4, 52, ui::accent);
    const auto number = net.team_score(Team::A);
    std::size_t team = 0;
    bool joining = false;
    if (zombies) {
        for (const auto& [id, member] : net.players()) {
            if (member.team != Team::A)
                continue;
            const auto score = net.scores().find(id);
            const auto deaths =
                score == net.scores().end() ? std::uint16_t{0} : score->second.deaths;
            if (zombies_ui::joining_next_round(member.alive, net.downed(id), deaths)) {
                if (id == net.my_id())
                    joining = true;
            } else {
                ++team;
            }
        }
        const auto ticks = net.economy().exfil_ticks;
        const auto top = ticks
                             ? zombies_ui::escape_bar(number, ticks, map, player.position, forward,
                                                      net.self_alive() || net.downed(net.my_id()))
                             : zombies_ui::top_bar(number, wave, team);
        label(-115, 26, 24, 98, ui::accent, top.round);
        const bool resting = top.left.empty();
        label(resting ? 48.0f : 0.0f, 16, resting ? 20.0f : 18.0f, resting ? 215.0f : 112.0f,
              ui::white, top.status);
        label(resting ? 48.0f : 0.0f, 37, 14, resting ? 215.0f : 112.0f, ui::muted, top.detail);
        if (!resting)
            label(115, 26, 24, 100, top.alert ? ui::danger : ui::white, top.left);
        bar.box(-174, 52, 348.0f * top.fill, 3, top.alert ? ui::danger : ui::accent);
    } else {
        label(-115, 26, 24, 98, ui::accent, std::format("WAVE {}", number));
    }
    // Zombies has no shop: its break is a countdown, and the revive prompt
    // below is shared.
    if (!zombies && net.buy_phase()) {
        const int ticks = wave.break_ticks ? wave.break_ticks : net.match_seconds() * 60;
        label(48, 16, 20, 215, ui::white,
              std::format("CLEARED   /   NEXT IN {}s", (ticks + 59) / 60));
        const bool next_boss = (number + 1) % 5 == 0;
        label(48, 37, 15, 215, next_boss ? ui::danger : ui::muted,
              std::format("{} {}   /   {} ARMOR", next_boss ? "BOSS WAVE" : "WAVE", number + 1,
                          net.self_armor()));
        bar.box(-174, 52, 348.0f * static_cast<float>(ticks) / kSurvivalBreakTicks, 3, ui::accent);
        return;
    }

    if (!zombies) {
        const bool boss_wave = number != 0 && number % 5 == 0;
        label(0, 16, 18, 112, boss_wave ? ui::danger : ui::white,
              boss_wave ? "BOSS WAVE" : "SURVIVAL");
        label(0, 37, 14, 112, ui::muted,
              std::format("${}   /   {} ARMOR", net.money(), net.self_armor()));
        const auto total = survival_wave_size(number);
        const auto remaining = wave.wave == number ? wave.remaining : total;
        label(115, 26, 24, 100, ui::white, std::format("{} LEFT", remaining));
        if (total)
            bar.box(-174, 52, 348.0f * remaining / total, 3, ui::accent);
    }

    // Use the same feet-to-feet range and slot ordering as the server.
    // A second ally may be holding Use, so report progress on the casualty.
    const auto me = net.my_id();
    auto target = kNoPlayer;
    if (!net.self_alive()) {
        if (const auto it = net.players().find(watching); it != net.players().end()) {
            const float y = (screen.y - hud.objectives.y) / s - 59;
            bar.box(-174, y, 348, 32, ui::panel);
            label(0, y + 16, 17, 320, ui::white,
                  std::format("WATCHING   {}   /   {} HP", it->second.name, it->second.health));
        }
        if (!net.downed(me)) {
            if (zombies && net.economy().exfil_ticks)
                return;
            bar.box(-174, 58, 348, joining ? 48.0f : 28.0f, ui::panel);
            label(0, 72, 16, 328, ui::accent,
                  zombies ? zombies_ui::out_line(joining) : "OUT   /   REJOIN NEXT WAVE");
            if (joining)
                label(0, 92, 15, 328, ui::white, "You start with the team's lowest point total.");
            return;
        }
        target = me;
    } else if (const auto self = net.players().find(me); self != net.players().end()) {
        for (const auto& [id, ally] : net.players()) {
            if (id == me || !net.downed(id) || !ally.seen_in_snapshot || !net.same_team(id))
                continue;
            if (glm::distance(self->second.position, ally.position) <= kReviveRadius) {
                target = id;
                break;
            }
        }
    }
    if (target == kNoPlayer && !zombies)
        return;
    const auto key = HudBindings{settings, touch, gamepad}.use();
    // A nearby casualty has first claim on Use, as on the server.
    if (target == kNoPlayer) {
        if (me >= kMaxPlayers || !net.self_alive())
            return;
        const auto& economy = net.economy();
        const auto points = economy.points[me];
        const auto machines = zombies_ui::machine_line(map, economy);
        const auto perks = zombies_ui::perk_line(loadout);
        if (machines.empty()) {
            bar.box(-78, 58, 156, 28, ui::panel);
            label(0, 72, 17, 144, search_ui::kGold, std::format("{} POINTS", points));
        } else {
            bar.box(-174, 58, 348, 28, ui::panel);
            label(-115, 72, 16, 105, search_ui::kGold, std::format("{} PTS", points));
            label(55, 72, 15, 218, ui::white, machines);
            if (!perks.empty()) {
                bar.box(-174, 86, 348, 22, ui::panel);
                label(0, 96, 15, 328, ui::accent, perks);
            }
        }
        const auto item =
            zombie_target(map, economy, player.position, forward, eye_height_for(player));
        if (!zombie_sight(world, player.position, item))
            return;
        const auto prompt =
            zombies_ui::use_prompt(key, map, item, economy, points, loadout, arsenal,
                                   net.rules().weapons, gamepad && !touch, number);
        if (!prompt.text.empty()) {
            const float y = (screen.y * 0.60f - hud.objectives.y) / s + 13;
            const float width =
                std::min(400.0f, 38.0f + ui::measure(19 * s, prompt.text, true).x / s);
            bar.box(-width * 0.5f, y, width, 36, search_ui::kPanel);
            bar.box(-width * 0.5f, y, 4, 36, prompt.unavailable ? ui::danger : search_ui::kGold);
            label(0, y + 18, 19, width - 24, prompt.unavailable ? search_ui::kRed : ui::white,
                  prompt.text);
        }
        return;
    }
    const int seconds = (wave.bleed_ticks[target] + 59) / 60;
    const auto ticks = wave.revive_ticks[target];
    bar.box(-174, 58, 348, 47, ui::panel);
    if (zombies && team == 1 && target == me) {
        label(0, 70, 17, 325, ui::accent,
              std::format("SELF-REVIVE   {}%", 100 * ticks / kReviveTicks));
        label(0, 92, 16, 325, ui::white, "ONCE PER SOLO RUN");
        bar.box(-174, 105, 348.0f * ticks / kReviveTicks, 4, ui::accent);
        return;
    }
    label(0, 70, 17, 325, ui::danger,
          std::format("{}   /   BLEED OUT IN {}s",
                      target == me ? "DOWNED" : net.players().at(target).name, seconds));
    const auto hint =
        target == me
            ? std::string("WAIT FOR A TEAMMATE")
            : std::format("HOLD [{}] TO REVIVE   /   STAY STILL FOR {}", key,
                          zombies && has_zombie_perk(loadout.zombie_perks, ZombiePerk::Relay)
                              ? "1.5s"
                              : "3s");
    label(0, 92, 16, 325, ui::white,
          ticks ? std::format("REVIVING   {}%", 100 * ticks / kReviveTicks) : hint);
    bar.box(-174, 105, 348.0f * ticks / kReviveTicks, 4, ui::accent);
}

}  // namespace game
