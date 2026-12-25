#include "game/client/damage_cues.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/penetration.h"

namespace game {

void draw_damage_cues(const DamageCues& cues, const NetClient& net, const eng::PhysicsWorld& world,
                      glm::vec3 chest, float yaw) {
    const auto size = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), size.x / 420, size.y / 360});
    const ImVec2 center{size.x / 2, size.y / 2};
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto arc = [&](float angle, float half, float radius, float time) {
        const auto alpha = static_cast<int>(225 * time / DamageCues::lifetime);
        draw->PathArcTo(center, radius * s, angle - half, angle + half);
        draw->PathStroke(IM_COL32(245, 64, 53, alpha), 0, 6 * s);
    };
    constexpr float pi = std::numbers::pi_v<float>;
    if (cues.unknown > 0)
        arc(0, pi, 74, cues.unknown);
    for (const auto& hit : cues.arcs)
        if (hit.remaining > 0)
            arc(hit.bearing - yaw - pi / 2, 0.45f, 86, hit.remaining);

    // Use the server's chest distance, team rule and cover ray. Test
    // cover last so distant or harmless ordnance costs no physics work.
    for (const auto& g : net.grenades()) {
        const auto d = g.position - chest;
        if (!dangerous_frag(g.kind, net.same_team(g.thrower), g.thrower == net.my_id(),
                            net.rules().headshots_only, glm::length(d)) ||
            !blast_visible(world, g.position, chest))
            continue;
        const float a = std::atan2(d.x, -d.z) - yaw;
        const auto at = [&](float r, float side) {
            return ImVec2{center.x + s * (std::sin(a) * r + std::cos(a) * side),
                          center.y + s * (-std::cos(a) * r + std::sin(a) * side)};
        };
        const auto p = at(117, 0);
        draw->AddTriangleFilled(at(146, 0), at(132, -8), at(132, 8), ui::danger);
        draw->AddCircleFilled(p, 16 * s, ui::ink);
        draw->AddCircle(p, 15 * s, ui::danger, 0, 2 * s);
        ui::text(draw, p, 23 * s, ui::white, "!", {0.5f, 0.5f}, true);
    }
}
}  // namespace game
