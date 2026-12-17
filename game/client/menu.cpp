#include "game/client/menu.h"

#include <imgui.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <memory>

#include "engine/core/log.h"
#include "engine/core/version.h"
#include "game/client/ui.h"

namespace game {
namespace {

using namespace ui;

constexpr float kWidth = 404;
constexpr ImU32 kField = IM_COL32(36, 47, 60, 218);
constexpr ImU32 kHover = IM_COL32(53, 67, 82, 245);
constexpr ImVec2 kMiddle{0, 0.5f};
constexpr ImVec2 kCenter{0.5f, 0.5f};

enum class Icon { Player, Server, Practice, Play, Power, Back };

// Positions inside the menu column are in 720p units. The column stays vertically
// centered, while the masthead and footer follow the edges of the viewport.
struct Column {
    ImDrawList* draw;
    float x;
    float y;
    float s;

    ImVec2 at(float dx, float dy) const { return {x + dx * s, y + dy * s}; }

    void icon(Icon type, float dx, float dy, ImU32 color) const {
        const auto p = [&](float a, float b) { return at(dx + a, dy + b); };
        const auto stroke = [&](float a, float b, float c, float d) {
            draw->AddLine(p(a, b), p(c, d), color, 2 * s);
        };
        switch (type) {
            case Icon::Player:
                draw->AddCircle(p(0, -5), 4.5f * s, color, 20, 2 * s);
                draw->PathArcTo(p(0, 11), 9 * s, 3.14f, 6.28f, 20);
                draw->PathStroke(color, 0, 2 * s);
                break;
            case Icon::Server:
                for (float i : {-9.0f, 1.0f}) {
                    draw->AddRect(p(-10, i), p(10, i + 7), color, s, 0, 1.7f * s);
                    draw->AddCircleFilled(p(-6, i + 3.5f), 1.3f * s, color);
                }
                break;
            case Icon::Practice:
                draw->AddCircle(p(0, 0), 9 * s, color, 28, 2 * s);
                for (float i : {-1.0f, 1.0f}) {
                    stroke(i * 6, 0, i * 13, 0);
                    stroke(0, i * 6, 0, i * 13);
                }
                draw->AddCircleFilled(p(0, 0), 1.6f * s, color);
                break;
            case Icon::Play:
                draw->AddTriangleFilled(p(-7, -10), p(10, 0), p(-7, 10), color);
                break;
            case Icon::Power:
                draw->PathArcTo(p(0, 0), 8 * s, -0.92f, 4.06f, 24);
                draw->PathStroke(color, 0, 2 * s);
                stroke(0, -10, 0, 0);
                break;
            case Icon::Back:
                stroke(-10, 0, 10, 0);
                stroke(-10, 0, -2, -8);
                stroke(-10, 0, -2, 8);
                break;
        }
    }

    void title(std::string_view label, float dy, float size = 86) const {
        text(draw, at(-2, dy), size * s, white, label, kMiddle, true);
    }

