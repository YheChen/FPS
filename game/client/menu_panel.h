#pragma once

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

#include "game/client/ui.h"
#include "game/shared/protocol.h"

namespace game {

struct MenuPanel {
    ImDrawList* draw;
    ImVec2 origin;
    float scale;
    float width;

    ImVec2 at(float x, float y) const { return {origin.x + scale * x, origin.y + scale * y}; }

    void label(float x, float y, float size, float space, ImU32 color, std::string_view value,
               bool bold = false, bool centered = false) const {
        const auto extent = ui::measure(size * scale, value, bold);
        const float fit = std::min(1.0f, space * scale / std::max(1.0f, extent.x));
        ui::text(draw, at(x, y), size * scale * fit, color, value, {centered ? 0.5f : 0.0f, 0.5f},
                 bold);
    }

    // Server strings are drawn as text only. ImGui identifiers are local,
    // so two identical names or a name containing "##" remain distinct.
    bool button(const char* id, float x, float y, float w, std::string_view value,
                bool selected = false, bool enabled = true, float h = 42) const {
        const auto a = at(x, y - h / 2);
        const auto b = at(x + w, y + h / 2);
        ImGui::SetCursorScreenPos(a);
        ImGui::BeginDisabled(!enabled);
        const bool pressed =
            ImGui::InvisibleButton(id, {w * scale, h * scale}, ImGuiButtonFlags_EnableNav);
        ImGui::EndDisabled();
        const bool hot = enabled && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
        if (enabled && ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool active = selected && enabled;
        draw->AddRectFilled(a, b, active ? ui::accent : ui::panel);
        draw->AddRect(a, b, hot ? ui::white : ui::line);
        label(x + w / 2, y, 19, w - 12,
              active    ? ui::ink
              : enabled ? ui::white
                        : ui::muted,
              value, true, true);
        return pressed;
    }

    std::size_t choices(const char* id, float y, std::span<const char* const> labels,
                        std::size_t selected) const {
        const float stride = (width + 6) / static_cast<float>(labels.size());
        ImGui::PushID(id);
        for (std::size_t i = 0; i < labels.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (button("choice", static_cast<float>(i) * stride, y, stride - 6, labels[i],
                       selected == i))
                selected = i;
            ImGui::PopID();
        }
        ImGui::PopID();
        return selected;
    }

    ReportReason reasons(float y, ReportReason current) const {
        constexpr std::array kReasons{"CHEATING", "ABUSE", "OFFENSIVE NAME", "OTHER"};
        return static_cast<ReportReason>(
            choices("reason", y, kReasons, static_cast<std::size_t>(current)));
    }
};

}  // namespace game
