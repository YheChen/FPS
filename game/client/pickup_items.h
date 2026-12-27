#pragma once

#include <imgui.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include "engine/physics/physics_world.h"
#include "game/client/interaction_hud.h"
#include "game/client/pickup_prompt.h"
#include "game/shared/penetration.h"

#include "engine/rendering/camera.h"
#include "game/client/hud_layout.h"
#include "game/client/match_hud.h"
#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/health.h"
#include "game/shared/map_markers.h"

namespace game {

namespace pickup_ui {

struct Style {
    std::string_view name;
    glm::vec3 tint;
};

inline Style style(PickupKind kind) {
    switch (kind) {
        case PickupKind::SmallHealth:
            return {"Small health", {0.12f, 0.95f, 0.46f}};
        case PickupKind::LargeHealth:
            return {"Large health", {0.12f, 0.95f, 0.46f}};
        case PickupKind::Armor:
            return {"Armor", {0.18f, 0.58f, 1.0f}};
        case PickupKind::Ammo:
            return {"Ammo", {1.0f, 0.68f, 0.12f}};
    }
    return {};
}

inline void draw_armor(const NetClient& net, bool touch, const Settings& settings) {
    if (!net.self_alive() || net.self_armor() == 0) {
        return;
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const auto hud = hud_layout({display.x, display.y}, ui::scale(), settings, touch);
    const float s = hud.inventory_scale;
    if (s <= 0.0f || display.y <= 0.0f) {
        return;
    }
    const float x = hud.armor.x;
    const float y = hud.armor.y;
    auto* draw = ImGui::GetBackgroundDrawList();
    constexpr ImU32 blue = IM_COL32(113, 204, 255, 255);
    draw->AddRectFilled({x, y}, {hud.armor.right(), hud.armor.bottom()}, IM_COL32(11, 16, 23, 225));
    const auto label = std::format("ARMOR {}", net.self_armor());
    draw->AddText(nullptr, 15 * s, {x + 10 * s, y + 3 * s}, blue, label.c_str());
    draw->AddRectFilled({x + 98 * s, y + 8 * s}, {x + 202 * s, y + 14 * s},
                        IM_COL32(228, 238, 255, 50));
    const float fraction = static_cast<float>(net.self_armor()) / kMaxArmor;
    draw->AddRectFilled({x + 98 * s, y + 8 * s}, {x + (98 + 104 * fraction) * s, y + 14 * s}, blue);
}

}  // namespace pickup_ui

// Submit unit-cube parts to the same lit and shadow passes as the arena.
// Render time affects only the hover and spin. Both visibility and cooldown
// come directly from the latest snapshot.
template <class Cube>
void submit_pickups(const auto& net, std::span<const PickupSpawn> layout, float seconds,
                    Cube cube) {
    if (!net.has_pickup_state(layout.size())) {
        return;
    }
    constexpr glm::vec3 dark{0.04f, 0.06f, 0.10f};
    constexpr glm::vec3 light{0.90f, 0.94f, 1.0f};
    for (std::size_t i = 0; i < layout.size(); ++i) {
        const auto& item = layout[i];
        const auto tint = pickup_ui::style(item.kind).tint;
        const auto base = glm::translate(glm::mat4{1.0f}, item.position);
        const auto ticks = net.pickup_ticks()[i];
        // A pad remains when the item is gone. Its stripe fills as the
        // server counts down, visible even outside the label distance.
        cube(glm::scale(base, {0.76f, 0.06f, 0.76f}), dark);
        const float fill =
            1.0f - static_cast<float>(ticks) / static_cast<float>(item.respawn_ticks);
        if (fill > 0.0f) {
            auto strip = glm::translate(base, {0.0f, 0.035f, 0.0f});
            cube(glm::scale(strip, {0.70f * fill, 0.01f, 0.16f}), tint);
        }
        if (ticks != 0) {
            continue;
        }
        const float phase = seconds * 1.7f + static_cast<float>(i);
        const float height = 0.62f + 0.08f * std::sin(phase * 1.5f);
        const auto pivot =
            glm::rotate(glm::translate(base, {0.0f, height, 0.0f}), phase, {0.0f, 1.0f, 0.0f});
        const auto part = [&](glm::vec3 offset, glm::vec3 size, glm::vec3 color) {
            cube(glm::scale(glm::translate(pivot, offset), size), color);
        };
        switch (item.kind) {
            case PickupKind::SmallHealth:
            case PickupKind::LargeHealth: {
                const float size = item.kind == PickupKind::LargeHealth ? 0.62f : 0.42f;
                // Pale case with a raised cross on both faces.
                part({}, {size, size * 0.78f, 0.19f}, light);
                part({}, {size * 0.18f, size * 0.60f, 0.21f}, tint);
                part({}, {size * 0.60f, size * 0.18f, 0.22f}, tint);
                break;
            }
            case PickupKind::Armor:
                part({}, {0.52f, 0.45f, 0.22f}, tint);
                part({0.0f, -0.07f, 0.0f}, {0.53f, 0.09f, 0.24f}, dark);
                for (float side : {-0.16f, 0.16f}) {
                    part({side, 0.23f, 0.0f}, {0.12f, 0.18f, 0.20f}, tint);
                }
                break;
            case PickupKind::Ammo:
                part({}, {0.60f, 0.36f, 0.32f}, dark);
                part({0.0f, 0.15f, 0.0f}, {0.64f, 0.08f, 0.36f}, tint);
                for (float x : {-0.12f, 0.0f, 0.12f}) {
                    part({x, -0.04f, 0.0f}, {0.06f, 0.16f, 0.34f}, tint);
                }
                break;
        }
    }
}

inline void draw_pickup_hud(const NetClient& net, const eng::Camera& camera,
                            std::span<const PickupSpawn> layout, bool touch,
                            const Settings& settings, const eng::PhysicsWorld& world,
                            const Loadout& loadout, const Arsenal& arsenal, bool active) {
    if (!net.has_pickup_state(layout.size()) || net.match_phase() != MatchPhase::Playing) {
        return;
    }
    const Health hp{net.self_health(), 100.0f * net.rules().health_scale,
                    static_cast<float>(net.self_armor())};
    const auto target =
        active
            ? pickup_prompt(layout, net.pickup_ticks(), hp, loadout, arsenal, camera.position,
                            camera.forward(),
                            [&](glm::vec3 p) { return blast_visible(world, camera.position, p); })
            : std::nullopt;
    for (std::size_t i = 0; i < layout.size(); ++i) {
        const auto& item = layout[i];
        const auto ticks = net.pickup_ticks()[i];
        if (glm::distance(item.position, camera.position) > (ticks == 0 ? 5.0f : 12.0f)) {
            continue;
        }
        const auto style = pickup_ui::style(item.kind);
        if (target && i == target->index) {
            draw_interaction(camera, item.position + glm::vec3{0, 0.62f, 0},
                             std::format("{}  /  {}", style.name,
                                         target->useful ? "Walk over to collect" : "Already full"),
                             !target->useful);
            continue;
        }
        const auto label = ticks == 0 ? std::string(style.name)
                                      : std::format("{}  {}s", style.name, (ticks + 59) / 60);
        draw_world_label(camera, item.position + glm::vec3{0.0f, 1.16f, 0.0f}, label, style.tint);
    }
    pickup_ui::draw_armor(net, touch, settings);
}

}  // namespace game
