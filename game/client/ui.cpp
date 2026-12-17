#include "game/client/ui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace game::ui {
namespace {
ImFont* face(float size, bool bold) {
    const auto& io = ImGui::GetIO();
    if (!bold || io.Fonts->Fonts.Size < 2) {
        return io.FontDefault;
    }
    // Small labels and large titles need different raster sizes. Sampling
    // the same huge atlas glyph at 14px loses entire strokes.
    const int index = size <= 23 ? 1 : size < 50 ? 2 : 3;
    return io.Fonts->Fonts[std::min(index, io.Fonts->Fonts.Size - 1)];
}
}  // namespace

void configure(const std::filesystem::path& assets) {
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Rasterize above logical size so the same atlas stays sharp on high-DPI screens.
    ImFontConfig cfg;
    cfg.OversampleH = 1;
    const auto load = [&](const char* name, float size) -> ImFont* {
        const auto path = assets / "ui" / name;
        if (!std::filesystem::is_regular_file(path)) {
            return nullptr;
        }
        return io.Fonts->AddFontFromFileTTF(path.string().c_str(), size, &cfg);
    };
    auto* body = load("Barlow-SemiBold.ttf", 36.0f);
    if (body) {
        body->Scale = 0.5f;
    }
    io.FontDefault = body ? body : io.Fonts->AddFontDefault();
    for (const float pixels : {22.0f, 40.0f, 98.0f}) {
        load("BarlowCondensed-Bold.ttf", pixels);
    }

    auto& style = ImGui::GetStyle();
    style.WindowBorderSize = 1.0f;
    style.FrameRounding = 2.0f;
    style.WindowPadding = {14, 12};
    style.FramePadding = {8, 5};
    style.ItemSpacing = {8, 6};
    const auto set = [&](ImGuiCol role, ImU32 color) {
        style.Colors[role] = ImGui::ColorConvertU32ToFloat4(color);
    };
    set(ImGuiCol_Text, white);
    set(ImGuiCol_TextDisabled, muted);
    set(ImGuiCol_WindowBg, panel);
    set(ImGuiCol_PopupBg, ink);
    set(ImGuiCol_Border, line);
    set(ImGuiCol_TitleBg, ink);
    set(ImGuiCol_TitleBgActive, IM_COL32(39, 49, 61, 255));
    for (auto role : {ImGuiCol_Button, ImGuiCol_FrameBg, ImGuiCol_Header}) {
        set(role, IM_COL32(47, 59, 73, 246));
        set(role + 1, IM_COL32(64, 78, 93, 255));
        set(role + 2, IM_COL32(79, 93, 108, 255));
    }
    set(ImGuiCol_CheckMark, accent);
    set(ImGuiCol_SliderGrab, accent);
    set(ImGuiCol_SliderGrabActive, white);
    set(ImGuiCol_NavCursor, accent);
    set(ImGuiCol_TextSelectedBg, IM_COL32(244, 191, 62, 100));
}

float scale() {
    const auto size = ImGui::GetIO().DisplaySize;
    return std::clamp(std::min(size.x / 1280.0f, size.y / 720.0f), 0.75f, 1.75f);
}

ImVec2 measure(float size, std::string_view value, bool bold) {
    if (value.empty()) {
        return {};
    }
    return face(size, bold)
        ->CalcTextSizeA(size, FLT_MAX, 0, value.data(), value.data() + value.size());
}

void text(ImDrawList* draw, ImVec2 pos, float size, ImU32 color, std::string_view value,
          ImVec2 align, bool bold) {
    if (value.empty()) {
        return;
    }
    if (align.x != 0 || align.y != 0) {
        const auto extent = measure(size, value, bold);
        pos.x -= extent.x * align.x;
        pos.y -= extent.y * align.y;
    }
    draw->AddText(face(size, bold), size, {std::round(pos.x), std::round(pos.y)}, color,
                  value.data(), value.data() + value.size());
}

}  // namespace game::ui
