#pragma once

#include <imgui.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "engine/rendering/camera.h"
#include "game/client/hud_bindings.h"
#include "game/client/hud_layout.h"
#include "game/client/interaction_hud.h"
#include "game/client/match_hud.h"
#include "game/client/net_client.h"
#include "game/client/search_prompts.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/search.h"

namespace game {

// Follow the lowest living ally slot. The remote pose is sampled at the
// same tick as the rest of the scene. Return the body the renderer must hide.
inline std::uint8_t spectate_teammate(const NetClient& net, double render_tick, eng::Camera& camera,
                                      const MoveConfig& movement) {
    if (!net.uses_team_camera() || net.self_alive()) {
        return kNoPlayer;
    }
    for (const auto& [id, player] : net.players()) {
        if (id == net.my_id() || !player.seen_in_snapshot || !player.alive || !net.same_team(id)) {
            continue;
        }
        const auto pose = player.history.sample(render_tick);
        if (!pose || (pose->flags & kFlagAlive) == 0) {
            continue;
        }
        const float height =
            (pose->flags & kFlagCrouching) ? movement.crouch_eye_height : movement.eye_height;
        camera.position = pose->position + glm::vec3{0.0f, height, 0.0f};
        camera.yaw = pose->yaw;
        camera.pitch = pose->pitch;
        return id;
    }
    return kNoPlayer;
}

namespace search_ui {

inline constexpr ImU32 kPanel = IM_COL32(10, 15, 24, 233);
inline constexpr ImU32 kGold = IM_COL32(255, 207, 69, 255);
inline constexpr ImU32 kDim = IM_COL32(174, 190, 208, 255);
inline constexpr ImU32 kRed = IM_COL32(255, 115, 100, 255);
inline constexpr ImU32 kBlue = IM_COL32(107, 224, 249, 255);

// Local coordinates relative to a horizontal centre and a top edge.
struct Panel {
    ImDrawList* draw;
    ImVec2 origin;
    float scale;

