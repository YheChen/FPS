#include "game/client/class_ui.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

#include "game/client/net_client.h"
#include "game/client/settings_store.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"

namespace game {

std::string_view perk_name(Perk perk) {
    switch (perk) {
        case Perk::Quickdraw:
            return "Quickdraw";
        case Perk::LightStep:
            return "Light Step";
        case Perk::FlakJacket:
            return "Flak Jacket";
        case Perk::Hardline:
            return "Hardline";
        case Perk::None:
            return "None";
    }
    return {};
}

std::string_view perk_description(Perk perk) {
    switch (perk) {
        case Perk::Quickdraw:
            return "Switch weapons and aim 30% faster.";
        case Perk::LightStep:
            return "Your footsteps are silent beyond 4 m.";
        case Perk::FlakJacket:
            return "Take half damage from explosions.";
        case Perk::Hardline:
            return "Earn each streak reward one kill earlier.";
        case Perk::None:
            return "This loadout has no perk.";
    }
    return {};
}

bool can_choose_class(const NetClient& net) {
    if (net.fixed_loadout() || net.downed(net.my_id()))
        return false;
    return net.match_phase() == MatchPhase::Warmup ||
           (net.match_phase() == MatchPhase::Playing && !net.self_alive() &&
            net.match_mode() != MatchMode::Infected);
}

void update_class_picker(NetClient& net, Settings& settings, const eng::InputState& input,
                         bool touch_change) {
    if (!can_choose_class(net) || !(touch_change || settings.pressed(input, Action::NextClass) ||
                                    settings.pressed(input, PadAction::NextClass)))
        return;
    settings.selected_class = (settings.selected_class + 1) % settings.classes.size();
    net.choose_class(settings.spawn_class());
    save_settings(settings);
}

void draw_class_picker(const NetClient& net, const Settings& settings, bool touch, bool gamepad) {
    if (!can_choose_class(net))
        return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float s = std::min(ui::scale(), display.x / 480.0f);
    if (s <= 0 || display.y <= 0)
        return;
    const bool warmup = net.match_phase() == MatchPhase::Warmup;
    const bool search = net.match_mode() == MatchMode::Search;
    // Below the warmup clock or the objective strip, clear of the kill cam.
    const float y = (warmup ? 69.0f : 148.0f) * s;
    const auto at = [&](float dx, float dy) {
        return ImVec2{display.x * 0.5f + dx * s, y + dy * s};
    };
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled(at(-174, 0), at(174, 55), ui::panel);
    draw->AddRectFilled(at(-174, 0), at(-170, 55), ui::accent);
    ui::text(draw, at(-158, 15), 17 * s, ui::accent,
             std::format("NEXT SPAWN   /   CLASS {}", settings.selected_class + 1), {0, 0.5f},
             true);
    const auto key =
        gamepad
            ? binding_name(settings.pad_bindings[static_cast<std::size_t>(PadAction::NextClass)])
            : binding_name(settings.bindings[static_cast<std::size_t>(Action::NextClass)]);
    ui::text(draw, at(160, 15), 15 * s, ui::muted,
             touch ? "TAP LIGHTNING" : std::format("[{}]  CHANGE", key), {1, 0.5f}, true);
    const auto preset = settings.spawn_class();
    const auto detail =
        search && !warmup
            ? std::format("{}   /   Buy gear next round", perk_name(preset.perk))
            : std::format("{}  /  {}  /  {}  /  {}", action_name(kWeaponActions[preset.primary]),
                          action_name(kWeaponActions[preset.secondary]),
                          preset.tactical == GrenadeKind::Smoke ? "Smoke" : "Flash",
                          perk_name(preset.perk));
    const float width = ui::measure(18 * s, detail, true).x;
    const float size = 18 * s * std::min(1.0f, 318 * s / width);
    ui::text(draw, at(-158, 37), size, ui::white, detail, {0, 0.5f}, true);
}

}  // namespace game