    bool button(float dy, const char* label, Icon glyph, bool primary = false) const {
        const float h = primary ? 66.0f : 58.0f;
        ImGui::SetCursorScreenPos(at(0, dy - h * 0.5f));
        const bool clicked =
            ImGui::InvisibleButton(label, {kWidth * s, h * s}, ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (hot) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        const ImU32 bg =
            primary ? (hot ? IM_COL32(255, 225, 126, 255) : accent) : (hot ? kHover : kField);
        const ImU32 fg = primary ? ink : white;
        const float top = dy - h * 0.5f;
        const float bottom = top + h;
        // A clipped trailing edge echoes the slant of the FPS wordmark.
        const ImVec2 vertices[]{at(0, top), at(kWidth, top), at(kWidth, bottom - 12),
                                at(kWidth - 12, bottom), at(0, bottom)};
        draw->AddConvexPolyFilled(vertices, 5, bg);
        if (!primary) {
            draw->AddPolyline(vertices, 5, hot ? muted : line, ImDrawFlags_Closed, s);
        }
        const float offset = ImGui::IsItemActive() ? 2.0f : 0.0f;
        icon(glyph, 32, dy + offset, fg);
        text(draw, at(61, dy + offset), (primary ? 31 : 24) * s, fg, label, kMiddle, true);
        // Ease the arrow forward on focus without moving the hit target.
        const auto key = ImGui::GetItemID();
        auto* storage = ImGui::GetStateStorage();
        const float hover = std::lerp(storage->GetFloat(key), hot ? 1.0f : 0.0f,
                                      1.0f - std::exp(-18.0f * ImGui::GetIO().DeltaTime));
        storage->SetFloat(key, hover);
        const float arrow = kWidth - 30.0f + hover * 6;
        for (float d : {-1.0f, 1.0f}) {
            draw->AddLine(at(arrow - 7, dy + d * 7), at(arrow, dy), fg, 2.4f * s);
        }
        return clicked;
    }

    void field(float dy, const char* id, const char* hint, Icon glyph, std::span<char> buf) const {
        text(draw, at(0, dy - 17), 16 * s, muted, id, kMiddle, true);
        const auto pos = at(0, dy);
        const auto end = at(kWidth, dy + 52);
        ImGui::SetCursorScreenPos(pos);
        ImGui::SetNextItemWidth(kWidth * s);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {54 * s, 17 * s});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, kField);
        ImGui::PushID(id);
        ImGui::InputTextWithHint("##field", hint, buf.data(), buf.size(),
                                 ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopID();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        const bool active = ImGui::IsItemActive();
        const ImU32 edge = active ? accent : (ImGui::IsItemHovered() ? muted : line);
        draw->AddRect(pos, end, edge, 2 * s);
        icon(glyph, 26, dy + 26, active ? accent : muted);
        if (!active) {
            draw->AddLine(at(kWidth - 30, dy + 30), at(kWidth - 20, dy + 20), muted, 3 * s);
            draw->AddTriangleFilled(at(kWidth - 33, dy + 33), at(kWidth - 32, dy + 29),
                                    at(kWidth - 29, dy + 32), muted);
        }
    }

    void slider(float dy, const char* label, float& value, float lo, float hi,
                std::string_view display) const {
        text(draw, at(0, dy), 21 * s, white, label, kMiddle);
        text(draw, at(kWidth, dy), 22 * s, accent, display, {1, 0.5f}, true);
        ImGui::SetCursorScreenPos(at(0, dy + 15));
        ImGui::SetNextItemWidth(kWidth * s);
        ImGui::PushID(label);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, 2 * s});
        ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 9 * s);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(255, 255, 255, 8));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(255, 255, 255, 15));
        const float t = std::clamp((value - lo) / (hi - lo), 0.0f, 1.0f);
        draw->AddRectFilled(at(0, dy + 24), at(kWidth, dy + 28), line);
        draw->AddRectFilled(at(0, dy + 24), at(kWidth * t, dy + 28), accent);
        ImGui::SliderFloat("##value", &value, lo, hi, "",
                           ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput |
                               ImGuiSliderFlags_NoRoundToFormat);
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        ImGui::PopID();
    }

    void settings(Settings& prefs) const {
        title("SETTINGS", 177, 76);
        slider(257, "Mouse sensitivity", prefs.sensitivity, 0.0002f, 0.02f,
               std::format("{:.4f}", prefs.sensitivity));
        slider(346, "Field of view", prefs.fov_degrees, 50.0f, 120.0f,
               std::format("{:.0f}°", prefs.fov_degrees));
        slider(435, "Master volume", prefs.volume, 0.0f, 1.0f,
               std::format("{:.0f}%", prefs.volume * 100));
        if (button(553, "RESTORE DEFAULTS", Icon::Back)) {
            const Settings defaults;
            prefs.sensitivity = defaults.sensitivity;
            prefs.fov_degrees = defaults.fov_degrees;
            prefs.volume = defaults.volume;
        }
    }

    void controls() const {
        title("CONTROLS", 147, 70);
        struct Binding {
            const char* action;
            const char* key;
        };
        constexpr Binding keys[]{{"Move", "W A S D"},
                                 {"Jump / mantle", "SPACE"},
                                 {"Sprint", "SHIFT"},
                                 {"Crouch / slide", "CTRL"},
                                 {"Fire / aim", "LMB / RMB"},
                                 {"Reload", "R"},
                                 {"Switch weapon", "1 - 5"},
                                 {"Frag / tactical (online)", "G / Q"},
                                 {"Streak reward (online)", "K"},
                                 {"Scoreboard", "TAB"},
                                 {"Use objective (online)", "E"},
                                 {"Chat", "T / ENTER"},
                                 {"Session menu", "ESC"}};
        float dy = 210;
        for (const auto& binding : keys) {
            draw->AddLine(at(0, dy - 16), at(kWidth, dy - 16), line);
            text(draw, at(0, dy), 19 * s, white, binding.action, kMiddle);
            text(draw, at(kWidth, dy), 19 * s, accent, binding.key, {1, 0.5f}, true);
            dy += 32;
        }
    }
};

