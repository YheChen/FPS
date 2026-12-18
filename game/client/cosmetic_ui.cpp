#include "game/client/cosmetic_ui.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

#include "game/client/cosmetic_art.h"
#include "game/client/net_client.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/shared/cosmetics.h"

namespace game {

void CosmeticScreen::draw(ImVec2 origin, float scale, NetClient* net, const Settings& settings) {
    using namespace ui;
    auto* draw = ImGui::GetWindowDrawList();
    const auto at = [&](float x, float y) {
        return ImVec2{origin.x + x * scale, origin.y + y * scale};
    };
    constexpr ImVec2 center{0.5f, 0.5f};
    constexpr ImVec2 left{0, 0.5f};
    constexpr ImVec2 right{1, 0.5f};
    constexpr ImU32 hover = IM_COL32(53, 67, 82, 245);

    const NetPlayer* profile = nullptr;
    if (net && !net->spectator() && net->state() == NetClient::State::InGame) {
        const auto me = net->players().find(net->my_id());
        if (me != net->players().end() && me->second.xp)
            profile = &me->second;
    }
    const auto equipped = profile ? profile->equipped : Cosmetics{};
    const auto owned = profile ? profile->owned : std::uint16_t{0};
    const auto now = ImGui::GetTime();
    if (pending && (!profile || equipped == *pending || now - sent_at > 2.0))
        pending.reset();
    text(draw, at(404, 143), 18 * scale, accent,
         profile ? std::format("LEVEL {}", profile->level()) : "PREVIEW", right, true);

    const auto kind = picker.kind();
    const auto& items = kCosmeticCatalog[static_cast<std::size_t>(kind)];
    for (std::uint8_t id = 0; id <= kCosmeticCount; ++id) {
        const auto& item = items[id];
        const float x = static_cast<float>(id % 2) * 206;
        const float y = 240 + static_cast<float>(id / 2) * 143;
        ImGui::PushID(static_cast<int>(id));
        ImGui::SetCursorScreenPos(at(x, y));
        if (ImGui::InvisibleButton("item", {198 * scale, 135 * scale}, ImGuiButtonFlags_EnableNav))
            picker.preview(id);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
        const bool selected = picker.selected(equipped) == id;
        const bool active = profile && picker.active(equipped) == id;
        const bool unlocked = picker.unlocked(owned, id);
        draw->AddRectFilled(at(x, y), at(x + 198, y + 135), hot ? hover : panel, 3 * scale);
        draw->AddRect(at(x, y), at(x + 198, y + 135),
                      selected ? accent
                      : hot    ? white
                               : line,
                      3 * scale, 0, (selected ? 2.0f : 1.0f) * scale);
        const auto art = at(x + 99, y + 56);
        if (id == 0 && kind != CosmeticKind::Skin) {
            draw->AddCircle(art, 20 * scale, muted, 32, 2 * scale);
            draw->AddLine(at(x + 85, y + 70), at(x + 113, y + 42), muted, 2 * scale);
        } else {
            draw_cosmetic_art(draw, art, (kind == CosmeticKind::Skin ? 158.0f : 76.0f) * scale,
                              kind, id, white);
        }
        draw->AddLine(at(x + 12, y + 101), at(x + 186, y + 101), line);
        text(draw, at(x + 12, y + 117), 20 * scale, white, item.name, left, true);
        const auto tag = active      ? "EQUIPPED"
                         : !unlocked ? std::format("LV {}", item.level)
                                     : "OWNED";
        text(draw, at(x + 186, y + 117), 15 * scale, active ? accent : muted, tag, right, true);
    }

    const auto choice = picker.proposal(equipped, owned);
    const auto selected = picker.selected(equipped);
    const bool unlocked = picker.unlocked(owned, selected);
    const bool enabled =
        profile && choice && !pending && !net->paused() && (sent_at == 0.0 || now - sent_at >= 0.3);
    std::string caption;
    if (!profile)
        caption = "JOIN A MATCH TO EQUIP";
    else if (pending)
        caption = "SAVING...";
    else if (!unlocked)
        caption = std::format("UNLOCK AT LEVEL {}", items[selected].level);
    else if (!choice)
        caption = "EQUIPPED";
    else if (net->paused())
        caption = "RESUME MATCH TO EQUIP";
    else
        caption = selected ? "EQUIP" : "RESTORE DEFAULT";

    bool hot = false;
    if (enabled) {
        ImGui::SetCursorScreenPos(at(0, 536));
        if (ImGui::InvisibleButton("equip", {404 * scale, 55 * scale},
                                   ImGuiButtonFlags_EnableNav) &&
            net->equip_cosmetics(*choice)) {
            pending = choice;
            sent_at = now;
        }
        hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    draw->AddRectFilled(at(0, 536), at(404, 591), enabled ? (hot ? white : accent) : panel,
                        2 * scale);
    text(draw, at(202, 563), 24 * scale, enabled ? ink : muted, caption, center, true);
    const auto hint =
        kind == CosmeticKind::Spray && profile && unlocked && selected
            ? std::format("Aim at a wall within 4 m and press {}.",
                          binding_name(settings.bindings[static_cast<std::size_t>(Action::Spray)]))
            : "Earn XP in public matches to unlock more items.";
    text(draw, at(0, 619), 17 * scale, muted, hint, left);
}

}  // namespace game
