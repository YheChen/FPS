#include "game/client/profile_ui.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(void, fps_copy_text, (const char* data, const char* prompt), {
    // Clipboard access can be denied. Offer a selectable fallback.
    const value = UTF8ToString(data);
    const title = UTF8ToString(prompt);
    const select = () => window.prompt(title, value);
    if (navigator.clipboard && navigator.clipboard.writeText)
        navigator.clipboard.writeText(value).catch(select);
    else select();
});
EM_JS(void, fps_enter_recovery_code, (char* out, int capacity), {
    // A browser text field supports paste and brings up the phone keyboard.
    const code = window.prompt('Enter your private recovery code');
    if (code === null) return;
    const valid = lengthBytesUTF8(code) < capacity && !code.includes(String.fromCharCode(0));
    stringToUTF8(valid ? code : '?', out, capacity);
});
// clang-format on
#endif

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>

#include "game/client/ui.h"

namespace game {

void copy_text(const std::string& value, const char* prompt) {
#if defined(__EMSCRIPTEN__)
    fps_copy_text(value.c_str(), prompt);
#else
    (void)prompt;
    ImGui::SetClipboardText(value.c_str());
#endif
}

void ProfileEditor::draw(ImDrawList* canvas, ImVec2 origin, float width, float s,
                         Settings& settings, bool lobby, std::optional<RankTier> tier) {
    using namespace ui;
    const auto at = [&](float x, float y) { return ImVec2{origin.x + x * s, origin.y + y * s}; };
    const auto line_text = [&](float y, std::string_view value, ImU32 color = muted,
                               bool bold = false) {
        const float size = (bold ? 19 : 17) * s;
        const float limit = std::max(1.0f, measure(size, value, bold).x);
        text(canvas, at(0, y), size * std::min(1.0f, width * s / limit), color, value, {0, 0.5f},
             bold);
    };
    const auto button = [&](float x, float y, float w, const char* label, bool primary = false) {
        const auto corner = at(x, y - 22);
        ImGui::SetCursorScreenPos(corner);
        const bool clicked =
            ImGui::InvisibleButton(label, {w * s, 44 * s}, ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        canvas->AddRectFilled(corner, at(x + w, y + 22),
                              primary ? accent
                              : hot   ? IM_COL32(53, 67, 82, 245)
                                      : panel,
                              2 * s);
        canvas->AddRect(corner, at(x + w, y + 22), hot ? white : line, 2 * s);
        text(canvas, at(x + w / 2, y), 19 * s, primary ? ink : white, label, {0.5f, 0.5f}, true);
        return clicked;
    };

    if (!tier)
        line_text(247, "Join a public match to see your rank.");
    else if (*tier == RankTier::Unranked)
        line_text(247, "Unranked   /   Play 10 rated matches to earn a tier.", white);
    else
        line_text(247, std::format("{}   /   {}", lobby ? "LAST RANK" : "RANK", rank_name(*tier)),
                  white, true);
    origin.y += 27 * s;
    line_text(251, "PRIVATE RECOVERY CODE", accent, true);
    line_text(278, "Anyone with this code can use your profile.");
    line_text(300, "Only join servers you trust. They receive your code.");
    const auto& code = settings.profile_secret;
    if (code.empty()) {
        line_text(346, "No code available. Restart or restore a saved code.", danger);
    } else {
        line_text(336, revealed ? std::string_view(code) : "Code hidden", white);
        const float half = width / 2;
        if (button(0, 382, half - 4, revealed ? "HIDE CODE" : "SHOW CODE"))
            revealed = !revealed;
        if (button(half + 4, 382, half - 4,
                   ImGui::GetTime() < copied_until ? "COPIED" : "COPY CODE")) {
            copy_text(code, "Copy this private recovery code");
            copied_until = ImGui::GetTime() + 2.0;
        }
    }
    canvas->AddLine(at(0, 426), at(width, 426), line);
    line_text(455, "RESTORE A PROFILE", white, true);
    if (!lobby) {
        line_text(485, "Return to the lobby to switch profiles.");
        return;
    }
    line_text(482, "Back up your current code before replacing it.");
#if defined(__EMSCRIPTEN__)
    if (button(0, 526, width, "ENTER RECOVERY CODE")) {
        restored = false;
        fps_enter_recovery_code(draft.data(), static_cast<int>(draft.size()));
    }
#else
    ImGui::SetCursorScreenPos(at(0, 504));
    ImGui::SetNextItemWidth(width * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12 * s, 13 * s});
    if (ImGui::InputTextWithHint("##restore", "Enter recovery code", draft.data(), draft.size(),
                                 ImGuiInputTextFlags_Password | ImGuiInputTextFlags_AutoSelectAll))
        restored = false;
    ImGui::PopStyleVar();
#endif
    if (restored) {
        line_text(578, "Code applied. Join a server to load your profile.", accent);
    } else if (draft[0] == '\0') {
        line_text(578, "Use the same code on another device to keep your XP.");
    } else if (!valid_profile_secret(draft.data())) {
        line_text(578, "Enter 32 characters using 0-9 and lowercase a-f.", danger);
    } else if (code == draft.data()) {
        line_text(578, "This profile is already selected.");
    } else if (button(0, 600, width, "REPLACE CURRENT CODE", true)) {
        settings.profile_secret = draft.data();
        *this = {};
        restored = true;
    }
}

}  // namespace game
