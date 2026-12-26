#include "game/client/minimap_hud.h"
#include "game/client/hud_layout.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/net_client.h"
#include "game/client/ping.h"
#include "game/client/settings.h"
#include "game/client/touch.h"
#include "game/client/ui.h"
#include "game/shared/map_markers.h"

namespace game {
namespace {

constexpr ImU32 kFriend = IM_COL32(93, 230, 255, 255);
constexpr ImU32 kSweep = IM_COL32(106, 251, 190, 255);

ImVec2 point(glm::vec2 p) {
    return {p.x, p.y};
}

ImU32 team_ink(Team team) {
    const auto rgb = glm::mix(ui::team_tint(team), glm::vec3{1.0f}, 0.35f);
    return ImGui::ColorConvertFloat4ToU32({rgb.r, rgb.g, rgb.b, 1.0f});
}

float extent(glm::vec2 offset) {
    return std::max(std::abs(offset.x), std::abs(offset.y));
}

struct Panel {
    ImDrawList* draw;
    const MinimapFrame& frame;
    const Settings& settings;
    glm::vec2 center;
    float radius;
    float scale;

    glm::vec2 offset(glm::vec3 world) const {
        const float pixels_per_metre = radius * settings.minimap_zoom / 24.0f;
        return minimap_offset(world, frame.feet, frame.yaw, settings.minimap_rotate) *
               pixels_per_metre;
    }

    // Pin distant markers to the edge along their true bearing.
    glm::vec2 pin(glm::vec3 world, float inset) const {
        const auto delta = offset(world);
        const float limit = radius - inset * scale;
        return center + delta * (limit / std::max(limit, extent(delta)));
    }

    glm::vec2 heading(float yaw) const {
        return minimap_offset({std::sin(yaw), 0.0f, -std::cos(yaw)}, glm::vec3{0.0f}, frame.yaw,
                              settings.minimap_rotate);
    }

    void triangle(glm::vec2 position, glm::vec2 forward, float size, ImU32 color) const {
        const glm::vec2 right{-forward.y, forward.x};
        draw->AddTriangleFilled(point(position + forward * size),
                                point(position + (right - forward) * (0.65f * size)),
                                point(position - (right + forward) * (0.65f * size)), color);
    }

    void arrow(glm::vec2 position, glm::vec2 forward, float size, ImU32 color) const {
        triangle(position, forward, (size + 2.0f) * scale, ui::ink);
        triangle(position, forward, size * scale, color);
    }

    void badge(glm::vec3 world, ImU32 color, std::string_view label) const {
        const auto p = pin(world, 11);
        draw->AddCircleFilled(point(p), 9 * scale, ui::ink);
        draw->AddCircle(point(p), 8 * scale, color, 20, 1.5f * scale);
        ui::text(draw, point(p), 13 * scale, color, label, {0.5f, 0.5f}, true);
    }

    // Never use a duplicate position in the objective state. It can be
    // masked to the origin, stale, or present only because of footsteps.
    std::optional<glm::vec3> carrier(std::uint8_t id) const {
        if (id == kNoPlayer)
            return std::nullopt;
        if (id == frame.viewer_id)
            return frame.feet;
        for (const auto& player : frame.players) {
            if (player.id == id)
                return player.feet;
        }
        return std::nullopt;
    }

    void objectives(const NetClient& net, const MapMarkers& markers) const {
        const auto& state = net.objectives();
        if (net.match_phase() != MatchPhase::Playing || net.match_mode() != state.mode)
            return;
        const auto zone = [&](const PointState& area, std::string_view label) {
            const auto color =
                area.owner == kNoPlayer ? ui::white : team_ink(static_cast<Team>(area.owner));
            badge(area.position, color, label);
            if (area.contested)
                draw->AddCircle(point(pin(area.position, 11)), 10 * scale, ui::accent, 20, scale);
        };
        if (state.mode == MatchMode::Ctf) {
            for (std::size_t i = 0; i < state.flags.size(); ++i) {
                const auto& flag = state.flags[i];
                const auto color = team_ink(static_cast<Team>(i));
                if (flag.status != FlagStatus::Home)
                    draw->AddRect(point(pin(markers.objectives.bases[i], 6) - 4 * scale),
                                  point(pin(markers.objectives.bases[i], 6) + 4 * scale), color);
                const auto pos = flag.status == FlagStatus::Carried ? carrier(flag.carrier)
                                                                    : std::optional{flag.position};
                if (pos) {
                    const auto p = pin(*pos, 13);
                    draw->AddLine(point(p), point(p - glm::vec2{0, 12} * scale), ui::ink,
                                  3 * scale);
                    draw->AddTriangleFilled(point(p + glm::vec2{0, -12} * scale),
                                            point(p + glm::vec2{10, -9} * scale),
                                            point(p + glm::vec2{0, -5} * scale), color);
                }
            }
        } else if (state.mode == MatchMode::Domination) {
            for (std::size_t i = 0; i < state.points.size(); ++i)
                zone(state.points[i], std::string_view{"ABC"}.substr(i, 1));
        } else if (state.mode == MatchMode::Hardpoint) {
            zone(state.hill, "H");
            if (state.hill_ticks <= kHillWarningTicks)
                badge(state.next_hill, ui::muted, "+");
        } else if (state.mode == MatchMode::KillConfirmed) {
            for (const auto& tag : state.tags) {
                const auto p = pin(tag.position, 5);
                const glm::vec2 half = glm::vec2{2, 4} * scale;
                draw->AddRectFilled(point(p - half), point(p + half), team_ink(tag.team), scale);
            }
        } else if (state.mode == MatchMode::Search) {
            const auto& round = net.round();
            for (std::size_t i = 0; i < markers.sites.size(); ++i)
                badge(markers.sites[i], ui::accent, i == 0 ? "A" : "B");
            if (round.phase == RoundPhase::Planted) {
                badge(round.bomb, ui::danger, "!");
            } else if (round.phase == RoundPhase::Live) {
                if (const auto pos = carrier(round.carrier)) {
                    badge(*pos, ui::accent, "!");
                } else if (round.carrier == kNoPlayer) {
                    const auto viewer = net.players().find(frame.viewer_id);
                    const auto team = frame.viewer_id == net.my_id()  ? net.my_team()
                                      : viewer != net.players().end() ? viewer->second.team
                                                                      : other_team(round.attackers);
                    if (team == round.attackers)
                        badge(round.bomb, ui::accent, "!");
                }
            }
        }
    }

