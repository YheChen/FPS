#pragma once

#include <imgui.h>

#include <algorithm>
#include <format>
#include <string>

#include "game/client/hud_layout.h"
#include "game/client/net_client.h"
#include "game/client/settings.h"
#include "game/client/ui.h"

namespace game {

// ImGui's style alpha does not affect raw draw-list primitives. Fade
// only the appended HUD vertices. Scope masks, flash effects, menus,
// touch controls and the scoreboard have separate visibility rules.
inline void fade_hud(ImDrawList& draw, int first, float opacity) {
    if (opacity >= 1.0f)
        return;
    for (int i = first; i < draw.VtxBuffer.Size; ++i) {
        auto& color = draw.VtxBuffer[i].col;
        const auto alpha = static_cast<float>((color >> IM_COL32_A_SHIFT) & 255u);
        color = (color & ~IM_COL32_A_MASK) |
                (static_cast<ImU32>(alpha * opacity + 0.5f) << IM_COL32_A_SHIFT);
    }
}

inline void draw_performance(const Settings& settings, bool touch, const NetClient* net) {
    const auto& io = ImGui::GetIO();
    const auto panel =
        hud_layout({io.DisplaySize.x, io.DisplaySize.y}, ui::scale(), settings, touch).performance;
    if (panel.w <= 0 || panel.h <= 0)
        return;
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled({panel.x, panel.y}, {panel.x + panel.w, panel.y + panel.h}, ui::panel);
    std::string label = std::format("{:.0f} FPS", std::max(0.0f, io.Framerate));
    if (net) {
        const auto loss = net->snapshot_loss();
        label +=
            std::format("    {} ms    {}% LOSS", net->rtt_ms(), loss ? std::to_string(*loss) : "-");
    }
    const float height = panel.h * 0.78f;
    const float width = ui::measure(height, label, true).x;
    const float scale = std::min(1.0f, panel.w * 0.92f / std::max(width, 1.0f));
    ui::text(draw, {panel.x + panel.w / 2, panel.y + panel.h / 2}, height * scale, ui::white, label,
             {0.5f, 0.5f}, true);
}
}  // namespace game
