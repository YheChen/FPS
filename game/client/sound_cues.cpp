#include "game/client/sound_cues.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>

#include "game/client/ui.h"

namespace game {

void draw_sound_cues(const SoundCues& cues) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x < 1.0f || size.y < 1.0f)
        return;
    const float s = std::min(ui::scale(), size.y / 500.0f);
    auto* draw = ImGui::GetBackgroundDrawList();
    for (const auto& cue : cues) {
        if (cue.loudness <= 0.0f)
            continue;
        const bool shot = cue.kind == eng::SoundKind::Gunfire;
        const bool zombie = cue.kind == eng::SoundKind::Zombie;
        const float level = std::sqrt(cue.loudness);
        const float width = s * (2.0f + level * 5.0f);
        const float arc = 0.040f + 0.085f * level;
        // One, two or three strokes keep each track distinct without colour.
        const float inset = shot ? 0.0f : zombie ? 30.0f : 15.0f;
        const ImVec2 radius{size.x * 0.5f - (26.0f + inset) * s,
                            size.y * 0.5f - (72.0f + inset) * s};
        const ImU32 ink = shot     ? ui::accent
                          : zombie ? IM_COL32(192, 246, 109, 255)
                                   : IM_COL32(111, 232, 251, 255);
        const auto stroke = [&](float begin, float end, ImU32 color, float thickness) {
            for (int i = 0; i <= 16; ++i) {
                const float angle =
                    cue.bearing + std::lerp(begin, end, static_cast<float>(i) / 16.0f);
                draw->PathLineTo({size.x * 0.5f + std::sin(angle) * radius.x,
                                  size.y * 0.5f - std::cos(angle) * radius.y});
            }
            draw->PathStroke(color, 0, thickness);
        };
        const auto segment = [&](float begin, float end) {
            stroke(begin, end, ui::panel, width + 3.0f * s);
            stroke(begin, end, ink, width);
        };
        if (shot) {
            segment(-arc, arc);
        } else if (zombie) {
            const float span = 0.024f + arc;
            segment(-span, -0.51f * span);
            segment(-0.22f * span, 0.22f * span);
            segment(0.51f * span, span);
        } else {
            segment(-arc, -0.013f);
            segment(0.013f, arc);
        }
    }
}

}  // namespace game