    void contacts() const {
        if (frame.pings) {
            for (const auto& marker : frame.pings->active()) {
                const auto p = pin(marker.ping.position, 9);
                const auto color = marker.ping.kind == PingKind::Enemy ? ui::danger : ui::accent;
                const glm::vec2 dx{7 * scale, 0}, dy{0, 7 * scale};
                draw->AddQuad(point(p - dy), point(p + dx), point(p + dy), point(p - dx), color,
                              2 * scale);
            }
        }
        // Amber bursts show a sound's origin, never a moving enemy trace.
        for (const auto& shot : frame.shots) {
            const auto p = point(pin(shot, 9));
            draw->AddCircle(p, 7 * scale, ui::accent, 12, 1.5f * scale);
            draw->AddCircleFilled(p, 2 * scale, ui::accent);
        }
        for (const auto& player : frame.players) {
            const auto p = pin(player.feet, 8);
            if (player.enemy) {
                draw->AddCircleFilled(point(p), 5 * scale, ui::ink);
                draw->AddCircleFilled(point(p), 3.75f * scale, ui::danger);
            } else {
                arrow(p, heading(player.yaw), 5, kFriend);
            }
        }
        arrow(center, heading(frame.yaw), 8, ui::accent);
    }
};

}  // namespace

void MinimapHud::upload(MinimapPlan plan) {
    textures_.clear();
    textures_.reserve(plan.layers.size());
    for (auto& layer : plan.layers) {
        textures_.push_back(
            eng::Texture2D::from_pixels(plan.width, plan.height, layer.pixels, false));
        // Only the height bands and world bounds are needed after upload.
        std::vector<std::uint8_t>{}.swap(layer.pixels);
    }
    plan_ = std::move(plan);
}

void MinimapHud::draw(const MinimapFrame& frame, const Settings& settings, const NetClient* net,
                      const MapMarkers& markers, bool touch) const {
    if (!settings.minimap || textures_.empty())
        return;
    const auto display = ImGui::GetIO().DisplaySize;
    const auto area = hud_layout({display.x, display.y}, ui::scale(), settings, touch).map;
    if (area.w <= 0)
        return;
    auto* draw = ImGui::GetBackgroundDrawList();
    const glm::vec2 center{area.center(), area.y + area.h / 2};
    const float r = area.w / 2;
    const float s = std::min(ui::scale() * settings.hud.scale, r / 65.0f);
    const Panel panel{draw, frame, settings, center, r, s};
    const auto lo = point(center - r);
    const auto hi = point(center + r);
    draw->PushClipRect(lo, hi, true);
    draw->AddRectFilled(lo, hi, ui::panel);

    // Rotate the texture's actual world corners. Clipping that quad instead
    // of scrolling UVs keeps the repeat sampler from tiling the arena.
    const auto corner = [&](float x, float z) { return point(center + panel.offset({x, 0, z})); };
    const auto a = plan_.min_xz;
    const auto b = plan_.max_xz;
    const auto layer = plan_.layer_for(frame.feet.y);
    draw->AddImageQuad(textures_[layer].id(), corner(a.x, a.y), corner(b.x, a.y), corner(b.x, b.y),
                       corner(a.x, b.y));

    if (frame.uav_ticks > 0) {
        const float pulse = static_cast<float>((60 - frame.uav_ticks % 60) % 60) / 60.0f;
        draw->AddCircle(point(center), pulse * r * 1.42f, IM_COL32(106, 251, 190, 145), 48, 2 * s);
        ui::text(draw, {lo.x + 5 * s, hi.y - 4 * s}, 12 * s, kSweep,
                 net && net->infected() ? "SURVIVOR"
                                        : std::format("UAV {}s", (frame.uav_ticks + 59) / 60),
                 {0, 1}, true);
    }
    const auto forward = panel.heading(frame.yaw);
    const auto right = glm::vec2{-forward.y, forward.x};
    draw->AddTriangleFilled(point(center), point(center + (forward - right) * (r * 0.35f)),
                            point(center + (forward + right) * (r * 0.35f)),
                            IM_COL32(255, 222, 127, 38));
    if (net)
        panel.objectives(*net, markers);
    panel.contacts();
    const auto north = panel.heading(0);
    const auto label = point(center + north * ((r - 8 * s) / extent(north)));
    draw->AddCircleFilled(label, 7 * s, ui::ink);
    ui::text(draw, label, 12 * s, ui::white, "N", {0.5f, 0.5f}, true);
    draw->AddRect(lo, hi, frame.uav_ticks > 0 ? kSweep : ui::muted, 0, 0, 1.5f * s);
    draw->PopClipRect();
}

}  // namespace game
