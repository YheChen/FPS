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
#include "game/client/net_client.h"
#include "game/client/search_hud.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/client/zombies_hud.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/survival.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"

namespace game {

inline void draw_survival_hud(const NetClient& net, std::uint8_t watching, const Settings& settings,
                              bool touch, bool gamepad, const MapMarkers& map,
                              const eng::PhysicsWorld& world, const PlayerState& player,
                              glm::vec3 forward, const Loadout& loadout, const Arsenal& arsenal) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const float s = ShopControls::scale(screen.x, screen.y);
    if (s <= 0 || !coop_mode(net.objectives().mode))
        return;
    const bool zombies = net.objectives().mode == MatchMode::Zombies;
    const auto& wave = net.survival();
    auto* draw = ImGui::GetBackgroundDrawList();
    const search_ui::Panel bar{draw, {screen.x * 0.5f, 13 * s}, s};
    const auto label = [&](float x, float y, float size, float width, ImU32 tint,
                           std::string_view text) {
        const float measured = ui::measure(size * s, text, true).x;
        const float fit = std::min(1.0f, width * s / std::max(1.0f, measured));
        ui::text(draw, bar.point(x, y), size * s * fit, tint, text, {0.5f, 0.5f}, true);
    };
    bar.box(-174, 0, 348, 52, ui::panel);
    bar.box(-174, 0, 4, 52, ui::accent);
    const auto number = net.team_score(Team::A);
    if (zombies) {
        std::size_t team = 0;
        for (const auto& [id, member] : net.players())
            team += member.team == Team::A ? 1u : 0u;
        const auto top = zombies_ui::top_bar(number, wave, team);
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
            const float y = screen.y / s - 72;
            bar.box(-174, y, 348, 32, ui::panel);
            label(0, y + 16, 17, 320, ui::white,
                  std::format("WATCHING   {}   /   {} HP", it->second.name, it->second.health));
        }
        if (!net.downed(me)) {
            bar.box(-174, 58, 348, 28, ui::panel);
            label(0, 72, 16, 328, ui::accent,
                  zombies ? zombies_ui::out_line() : std::string("OUT   /   REJOIN NEXT WAVE"));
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
    const auto key =
        touch ? "USE"
        : gamepad
            ? binding_name(settings.pad_bindings[static_cast<std::size_t>(PadAction::Interact)])
            : binding_name(settings.bindings[static_cast<std::size_t>(Action::Use)]);
    // A nearby casualty has first claim on Use, as on the server.
    if (target == kNoPlayer) {
        if (me >= kMaxPlayers || !net.self_alive())
            return;
        const auto& economy = net.economy();
        const auto points = economy.points[me];
        bar.box(-78, 58, 156, 28, ui::panel);
        label(0, 72, 17, 144, search_ui::kGold, std::format("{} POINTS", points));
        const auto item =
            zombie_target(map, economy, player.position, forward, eye_height_for(player));
        if (!zombie_sight(world, player.position, item))
            return;
        const auto prompt = zombies_ui::use_prompt(key, map, item, economy, points, loadout,
                                                   arsenal, net.rules().weapons, gamepad && !touch);
        if (!prompt.text.empty()) {
            const float y = screen.y / s * 0.60f;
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
    label(0, 70, 17, 325, ui::danger,
          std::format("{}   /   BLEED OUT IN {}s",
                      target == me ? "DOWNED" : net.players().at(target).name, seconds));
    const auto hint = target == me
                          ? std::string("WAIT FOR A TEAMMATE")
                          : std::format("HOLD [{}] TO REVIVE   /   STAY STILL FOR 3s", key);
    label(0, 92, 16, 325, ui::white,
          ticks ? std::format("REVIVING   {}%", 100 * ticks / kReviveTicks) : hint);
    bar.box(-174, 105, 348.0f * ticks / kReviveTicks, 4, ui::accent);
}

}  // namespace game
