#include "game/client/surf_practice.h"

#include <imgui.h>

#include <algorithm>
#include <format>
#include <string>

#include "game/client/hud_bindings.h"
#include "game/client/settings.h"
#include "game/client/ui.h"

namespace game {

void draw_surf_practice(const HudBindings& hints) {
    const auto display = ImGui::GetIO().DisplaySize;
    if (display.x <= 0 || display.y <= 0)
        return;

    const auto header = std::format("SURF LAB     /     {}{} TO RETRY",
                                    hints.controller && !hints.touch ? "HOLD " : "", hints.use());
    const std::string tip =
        hints.touch ? "Run off the edge, then push the stick toward the bank"
        : hints.controller
            ? std::format("Sprint ({}) off the edge, then steer toward the bank",
                          hints.pad(PadAction::Sprint))
            : std::format("Sprint ({} + {}) off the edge, then strafe toward the bank ({} / {})",
                          hints.key(Action::Forward), hints.key(Action::Sprint),
                          hints.key(Action::Left), hints.key(Action::Right));

    const float width = std::max(ui::measure(18, header, true).x, ui::measure(18, tip).x) + 32;
    const float scale = std::min({ui::scale(), (display.x * 0.94f) / width, display.y / 420.0f});
    const float center = display.x * 0.5f;
    const float half = width * scale * 0.5f;
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled({center - half, 12 * scale}, {center + half, 72 * scale}, ui::panel,
                        3 * scale);
    constexpr ImVec2 middle{0.5f, 0.5f};
    ui::text(draw, {center, 31 * scale}, 18 * scale, ui::accent, header, middle, true);
    ui::text(draw, {center, 53 * scale}, 18 * scale, ui::white, tip, middle);
}

}  // namespace game