void background(ImDrawList* draw, const eng::Texture2D* art, ImVec2 size, bool dim) {
    const ImVec2 origin{};
    if (art) {
        const float w = static_cast<float>(art->width());
        const float h = static_cast<float>(art->height());
        const float fit = std::max(size.x / w, size.y / h);
        const ImVec2 offset{(size.x - w * fit) * 0.7f, (size.y - h * fit) * 0.19f};
        // The arena texture sampler repeats at its edges. Inset the UVs
        // by one texel to keep the opposite edge out of the lobby.
        draw->AddImage(art->id(), offset, {offset.x + w * fit, offset.y + h * fit}, {1 / w, 1 / h},
                       {1 - 1 / w, 1 - 1 / h});
        // Keep the form legible on portrait and ultrawide displays as the art crops.
        const float edge = std::clamp(size.y * 0.64f, size.x * 0.36f, size.x);
        const ImU32 shade = IM_COL32(5, 11, 19, 172);
        draw->AddRectFilledMultiColor(origin, {edge, size.y}, shade, 0, 0, shade);
        // Dust passing through the backlight, confined to the open space
        // between the menu and the player portrait.
        const float time = static_cast<float>(ImGui::GetTime());
        if (size.x > 1.4f * size.y) {
            for (int i = 0; i < 30; ++i) {
                const float seed = static_cast<float>(i);
                const float phase =
                    std::fmod(seed * 0.37f + time * (0.026f + 0.009f * std::sin(seed)), 1.0f);
                const float x = 0.486f + 0.09f * std::sin(seed * 2.4f) + 0.025f * phase;
                const int opacity = static_cast<int>(125 * std::sin(phase * 3.14159f));
                draw->AddCircleFilled({x * size.x, (0.96f - phase * 0.86f) * size.y},
                                      (1.1f + 0.5f * std::sin(seed)) * scale(),
                                      IM_COL32(255, 218, 144, opacity), 8);
            }
        }
    }
    if (!art || dim || size.x < size.y * 1.25f) {
        draw->AddRectFilled(origin, size, IM_COL32(5, 11, 19, art && !dim ? 130 : 165));
    }
    const ImU32 dark = IM_COL32(5, 11, 19, 220);
    draw->AddRectFilledMultiColor(origin, {size.x, size.y * 0.23f}, dark, dark, 0, 0);
    draw->AddRectFilledMultiColor({0, size.y * 0.77f}, size, 0, 0, dark, dark);
}

void logo(const Column& bar) {
    for (float x : {0.0f, 10.0f, 20.0f}) {
        bar.draw->AddQuadFilled(bar.at(x + 9, 25), bar.at(x + 16, 25), bar.at(x + 7, 55),
                                bar.at(x, 55), accent);
    }
    // Shear just the three glyphs to align them with the three painted strokes.
    const int start = bar.draw->VtxBuffer.Size;
    text(bar.draw, bar.at(38, 39), 49 * bar.s, white, "FPS", kMiddle, true);
    for (int i = start; i < bar.draw->VtxBuffer.Size; ++i) {
        auto& pos = bar.draw->VtxBuffer[i].pos;
        pos.x += (40 * bar.s - pos.y) * 0.3f;
    }
}

}  // namespace

Menu::Menu(const std::filesystem::path& assets) {
    int width = 0;
    int height = 0;
    const auto filename = (assets / "ui/lobby.jpg").string();
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load(filename.c_str(), &width, &height, nullptr, 4), stbi_image_free);
    if (pixels) {
        const auto count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
        art_ = eng::Texture2D::from_pixels(width, height, {pixels.get(), count}, false);
    } else {
        eng::log::warn("Lobby art unavailable, using the arena view");
    }
}

