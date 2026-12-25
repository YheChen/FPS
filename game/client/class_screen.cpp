#include "game/client/class_screen.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <span>
#include <string>
#include <string_view>

#include "game/client/class_ui.h"
#include "game/client/menu.h"
#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/client/weapon_preview.h"
#include "game/shared/attachments.h"
#include "game/shared/house_rules.h"
#include "game/shared/player_class.h"
#include "game/shared/weapon.h"

namespace game {
namespace {
using namespace ui;

constexpr ImVec2 kLeft{0, 0.5f};
constexpr ImVec2 kRight{1, 0.5f};
constexpr ImVec2 kCenter{0.5f, 0.5f};
constexpr float kWidth = 448;
constexpr float kPitch = 152;
constexpr float kPreviewX = 488;

struct Panel {
    ImDrawList* draw;
    ImVec2 origin;
    float s;

    ImVec2 at(float x, float y) const { return {origin.x + x * s, origin.y + y * s}; }

    // The ID is independent of player-entered names, even if all three match.
    bool button(float x, float y, float width, const char* id, std::string_view label,
                bool selected = false, bool enabled = true) const {
        const auto corner = at(x, y - 21);
        bool pressed = false;
        bool hot = false;
        if (enabled) {
            ImGui::SetCursorScreenPos(corner);
            pressed = ImGui::InvisibleButton(id, {width * s, 42 * s}, ImGuiButtonFlags_EnableNav);
            hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            if (ImGui::IsItemHovered())
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        const auto bg = selected ? accent
                        : hot    ? IM_COL32(63, 78, 96, 255)
                                 : IM_COL32(37, 49, 63, 242);
        draw->AddRectFilled(corner, at(x + width, y + 21), bg, 2 * s);
        const float size =
            std::min(21.0f, 21.0f * (width - 12) / std::max(1.0f, measure(21, label, true).x));
        text(draw, at(x + width * 0.5f, y), size * s,
             selected  ? ink
             : enabled ? white
                       : muted,
             label, kCenter, true);
        return pressed;
    }

    std::size_t choice(float y, const char* label, std::string_view value, std::size_t index,
                       std::size_t count, std::string_view note) const {
        text(draw, at(0, y), 21 * s, white, label, kLeft);
        draw->AddRectFilled(at(112, y - 21), at(kWidth, y + 21), panel);
        text(draw, at(280, y), 22 * s, count > 1 ? white : muted, value, kCenter, true);
        if (count > 1) {
            ImGui::PushID(label);
            if (button(112, y, 48, "prev", "<"))
                index = (index + count - 1) % count;
            if (button(400, y, 48, "next", ">"))
                index = (index + 1) % count;
            ImGui::PopID();
        }
        const float factor = kWidth * s / std::max(1.0f, measure(17 * s, note).x);
        text(draw, at(kWidth, y + 33), std::min(factor, 1.0f) * 17 * s, muted, note, kRight);
        return index;
    }
};

std::string parts_list(Attachments parts) {
    std::string label;
    for (const auto part : {parts.optic, parts.muzzle, parts.grip, parts.magazine}) {
        if (part == Attachment::None)
            continue;
        if (!label.empty())
            label += "   /   ";
        label += attachment_name(part);
    }
    return label.empty() ? "Stock" : label;
}

void loadout(const Panel& p, PlayerClass& preset) {
    const auto weapon = [&](float y, const char* label, std::uint8_t& slot, Attachments& parts,
                            std::span<const std::uint8_t> slots) {
        const auto index =
            static_cast<std::size_t>(std::find(slots.begin(), slots.end(), slot) - slots.begin());
        const auto next =
            p.choice(y, label, kWeaponLabels[slot], index, slots.size(), parts_list(parts));
        if (next != index) {
            slot = slots[next];
            parts = {};
        }
    };
    weapon(334, "Primary", preset.primary, preset.primary_parts, kPrimarySlots);
    weapon(401, "Sidearm", preset.secondary, preset.secondary_parts, kSecondarySlots);
    const bool smoke = preset.tactical == GrenadeKind::Smoke;
    preset.tactical = p.choice(468, "Tactical", smoke ? "Smoke" : "Flash", smoke ? 0u : 1u, 2,
                               "Every class includes a knife and a frag.") == 0
                          ? GrenadeKind::Smoke
                          : GrenadeKind::Flash;
    preset.perk = static_cast<Perk>(
        p.choice(535, "Perk", perk_name(preset.perk), static_cast<std::size_t>(preset.perk),
                 static_cast<std::size_t>(Perk::Hardline) + 1, perk_description(preset.perk)));
}

void attachments(const Panel& p, std::uint8_t slot, Attachments& parts) {
    const auto row = [&](float y, const char* label, Socket socket, Attachment& part) {
        const AttachmentOptions options{slot, socket, part};
        if (options.count == 1) {
            p.choice(y, label, "Fixed", 0, 1, {});
            return;
        }
        const auto first = options.values[1];
        const auto note =
            part == Attachment::None
                ? std::format("{}   /   {}", attachment_name(first), attachment_effect(first))
                : std::string(attachment_effect(part));
        part = options.values[p.choice(y, label, attachment_name(part), options.index,
                                       options.count, note)];
    };
    row(334, "Optic", Socket::Optic, parts.optic);
    row(401, "Muzzle", Socket::Muzzle, parts.muzzle);
    row(468, "Grip", Socket::Grip, parts.grip);
    row(535, "Magazine", Socket::Magazine, parts.magazine);
}

void compare(const Panel& p, float width, const Arsenal& arsenal, const PlayerClass& saved,
             const PlayerClass& proposed, bool secondary) {
    const auto slot = [secondary](const PlayerClass& c) {
        return secondary ? c.secondary : c.primary;
    };
    if (slot(saved) >= arsenal.size() || slot(proposed) >= arsenal.size())
        return;
    const auto fitted = [&](const PlayerClass& c) {
        const auto id = slot(c);
        return fitted_weapon(arsenal.at(id), id, attachments_for(c, id));
    };
    const auto before = fitted(saved);
    const auto after = fitted(proposed);
    const float mid = width * 0.63f;
    text(p.draw, p.at(16, 392), 18 * p.s, muted, "WEAPON STATS", kLeft, true);
    text(p.draw, p.at(mid, 392), 18 * p.s, muted, "CURRENT", kRight, true);
    text(p.draw, p.at(width - 16, 392), 18 * p.s, accent, "PROPOSED", kRight, true);
    float y = 419;
    const auto row = [&](std::string_view label, std::string_view current, std::string_view next) {
        if (next != current)
            p.draw->AddRectFilled(p.at(0, y - 13), p.at(width, y + 13), IM_COL32(255, 207, 69, 25));
        text(p.draw, p.at(16, y), 18 * p.s, muted, label, kLeft);
        text(p.draw, p.at(mid, y), 20 * p.s, white, current, kRight, true);
        text(p.draw, p.at(width - 16, y), 20 * p.s, next != current ? accent : white, next, kRight,
             true);
        y += 27;
    };
    const auto aim_time = [](const WeaponConfig& gun, Perk perk) {
        return supports_ads(gun)
                   ? std::format("{:.0f} ms",
                                 1000 * draw_seconds(gun.ads_seconds, perk == Perk::Quickdraw))
                   : "-";
    };
    const auto fov = [](const WeaponConfig& gun) {
        return supports_ads(gun) ? std::format("{:.0f}%", gun.ads_fov_scale * 100) : "-";
    };
    row("Weapon", kWeaponLabels[slot(saved)], kWeaponLabels[slot(proposed)]);
    row("Aim time", aim_time(before, saved.perk), aim_time(after, proposed.perk));
    row("Aimed FOV", fov(before), fov(after));
    row("Recoil scale", std::format("{:.1f}%", before.recoil_scale * 100),
        std::format("{:.1f}%", after.recoil_scale * 100));
    row("Hip spread", std::format("{:.2f} deg", before.spread_degrees),
        std::format("{:.2f} deg", after.spread_degrees));
    row("Range", std::format("{:.1f} m", before.range), std::format("{:.1f} m", after.range));
    row("Magazine", std::to_string(before.magazine_size), std::to_string(after.magazine_size));
    row("Reload", std::format("{:.2f} s", before.reload_seconds),
        std::format("{:.2f} s", after.reload_seconds));
}

void preview(const Panel& p, float width, const MenuStatus& status, const PlayerClass& saved,
             const PlayerClass& proposed, bool secondary, float& yaw, bool compact) {
    const auto slot = secondary ? proposed.secondary : proposed.primary;
    const auto parts = attachments_for(proposed, slot);
    const float top = compact ? 154.0f : 99.0f;
    p.draw->AddRectFilled(p.at(0, top), p.at(width, 638), panel, 3 * p.s);
    if (!compact) {
        text(p.draw, p.at(16, 122), 28 * p.s, white, kWeaponLabels[slot], kLeft, true);
        text(p.draw, p.at(width - 16, 122), 17 * p.s, muted, "DRAG OR TAP TO ROTATE", kRight, true);
    }
    const float x = width * 0.5f;
    ImGui::SetCursorScreenPos(p.at(0, 154));
    const bool turn =
        ImGui::InvisibleButton("turn", {width * p.s, 188 * p.s}, ImGuiButtonFlags_EnableNav);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    constexpr float pi = std::numbers::pi_v<float>;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
        yaw += ImGui::GetIO().MouseDelta.x * 2 * pi / (width * p.s);
    else if (turn && (!ImGui::IsItemHovered() || ImGui::GetMouseDragDelta().x == 0.0f))
        yaw += pi / 6;
    yaw = std::remainder(yaw, 2 * pi);
    const auto skin =
        status.net ? status.net->cosmetics(status.net->my_id()).skin : std::uint8_t{0};
    const auto texture = status.preview ? status.preview->draw(slot, parts, skin, yaw) : 0;
    if (texture) {
        const float w = std::min(width - 24, 530.0f) * 0.5f;
        const float h = w / 2.65f;
        p.draw->AddImage(texture, p.at(x - w, 246 - h), p.at(x + w, 246 + h), {0, 1}, {1, 0});
    } else {
        text(p.draw, p.at(x, 246), 22 * p.s, muted, "Weapon preview unavailable", kCenter);
    }
    text(p.draw, p.at(x, 358), 18 * p.s, accent, parts_list(parts), kCenter, true);
    p.draw->AddLine(p.at(16, 374), p.at(width - 16, 374), line);
    if (status.arsenal)
        compare(p, width, *status.arsenal, saved, proposed, secondary);
}

}  // namespace

bool ClassScreen::back() {
    if (inspect_)
        inspect_ = false;
    else if (edit_ != Edit::None)
        edit_ = Edit::None;
    else if (proposal_)
        proposal_.reset();
    else
        return false;
    return true;
}

bool ClassScreen::draw(ImVec2 origin, float scale, const MenuStatus& status, Settings& settings) {
    const Panel p{ImGui::GetWindowDrawList(), origin, scale};
    const auto available = (ImGui::GetIO().DisplaySize.x - 2 * origin.x) / scale;
    const bool compact = available < kPreviewX + kWidth;
    const bool sidearm = tab_ == Tab::Sidearm;
    if (!compact)
        inspect_ = false;
    if (compact && p.button(260, 122, 188, "inspect", inspect_ ? "BACK TO EDIT" : "VIEW STATS"))
        inspect_ = !inspect_;
    if (inspect_) {
        const auto& saved = settings.classes[settings.selected_class];
        text(p.draw, p.at(0, 122), 19 * scale, white, "DRAG OR TAP TO ROTATE", kLeft, true);
        preview(p, kWidth, status, saved, proposal_.value_or(saved), sidearm, yaw_, true);
        return false;
    }

    text(p.draw, p.at(0, 122), 52 * scale, white, "CLASSES", kLeft, true);
    const bool editing = edit_ != Edit::None;
    const bool choosing = !proposal_ && !editing;
    for (std::size_t i = 0; i < settings.classes.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const auto label = edit_ == Edit::Duplicate
                               ? std::format("{}  /  {}", i + 1, settings.class_names[i])
                               : settings.class_names[i];
        if (p.button(static_cast<float>(i) * kPitch, 181, 144, "class", label,
                     i == settings.selected_class, choosing))
            settings.selected_class = i;
        ImGui::PopID();
    }
    const auto selected = settings.selected_class;
    if (proposal_) {
        // Never write a preview to disk or send it to a live server until accepted.
        if (p.button(0, 232, 220, "apply", "APPLY CHANGES", true)) {
            settings.classes[selected] = *proposal_;
            proposal_.reset();
        }
        if (p.button(228, 232, 220, "discard", "DISCARD"))
            proposal_.reset();
    } else if (edit_ == Edit::Rename) {
        ImGui::SetCursorScreenPos(p.at(0, 211));
        ImGui::SetNextItemWidth(240 * scale);
        if (focus_name_) {
            ImGui::SetKeyboardFocusHere();
            focus_name_ = false;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10 * scale, 12 * scale});
        const bool submit = ImGui::InputText(
            "##name", name_.data(), name_.size(),
            ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopStyleVar();
        if (invalid_name_)
            p.draw->AddRect(p.at(0, 211), p.at(240, 253), danger);
        if (p.button(248, 232, 88, "save", "SAVE", true) || submit) {
            invalid_name_ = !settings.rename_class(selected, name_.data());
            if (!invalid_name_)
                edit_ = Edit::None;
        }
        if (p.button(344, 232, 104, "cancel", "CANCEL"))
            edit_ = Edit::None;
    } else if (edit_ == Edit::Duplicate) {
        float x = 0;
        for (std::size_t i = 0; i < settings.classes.size(); ++i) {
            if (i == selected)
                continue;
            ImGui::PushID(static_cast<int>(i));
            if (p.button(x, 232, 144, "copy", std::format("REPLACE {}", i + 1)) &&
                settings.duplicate_class(selected, i))
                edit_ = Edit::None;
            ImGui::PopID();
            x += kPitch;
        }
        if (p.button(304, 232, 144, "cancel", "CANCEL"))
            edit_ = Edit::None;
    } else if (edit_ == Edit::Reset) {
        if (p.button(0, 232, 220, "confirm", "CONFIRM RESET") && settings.reset_class(selected))
            edit_ = Edit::None;
        if (p.button(228, 232, 220, "cancel", "CANCEL"))
            edit_ = Edit::None;
    } else {
        if (p.button(0, 232, 144, "rename", "RENAME")) {
            const auto& label = settings.class_names[selected];
            name_.fill(0);
            label.copy(name_.data(), kMaxClassNameLength);
            focus_name_ = true;
            invalid_name_ = false;
            edit_ = Edit::Rename;
        }
        if (p.button(152, 232, 144, "duplicate", "DUPLICATE"))
            edit_ = Edit::Duplicate;
        if (p.button(304, 232, 144, "reset", "RESET"))
            edit_ = Edit::Reset;
    }

    ImGui::BeginDisabled(editing);
    if (p.button(0, 286, 144, "loadout", "LOADOUT", tab_ == Tab::Loadout))
        tab_ = Tab::Loadout;
    if (p.button(152, 286, 144, "primary", "PRIMARY", tab_ == Tab::Primary))
        tab_ = Tab::Primary;
    if (p.button(304, 286, 144, "sidearm", "SIDEARM", tab_ == Tab::Sidearm))
        tab_ = Tab::Sidearm;

    auto& saved = settings.classes[settings.selected_class];
    auto candidate = proposal_.value_or(saved);
    if (tab_ == Tab::Loadout)
        loadout(p, candidate);
    else if (tab_ == Tab::Primary)
        attachments(p, candidate.primary, candidate.primary_parts);
    else
        attachments(p, candidate.secondary, candidate.secondary_parts);
    if (candidate == saved)
        proposal_.reset();
    else
        proposal_ = candidate;

    bool start = false;
    if (status.context == MenuContext::Lobby) {
        start = p.button(0, 617, kWidth, "range",
                         proposal_ ? "APPLY AND TRY AT FIRING RANGE" : "FIRING RANGE", true);
        if (start)
            saved = candidate;
    } else {
        const auto* net = status.net;
        const bool blocked = net && !allowed_primary(candidate, net->rules());
        const bool limited =
            net && (net->rules().weapons != HouseRules{}.weapons || !net->rules().grenades);
        text(p.draw, p.at(0, 606), 19 * scale, blocked ? danger : accent,
             blocked   ? "PRIMARY NOT ALLOWED THIS MATCH"
             : limited ? "HOUSE RULES LIMIT WEAPONS OR GRENADES"
                       : "SELECTION TAKES EFFECT NEXT SPAWN",
             kLeft, true);
        text(p.draw, p.at(0, 630), 17 * scale, muted,
             "Search uses perks only. Fixed kits skip classes.", kLeft);
    }
    ImGui::EndDisabled();
    if (!compact) {
        const Panel right{p.draw, p.at(kPreviewX, 0), scale};
        preview(right, std::min(600.0f, available - kPreviewX), status, saved, candidate,
                tab_ == Tab::Sidearm, yaw_, false);
    }
    return start;
}

}  // namespace game
