#include "game/client/match_hud.h"

#include <imgui.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>

#include "game/shared/objectives.h"
#include "game/shared/player_color.h"

namespace game {
namespace {

constexpr glm::vec3 kNeutral{0.98f, 0.88f, 0.50f};

// Lift the darker body colours for text, which covers only a few pixels.
glm::vec3 accent(Team team) {
    return glm::mix(team_color(team), glm::vec3(1.0f), 0.35f);
}

ImVec4 rgba(const glm::vec3& color) {
    return {color.r, color.g, color.b, 1.0f};
}

void draw_flags(const NetClient& net, const eng::Camera& camera, double render_tick) {
    const auto layout = objective_layout(net.server_map());
    const auto& flags = net.objectives().flags;
    for (std::size_t i = 0; i < flags.size(); ++i) {
        const auto team = static_cast<Team>(i);
        const auto& flag = flags[i];
        const glm::vec3 tint = accent(team);
        const bool mine = team == net.my_team();
        std::string status = "Home";
        glm::vec3 position = flag.position;
        if (flag.status == FlagStatus::Dropped) {
            status = std::format("Down {}s", (flag.return_ticks + 59) / 60);
        } else if (flag.status == FlagStatus::Carried) {
            status = flag.carrier == net.my_id() ? "YOU" : "Carried";
            // The carrier is rendered a few ticks behind the raw snapshot.
            if (const auto it = net.players().find(flag.carrier); it != net.players().end()) {
                if (const auto sample = it->second.history.sample(render_tick)) {
                    position = sample->position;
                }
            }
        }
        ImGui::SameLine();
        ImGui::TextColored(rgba(tint), "%s %s", team_name(team), status.c_str());
        if (flag.carrier == net.my_id()) {
            continue;
        }
        constexpr glm::vec3 lift{0.0f, 2.3f, 0.0f};
        const auto label = std::format("{} flag  {}  {:.0f}m", team_name(team), status,
                                       glm::distance(position, camera.position));
        draw_world_label(camera, position + lift, label, tint);
        if (mine && flag.status != FlagStatus::Home) {
            draw_world_label(camera, layout.bases[i] + lift, "Your base", tint);
        }
    }
    const auto own = static_cast<std::size_t>(net.my_team());
    if (flags[1 - own].carrier == net.my_id()) {
        ImGui::TextColored(rgba(kNeutral), "%s",
                           flags[own].status == FlagStatus::Home
                               ? "Carrying flag   Return to your base"
                               : "Carrying flag   Recover your flag to score");
    }
}

void draw_points(const NetClient& net, const eng::Camera& camera) {
    const auto& points = net.objectives().points;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        const glm::vec3 tint =
            point.owner == kNoPlayer ? kNeutral : accent(static_cast<Team>(point.owner));
        const char name = "ABC"[i];
        const char* owner =
            point.owner == kNoPlayer ? "-" : team_name(static_cast<Team>(point.owner));
        auto label = std::format("{} [{}]", name, owner);
        if (point.contested) {
            label += " Contested";
        } else if (point.capturing != kNoPlayer) {
            label += std::format(" {} {}%", team_name(static_cast<Team>(point.capturing)),
                                 point.progress * 100 / kPointCaptureTicks);
        }
        ImGui::SameLine();
        ImGui::TextColored(rgba(tint), "%s", label.c_str());
        draw_world_label(
            camera, point.position + glm::vec3{0.0f, 2.3f, 0.0f},
            std::format("{}  {:.0f}m", label, glm::distance(point.position, camera.position)),
            tint);
    }
}

void draw_score(const NetClient& net) {
    const auto a = net.team_score(Team::A);
    const auto b = net.team_score(Team::B);
    const bool ended = net.match_phase() == MatchPhase::Ended;
    if (net.match_mode() == MatchMode::Ffa) {
        std::uint16_t best = 0;
        std::uint8_t leader = kNoPlayer;
        for (const auto& [id, score] : net.scores()) {
            if (score.kills > best) {
                best = score.kills;
                leader = id;
            } else if (score.kills == best) {
                leader = kNoPlayer;
            }
        }
        if (ended) {
            const auto it = net.players().find(leader);
            if (it == net.players().end()) {
                ImGui::TextUnformatted("DRAW");
            } else {
                ImGui::Text("%s wins", it->second.name.c_str());
            }
        } else {
            ImGui::Text("FFA   %02u:%02u   Best %u", net.match_seconds() / 60,
                        net.match_seconds() % 60, best);
        }
        return;
    }
    ImGui::TextColored(rgba(accent(Team::A)), "A %u", a);
    ImGui::SameLine();
    if (ended) {
        ImGui::TextUnformatted(a == b ? "DRAW" : (a > b ? "A WINS" : "B WINS"));
    } else {
        ImGui::Text("  %02u:%02u  ", net.match_seconds() / 60, net.match_seconds() % 60);
    }
    ImGui::SameLine();
    ImGui::TextColored(rgba(accent(Team::B)), "B %u", b);
}

}  // namespace