bool Menu::back() {
    if (page_ == Page::Play) {
        return false;
    }
    reset();
    return true;
}

const char* Menu::page_name(bool paused) const {
    switch (page_) {
        case Page::Settings:
            return "settings";
        case Page::Controls:
            return "controls";
        case Page::Confirm:
            return "confirm";
        case Page::Play:
            return paused ? "pause" : "lobby";
    }
    return "";
}

MenuAction Menu::draw(const MenuStatus& status, Settings& settings, std::span<char> name,
                      std::span<char> address) {
    const auto display = ImGui::GetIO().DisplaySize;
    if (display.x < 1 || display.y < 1) {
        return MenuAction::None;
    }
    const float s = std::min({scale(), display.x / 520, display.y / 646});
    const bool lobby = status.context == MenuContext::Lobby;
    const bool joining = status.context == MenuContext::Connecting;
    MenuAction action = MenuAction::None;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##menu", nullptr,
                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::SetWindowFontScale(s);
    auto* draw = ImGui::GetWindowDrawList();
    const float margin = std::min(display.x * 0.064f, 100 * s);
    const Column bar{draw, margin, 0, s};
    const Column body{draw, margin, display.y * 0.5f - 360 * s, s};
    background(draw, (lobby || joining) && art_ ? &*art_ : nullptr, display,
               page_ == Page::Confirm || joining);
    logo(bar);
    draw->AddLine(bar.at(0, 80), {display.x - margin, 80 * s}, line);
    if (page_ != Page::Confirm && !joining) {
        const bool narrow = display.x < 726 * s;
        const auto tab = [&](float center, float width, const char* label, Page page) {
            ImGui::SetCursorScreenPos(bar.at(center - width * 0.5f, 6));
            if (ImGui::InvisibleButton(label, {width * s, 74 * s}, ImGuiButtonFlags_EnableNav)) {
                page_ = page;
            }
            const bool hot = ImGui::IsItemHovered();
            if (hot) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            const bool selected = page_ == page;
            if (selected) {
                const float half = width * 0.43f;
                draw->AddRectFilledMultiColor(bar.at(center - half, 12), bar.at(center + half, 80),
                                              0, 0, IM_COL32(255, 207, 69, 38),
                                              IM_COL32(255, 207, 69, 38));
                draw->AddRectFilled(bar.at(center - half, 77), bar.at(center + half, 81), accent);
            }
            text(draw, bar.at(center, 40), (narrow ? 19 : 23) * s,
                 selected ? accent
                 : hot    ? white
                          : muted,
                 label, kCenter, true);
        };
        const float f = narrow ? 0.74f : 1.0f;
        tab(176 * f, 102 * f, lobby ? "PLAY" : "SESSION", Page::Play);
        tab(299 * f, 128 * f, "SETTINGS", Page::Settings);
        tab(435 * f, 132 * f, "CONTROLS", Page::Controls);
#if !defined(__EMSCRIPTEN__)
        if (lobby) {
            const float right = (display.x - 2 * margin) / s;
            ImGui::SetCursorScreenPos(bar.at(right - (narrow ? 42 : 86), 14));
            if (ImGui::InvisibleButton("quit", {(narrow ? 42 : 86) * s, 52 * s},
                                       ImGuiButtonFlags_EnableNav)) {
                page_ = Page::Confirm;
            }
            const bool hot = ImGui::IsItemHovered();
            if (hot) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            }
            bar.icon(Icon::Power, right - 12, 40, hot ? danger : white);
            if (!narrow) {
                text(draw, bar.at(right - 34, 40), 18 * s, hot ? danger : white, "QUIT", {1, 0.5f},
                     true);
            }
        }
#endif
    }
    ImGui::PushID(static_cast<int>(page_));
    if (joining) {
        body.title("CONNECTING", 304, 70);
        text(draw, body.at(0, 365), 20 * s, muted, status.message, kMiddle);
        const float t = static_cast<float>(std::fmod(ImGui::GetTime(), 1.5) / 1.5);
        const float dx = (0.5f - 0.5f * std::cos(t * 6.283185f)) * (kWidth - 82);
        draw->AddRectFilled(body.at(0, 395), body.at(kWidth, 398), line);
        draw->AddRectFilled(body.at(dx, 395), body.at(dx + 82, 398), accent);
        if (body.button(467, "CANCEL", Icon::Back)) {
            action = MenuAction::Leave;
        }
    } else if (page_ == Page::Confirm) {
        body.title(lobby ? "QUIT GAME?" : "LEAVE SESSION?", 278, 68);
        if (body.button(371, "CANCEL", Icon::Back, true)) {
            reset();
        }
        if (body.button(450, lobby ? "QUIT GAME" : "RETURN TO LOBBY", Icon::Power)) {
            action = lobby ? MenuAction::Quit : MenuAction::Leave;
        }
    } else if (page_ == Page::Controls) {
        body.controls();
    } else if (page_ == Page::Settings) {
        body.settings(settings);
    } else if (lobby) {
        body.title("LOBBY", 167);
        body.field(258, "PLAYER NAME", "player", Icon::Player, name);
        body.field(350, "SERVER ADDRESS", "Enter a server address", Icon::Server, address);
        if (body.button(461, "JOIN MATCH", Icon::Play, true)) {
            action = MenuAction::Join;
        }
        if (body.button(541, "OFFLINE PRACTICE", Icon::Practice)) {
            action = MenuAction::Practice;
        }
        if (!status.message.empty() && status.attempts == 0) {
            const auto pos = body.at(0, 583);
            draw->AddText(ImGui::GetFont(), 17 * s, pos, danger, status.message.data(),
                          status.message.data() + status.message.size(), kWidth * s);
        }
    } else {
        const bool live = status.context == MenuContext::Match;
        body.title(live                                    ? "MATCH MENU"
                   : status.context == MenuContext::Replay ? "REPLAY"
                                                           : "PAUSED",
                   237, 76);
        text(draw, body.at(0, 299), 20 * s, live ? accent : muted,
             live                                    ? "The match is still live"
             : status.context == MenuContext::Replay ? "Playback suspended"
                                                     : "Offline practice",
             kMiddle);
        if (body.button(371, "RESUME", Icon::Play, true)) {
            action = MenuAction::Resume;
        }
        if (body.button(450, "RETURN TO LOBBY", Icon::Back)) {
            page_ = Page::Confirm;
        }
    }

    ImGui::PopID();
    const Column footer{draw, margin, display.y - 62 * s, s};
    draw->AddLine(footer.at(0, 0), {display.x - margin, footer.y}, line);
    if (lobby && status.attempts > 0) {
        const auto retry = std::format("Server updating   /   Retry {} in {:.0f}s", status.attempts,
                                       std::ceil(std::max(status.retry_seconds, 0.0f)));
        text(draw, footer.at(0, 30), 17 * s, accent, retry, kMiddle);
        const auto link = [&](float dx, const char* label) {
            ImGui::SetCursorScreenPos(footer.at(dx, 10));
            const bool pressed =
                ImGui::InvisibleButton(label, {90 * s, 40 * s}, ImGuiButtonFlags_EnableNav);
            text(draw, footer.at(dx + 45, 30), 17 * s, ImGui::IsItemHovered() ? accent : white,
                 label, kCenter, true);
            return pressed;
        };
        if (link(252, "STOP RETRY")) {
            action = MenuAction::CancelRetry;
        }
#if defined(__EMSCRIPTEN__)
        if (link(348, "RELOAD")) {
            action = MenuAction::Reload;
        }
#endif
    } else {
        const auto hint = [&](float dx, std::string_view key, std::string_view label) {
            const float w = measure(15 * s, key, true).x / s + 18;
            draw->AddRect(footer.at(dx, 19), footer.at(dx + w, 43), line, 3 * s);
            text(draw, footer.at(dx + w * 0.5f, 31), 15 * s, white, key, kCenter, true);
            text(draw, footer.at(dx + w + 10, 31), 16 * s, muted, label, kMiddle);
        };
        if (joining || page_ != Page::Play || !lobby) {
            hint(0, "ESC", joining ? "Cancel" : page_ == Page::Play ? "Resume" : "Back");
        } else {
            hint(0, "TAB", "Navigate");
        }
        hint(145, "ENTER", "Select");
        text(draw, {display.x - margin, footer.at(0, 31).y}, 15 * s, muted,
             std::format("V {}", eng::version_string()), {1, 0.5f}, true);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    return action;
}

}  // namespace game
