#include "game/client/interaction_hud.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <string_view>

#include <glm/glm.hpp>

#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/door_collision.h"
#include "game/shared/input_command.h"
#include "game/shared/traversal.h"

namespace game {
namespace {
// ImGui frames continue while paused. This never retains a target or its
// progress across frames, and cannot influence the command sent to the server.
int prompt_frame = -1;
}  // namespace

void draw_interaction(const eng::Camera& camera, glm::vec3 point, std::string_view message,
                      bool unavailable, float progress) {
    if (message.empty() || prompt_frame == ImGui::GetFrameCount())
        return;
    prompt_frame = ImGui::GetFrameCount();
    const auto screen = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), screen.x / 430, screen.y / 390});
    if (s <= 0)
        return;
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto tint = unavailable ? ui::danger : ui::accent;
    const auto clip = camera.view_projection() * glm::vec4(point, 1);
    if (clip.w > 0 && std::abs(clip.x) < clip.w && std::abs(clip.y) < clip.w) {
        const float x = screen.x * (0.5f + 0.5f * clip.x / clip.w);
        const float y = screen.y * (0.5f - 0.5f * clip.y / clip.w);
        for (const float dx : {-1.0f, 1.0f}) {
            for (const float dy : {-1.0f, 1.0f}) {
                const ImVec2 corner{x + dx * 16 * s, y + dy * 16 * s};
                for (const ImVec2 end : {ImVec2{corner.x - dx * 8 * s, corner.y},
                                         ImVec2{corner.x, corner.y - dy * 8 * s}}) {
                    draw->AddLine(corner, end, ui::ink, 5 * s);
                    draw->AddLine(corner, end, tint, 2.5f * s);
                }
            }
        }
    }
    const float cx = screen.x * 0.5f;
    const float y = screen.y * 0.61f;
    const float available = std::min(screen.x * 0.92f, 540 * s);
    const float width = std::min(available, ui::measure(20 * s, message, true).x + 36 * s);
    const float left = cx - width / 2;
    const float right = left + width;
    // Keep long action and cost explanations readable with narrow phones.
    const auto pixels = [&](std::string_view line) {
        return 20 * s *
               std::min(1.0f, (width - 28 * s) / std::max(1.0f, ui::measure(20 * s, line, true).x));
    };
    auto split = message.find(" / ");
    if (pixels(message) >= 16 * s)
        split = std::string_view::npos;
    const bool wrap = split != std::string_view::npos;
    const float half = (wrap ? 29.0f : 19.0f) * s;
    draw->AddRectFilled({left, y - half}, {right, y + half}, ui::panel, 3 * s);
    draw->AddRectFilled({left, y - half}, {left + 4 * s, y + half}, tint);
    const auto line = [&](std::string_view value, float delta) {
        ui::text(draw, {cx, y + delta * s}, pixels(value), unavailable ? ui::danger : ui::white,
                 value, {0.5f, 0.5f}, true);
    };
    line(message.substr(0, split), wrap ? -10.0f : 0.0f);
    if (wrap)
        line(message.substr(split + 3), 10.0f);
    if (progress >= 0 && !unavailable) {
        const float bottom = y + half;
        draw->AddRectFilled({left, bottom}, {right, bottom + 5 * s}, ui::ink);
        draw->AddRectFilled({left, bottom},
                            {left + width * std::clamp(progress, 0.0f, 1.0f), bottom + 5 * s},
                            tint);
    }
}

void draw_door_prompt(const eng::Camera& camera, const HudBindings& hints, const NetClient* net,
                      const Traversal& traversal, const eng::PhysicsWorld& world,
                      const PlayerState& player, const MoveConfig& movement,
                      std::uint32_t open_doors, float yaw, float pitch) {
    if (prompt_frame == ImGui::GetFrameCount())
        return;
    InputCommand command;
    command.yaw = yaw;
    command.pitch = pitch;
    const auto index = usable_door(traversal, world, player, command, movement);
    if (!index || *index >= kMaxDoors)
        return;
    const auto& door = traversal.doors[*index];
    const bool open = (open_doors & (std::uint32_t{1} << *index)) != 0;
    bool occupied = open && blocks_door(door, player);
    if (net && open) {
        for (const auto& [id, other] : net->players()) {
            if (id == net->my_id() || !other.seen_in_snapshot || (!other.alive && !net->downed(id)))
                continue;
            PlayerState state;
            state.position = other.position;
            state.crouching = other.crouching;
            occupied |= blocks_door(door, state);
        }
    }
    draw_interaction(
        camera, door.center,
        occupied ? "Doorway blocked"
                 : std::format("{}[{}]  {} door", hints.controller && !hints.touch ? "Hold " : "",
                               hints.use(), open ? "Close" : "Open"),
        occupied);
}
}  // namespace game