    ImVec2 point(float x, float y) const { return {origin.x + x * scale, origin.y + y * scale}; }
    void box(float x, float y, float width, float height, ImU32 color) const {
        draw->AddRectFilled(point(x, y), point(x + width, y + height), color);
    }
    void text(float x, float y, float size, ImU32 color, std::string_view label, float align = 0.5f,
              float max_width = 0) const {
        const float units =
            ImGui::CalcTextSize(label.data(), label.data() + label.size()).x / ImGui::GetFontSize();
        if (max_width > 0 && units * size > max_width)
            size = max_width / units;
        const float width = units * size;
        draw->AddText(nullptr, size * scale, point(x - width * align, y - size * 0.5f), color,
                      label.data(), label.data() + label.size());
    }
};

inline void draw_shop(const NetClient& net, const Settings& settings, const ShopControls& controls,
                      bool touch, bool gamepad) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const float s = ShopControls::scale(screen.x, screen.y);
    if (s <= 0 || net.match_mode() != net.objectives().mode)
        return;
    const Panel p{ImGui::GetBackgroundDrawList(),
                  {screen.x * 0.5f, screen.y * 0.5f - ShopControls::kHalfHeight * s},
                  s};
    p.box(-182, 0, 364, 2 * ShopControls::kHalfHeight, kPanel);
    p.box(-182, 0, 364, 3, kGold);
    p.text(-160, 27, 21, IM_COL32_WHITE, "BUY PHASE", 0);
    p.text(160, 27, 21, kGold, std::format("${}", net.money()), 1);
    const Wallet wallet{net.money(), 0, net.owned(), net.self_tactical()};
    float y = ShopControls::kFirstRow;
    for (const auto& option : kShopOptions) {
        const auto offer = shop_offer(option, net.rules(), wallet, net.self_armor(),
                                      net.self_grenades(), net.self_weapon_slot());
        const auto tint = offer.available ? kGold : kDim;
        const bool focused = gamepad && option.item == kShopOptions[controls.selected].item;
        if (focused)
            p.box(-169, y - 13, 338, 26, ui::line);
        const auto key =
            focused ? "A"
            : touch ? "TAP"
                    : binding_name(settings.bindings[static_cast<std::size_t>(option.action)]);
        p.box(-163, y - 11, 84, 22, tint);
        p.text(-121, y, 15, kPanel, key, 0.5f, 80);
        const float status_width = offer.available ? 52.0f : 112.0f;
        p.text(-71, y, 16, offer.available ? IM_COL32_WHITE : kDim, offer.label, 0,
               225 - status_width);
        p.text(160, y, 16, tint, offer.status, 1, status_width);
        y += ShopControls::kRowHeight;
    }
    const bool ready =
        net.match_mode() == MatchMode::Survival ||
        std::any_of(net.players().begin(), net.players().end(), [&](const auto& row) {
            // Opposing players can be hidden at their spawn during Buy.
            return row.second.team != net.my_team();
        });
    p.text(0, 322, 15, kDim,
           !ready    ? "Waiting for the other team"
           : gamepad ? "D-pad to select   /   A to buy"
           : touch   ? "Tap an item to buy"
                     : "Press a key to buy before the timer ends");
}

inline std::string_view reason(RoundReason why) {
    switch (why) {
        case RoundReason::Elimination:
            return "Elimination";
        case RoundReason::Timeout:
            return "Time expired";
        case RoundReason::Detonated:
            return "Bomb detonated";
        case RoundReason::Defused:
            return "Bomb defused";
        case RoundReason::Draw:
            return "Draw";
        case RoundReason::None:
            return "Round complete";
    }
    return {};
}

inline void draw_objective(const Panel& p, const NetClient& net, const eng::Camera& camera,
                           const Sites& sites, const HudBindings& hints, bool prompting) {
    const auto& round = net.round();
    const bool attacking = round.attackers == net.my_team();
    const bool planted = round.phase == RoundPhase::Planted;
    const bool carrying = round.carrier == net.my_id();
    constexpr glm::vec3 lift{0.0f, 2.3f, 0.0f};
    constexpr glm::vec3 gold{1.0f, 0.83f, 0.36f};
    std::string message;
    if (planted) {
        const char site = round.site < 2 ? "AB"[round.site] : '?';
        if (attacking)
            message = std::format("Bomb at {}   Protect it", site);
        else if (prompting)
            message = std::format("Bomb planted at {}", site);
        else
            message = std::format("Bomb at {}   Hold [{}] to defuse ({}s)", site, hints.use(),
                                  kDefuseTicks / 60);
        draw_world_label(
            camera, round.bomb + lift,
            std::format("BOMB {}   {:.0f}m", site, glm::distance(camera.position, round.bomb)),
            {1.0f, 0.35f, 0.22f});
    } else {
        for (std::size_t i = 0; i < sites.size(); ++i) {
            draw_world_label(
                camera, sites[i] + lift,
                std::format("SITE {}   {:.0f}m", "AB"[i], glm::distance(camera.position, sites[i])),
                gold);
        }
        message = "Defend A and B";
        if (carrying) {
            message = prompting ? "Carrying the bomb"
                                : std::format("Hold [{}] at A or B to plant ({}s)", hints.use(),
                                              kPlantTicks / 60);
        } else if (attacking) {
            const bool dropped = round.carrier == kNoPlayer;
            message = dropped ? "Recover the bomb" : "Escort the carrier";
            draw_world_label(camera, round.bomb + lift, dropped ? "BOMB" : "CARRIER", gold);
        }
    }
    // Only remote holds belong in the objective bar. The local prompt
    // clears immediately on release or movement, ahead of the next snapshot.
    if (round.actor != kNoPlayer && round.actor != net.my_id() && round.progress > 0) {
        const auto duration = planted ? kDefuseTicks : kPlantTicks;
        const auto progress =
            std::min(1.0f, static_cast<float>(round.progress) / static_cast<float>(duration));
        message = std::format("{}  {}%", planted ? "Defusing" : "Planting",
                              round.progress * 100 / duration);
        p.box(-184, 98, 368, 5, kPanel);
        p.box(-184, 98, 368 * progress, 5, kGold);
    }
    p.box(-184, 69, 368, 27, kPanel);
    p.text(0, 82, 16, planted ? kRed : kGold, message, 0.5f, 356);
}

inline void draw_bomb_pickup(const eng::Camera& camera, const NetClient& net,
                             const PlayerState& player) {
    if (!net.self_alive() || net.paused() || net.match_phase() != MatchPhase::Playing)
        return;
    if (const auto pickup = bomb_pickup(net.round(), net.my_team(), player.position))
        draw_interaction(camera, pickup->point, pickup->message);
}

}  // namespace search_ui