std::string objective_event_text(const ObjectiveEventMsg& event, std::string_view actor) {
    if (event.kind == ObjectiveKind::PointCaptured) {
        return std::format("Team {} captured {}", team_name(event.team), "ABC"[event.index]);
    }
    const auto flag = team_name(static_cast<Team>(event.index));
    if (event.player == kNoPlayer) {
        return std::format("Flag {} returned home", flag);
    }
    const char* verb = "took";
    switch (event.kind) {
        case ObjectiveKind::Taken:
            break;
        case ObjectiveKind::Dropped:
            verb = "dropped";
            break;
        case ObjectiveKind::Returned:
            verb = "returned";
            break;
        case ObjectiveKind::Captured:
            verb = "captured";
            break;
        case ObjectiveKind::PointCaptured:
            break;
    }
    return std::format("{} {} flag {}", actor, verb, flag);
}

void draw_world_label(const eng::Camera& camera, const glm::vec3& anchor, std::string_view label,
                      const glm::vec3& color) {
    const glm::vec4 clip = camera.view_projection() * glm::vec4(anchor, 1.0f);
    if (clip.w <= 0.0f || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) {
        return;
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const ImVec2 size = ImGui::CalcTextSize(label.data(), label.data() + label.size());
    const float x = display.x * 0.5f * (1.0f + clip.x / clip.w);
    const float y = display.y * 0.5f * (1.0f - clip.y / clip.w);
    const ImVec2 origin{x - size.x * 0.5f, y - size.y};
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto tint = ImGui::GetColorU32(rgba(color));
    draw->AddRectFilled({origin.x - 5, origin.y - 3}, {origin.x + size.x + 5, y + 3},
                        IM_COL32(10, 15, 22, 210), 4.0f);
    draw->AddTriangleFilled({x - 4, y + 3}, {x + 4, y + 3}, {x, y + 8}, tint);
    draw->AddText(origin, tint, label.data(), label.data() + label.size());
}

void draw_match_hud(const NetClient& net, const eng::Camera& camera, double render_tick) {
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x * 0.5f, 8.0f}, ImGuiCond_Always,
                            {0.5f, 0.0f});
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("##timer", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs);
    ImGui::SetWindowFontScale(1.5f);
    draw_score(net);
    ImGui::SetWindowFontScale(1.0f);
    // Map changes and snapshots can arrive on different channels.
    if (net.match_phase() == MatchPhase::Playing && net.match_mode() == net.objectives().mode) {
        if (net.match_mode() == MatchMode::Ctf) {
            ImGui::Text("CTF / 3   Team %s", team_name(net.my_team()));
            draw_flags(net, camera, render_tick);
        } else if (net.match_mode() == MatchMode::Domination) {
            ImGui::Text("DOM / 200   Team %s", team_name(net.my_team()));
            draw_points(net, camera);
        }
    }
    ImGui::End();
}

}  // namespace game
