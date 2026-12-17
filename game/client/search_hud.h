#pragma once

#include <imgui.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "engine/rendering/camera.h"
#include "game/client/match_hud.h"
#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/health.h"
#include "game/shared/input_command.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/search.h"

namespace game {

// Follow the lowest living ally slot. The remote pose is sampled at the
// same tick as the rest of the scene. Return the body the renderer must hide.
inline std::uint8_t spectate_teammate(const NetClient& net, double render_tick,
                                      eng::Camera& camera) {
    if (net.match_mode() != MatchMode::Search || net.self_alive()) {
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
            (pose->flags & kFlagCrouching) ? kMove.crouch_eye_height : kMove.eye_height;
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
    void text(float x, float y, float size, ImU32 color, std::string_view label,
              float align = 0.5f) const {
        const float width = ImGui::CalcTextSize(label.data(), label.data() + label.size()).x *
                            size / ImGui::GetFontSize();
        draw->AddText(nullptr, size * scale, point(x - width * align, y - size * 0.5f), color,
                      label.data(), label.data() + label.size());
    }
};

inline void draw_shop(const Panel& p, const NetClient& net) {
    struct Option {
        BuyItem item;
        char key;
        std::string_view label;
        bool owned;
    };
    const std::array<Option, 8> options{
        {{BuyItem::Rifle, '1', "Rifle", net.owns_slot(0)},
         {BuyItem::Smg, '2', "SMG", net.owns_slot(1)},
         {BuyItem::Shotgun, '3', "Shotgun", net.owns_slot(2)},
         {BuyItem::Sniper, '4', "Sniper", net.owns_slot(3)},
         {BuyItem::Armor, '5', "Armor", net.self_armor() >= kMaxArmor},
         {BuyItem::Grenade, 'G', "Frag", net.self_grenades() > 0},
         {BuyItem::Smoke, '6', "Smoke", net.self_tactical() == GrenadeKind::Smoke},
         {BuyItem::Flash, '7', "Flash", net.self_tactical() == GrenadeKind::Flash}}};
    p.box(-182, 0, 364, 344, kPanel);
    p.box(-182, 0, 364, 3, kGold);
    p.text(-160, 27, 21, IM_COL32_WHITE, "BUY PHASE", 0);
    p.text(160, 27, 21, kGold, std::format("${}", net.money()), 1);
    float y = 64;
    for (const auto& option : options) {
        const int cost = price(option.item);
        const bool full = (option.item == BuyItem::Smoke || option.item == BuyItem::Flash) &&
                          net.self_tactical() != GrenadeKind::Frag;
        const bool available = !option.owned && !full && net.money() >= cost;
        const auto tint = available ? kGold : kDim;
        p.box(-163, y - 12, 26, 24, tint);
        p.text(-150, y, 16, kPanel, std::string_view(&option.key, 1));
        p.text(-124, y, 17, available ? IM_COL32_WHITE : kDim, option.label, 0);
        p.text(160, y, 17, option.owned ? kBlue : tint,
               option.owned ? "OWNED"
               : full       ? "SLOT FULL"
                            : std::format("${}", cost),
               1);
        y += 32;
    }
    const bool opponent =
        std::any_of(net.players().begin(), net.players().end(), [&](const auto& row) {
            // Opposing players can be hidden at their spawn during Buy.
            return row.second.team != net.my_team();
        });
    p.text(0, 322, 15, kDim,
           opponent ? "Press a key to buy before the timer ends" : "Waiting for the other team");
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
        case RoundReason::None:
            return "Round complete";
    }
    return {};
}

inline void draw_objective(const Panel& p, const NetClient& net, const eng::Camera& camera,
                           const Sites& sites) {
    const auto& round = net.round();
    const bool attacking = round.attackers == net.my_team();
    const bool planted = round.phase == RoundPhase::Planted;
    const bool carrying = round.carrier == net.my_id();
    constexpr glm::vec3 lift{0.0f, 2.3f, 0.0f};
    constexpr glm::vec3 gold{1.0f, 0.83f, 0.36f};
    std::string message;
    if (planted) {
        const char site = round.site < 2 ? "AB"[round.site] : '?';
        message = std::format("Bomb at {}   {}", site,
                              attacking ? "Protect it" : "Hold E to defuse (7s)");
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
            message = "Carrying bomb   Hold E at A or B (3s)";
        } else if (attacking) {
            const bool dropped = round.carrier == kNoPlayer;
            message = dropped ? "Recover the bomb" : "Escort the carrier";
            draw_world_label(camera, round.bomb + lift, dropped ? "BOMB" : "CARRIER", gold);
        }
    }
    const bool using_bomb = round.actor != kNoPlayer && round.progress > 0;
    if (using_bomb) {
        const auto duration = planted ? 420 : 180;
        const auto progress =
            std::min(1.0f, static_cast<float>(round.progress) / static_cast<float>(duration));
        message = std::format("{}  {}%   {}", planted ? "Defusing" : "Planting",
                              round.progress * 100 / duration,
                              round.actor == net.my_id() ? "Stay still" : "");
        p.box(-184, 98, 368, 5, kPanel);
        p.box(-184, 98, 368 * progress, 5, kGold);
    }
    p.box(-184, 69, 368, 27, kPanel);
    p.text(0, 82, 16, planted ? kRed : kGold, message);
}

}  // namespace search_ui

inline void draw_search_hud(const NetClient& net, const eng::Camera& camera, std::uint8_t watching,
                            const Sites& sites) {
    using namespace search_ui;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (net.objectives().mode != MatchMode::Search || screen.x <= 0 || screen.y <= 0) {
        return;
    }
    const float s =
        std::min({std::clamp(std::min(screen.x / 1280.0f, screen.y / 720.0f), 0.75f, 1.75f),
                  screen.x / 438.0f, screen.y / 540.0f});
    const float cx = screen.x * 0.5f;
    auto* draw = ImGui::GetBackgroundDrawList();
    const Panel bar{draw, {cx, 12 * s}, s};
    const auto& round = net.round();
    const int seconds = (round.ticks + 59) / 60;
    bar.box(-184, 0, 368, 67, kPanel);
    bar.text(-164, 20, 20, ui::colourblind ? IM_COL32(255, 193, 62, 255) : kRed,
             std::format("A  {}", net.team_score(Team::A)), 0);
    bar.text(164, 20, 20, ui::colourblind ? IM_COL32(117, 174, 255, 255) : kBlue,
             std::format("{}  B", net.team_score(Team::B)), 1);
    bar.text(0, 20, 19, IM_COL32_WHITE,
             std::format("ROUND {}/13   {:02}:{:02}", round.number, seconds / 60, seconds % 60));
    bar.text(0, 49, 15, kDim,
             std::format("{}   {}   ${}   ARMOR {}", team_name(net.my_team()),
                         round.attackers == net.my_team() ? "ATTACK" : "DEFEND", net.money(),
                         net.self_armor()));
    const float cy = screen.y * 0.5f;
    if (round.phase == RoundPhase::Buy) {
        if (net.self_alive()) {
            draw_shop({draw, {cx, cy - 172 * s}, s}, net);
        }
    } else if (round.phase == RoundPhase::Result) {
        const Panel result{draw, {cx, cy - 42 * s}, s};
        result.box(-172, 0, 344, 84, kPanel);
        result.text(0, 26, 23, round.winner == net.my_team() ? kGold : kRed,
                    std::format("TEAM {} WINS", team_name(round.winner)));
        result.text(0, 58, 17, IM_COL32_WHITE, reason(round.reason));
    } else {
        draw_objective(bar, net, camera, sites);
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