inline void draw_search_hud(const NetClient& net, const eng::Camera& camera, std::uint8_t watching,
                            const Sites& sites, const HudBindings& hints, const PlayerState& player,
                            bool holding_use, bool moving_for_use) {
    using namespace search_ui;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (net.objectives().mode != MatchMode::Search || screen.x <= 0 || screen.y <= 0) {
        return;
    }
    const auto hud = hud_layout({screen.x, screen.y}, ui::scale(), hints.settings, hints.touch);
    const float s = hud.score_scale;
    const float cx = screen.x * 0.5f;
    auto* draw = ImGui::GetBackgroundDrawList();
    const Panel bar{draw, {hud.objectives.center(), hud.objectives.y}, s};
    const auto& round = net.round();
    const int seconds = (round.ticks + 59) / 60;
    bar.box(-184, 0, 368, 67, kPanel);
    const auto team_text = [](Team team) {
        return ui::hud_tint(glm::mix(ui::team_tint(team), glm::vec3{1.0f}, 0.35f));
    };
    bar.text(-164, 20, 20, team_text(Team::A), std::format("A  {}", net.team_score(Team::A)), 0);
    bar.text(164, 20, 20, team_text(Team::B), std::format("{}  B", net.team_score(Team::B)), 1);
    const auto goal =
        net.rules().score_limit ? net.rules().score_limit : default_score_limit(MatchMode::Search);
    const bool overtime = net.room_settings().overtime && goal > 1;
    const int regulation = 2 * (goal - 1);
    const int extra = round.number - regulation;
    const auto phase =
        overtime && extra > 0
            ? std::format("OT {}   {}/2", (extra + 1) / 2, (extra - 1) % 2 + 1)
            : std::format("ROUND {}/{}", round.number, regulation + (overtime ? 0 : 1));
    bar.text(0, 20, 19, IM_COL32_WHITE,
             std::format("{}   {:02}:{:02}", phase, seconds / 60, seconds % 60));
    bar.text(0, 49, 15, kDim,
             std::format("{}   {}   ${}   ARMOR {}", team_name(net.my_team()),
                         round.attackers == net.my_team() ? "ATTACK" : "DEFEND", net.money(),
                         net.self_armor()));
    const float cy = screen.y * 0.5f;
    if (round.phase == RoundPhase::Result) {
        const Panel result{draw, {cx, cy - 42 * s}, s};
        result.box(-172, 0, 344, 84, kPanel);
        result.text(0, 26, 23, round.winner == net.my_team() ? kGold : kRed,
                    std::format("TEAM {} WINS", team_name(round.winner)));
        result.text(0, 58, 17, IM_COL32_WHITE, reason(round.reason));
    } else if (round.phase != RoundPhase::Buy) {
        std::optional<BombPrompt> prompt;
        if (net.self_alive() && !net.paused() && net.match_phase() == MatchPhase::Playing)
            prompt = bomb_hold(round, sites, net.my_team(), net.my_id(), player.position,
                               hints.use(), holding_use, moving_for_use);
        draw_objective(bar, net, camera, sites, hints, prompt.has_value());
        if (prompt)
            draw_interaction(camera, prompt->point, prompt->message, prompt->unavailable,
                             prompt->progress);
    }
    if (!net.self_alive()) {
        const auto it = net.players().find(watching);
        const auto label = it == net.players().end()
                               ? "Waiting for next round"
                               : std::format("Watching {}   {} HP   {} armor", it->second.name,
                                             it->second.health, it->second.armor);
        const Panel observer{draw, {cx, screen.y - 62 * s}, s};
        observer.box(-206, 0, 412, 34, kPanel);
        observer.text(0, 17, 15, kBlue, label);
    }
}

}  // namespace game
