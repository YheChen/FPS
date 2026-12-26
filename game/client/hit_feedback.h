#pragma once

#include <imgui.h>

#include <algorithm>
#include <initializer_list>
#include <optional>

#include "game/client/combat_feedback.h"
#include "game/client/hud_colours.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/shared/protocol.h"

namespace game {

class HitFeedback {
public:
    void confirm(HitKind kind) { pulses_.confirm(kind); }
    void headshot() { pulses_.headshot(); }

    struct Cue {
        const char* file;
        float pitch;
    };

    std::optional<Cue> update(float dt) {
        const auto kind = pulses_.update(dt);
        if (!kind)
            return std::nullopt;
        if (*kind == HitKind::Kill)
            return Cue{"kill.wav", 1.0f};
        return Cue{"hit.wav", *kind == HitKind::Headshot ? 1.45f : 1.0f};
    }

    void draw(ImDrawList& overlay, ImVec2 center, const Settings& settings) const {
        const float body = pulses_.body();
        const float head = pulses_.head();
        const float kill = pulses_.kill();
        if (std::max({body, head, kill}) <= 0.0f)
            return;

        const float s = ui::scale() * settings.hud.scale;
        const auto at = [&](float x, float y) {
            return ImVec2{center.x + x * s, center.y + y * s};
        };
        // Silhouettes carry the same information without relying on colour.
        // The inner X, upper chevron and ring can all appear together.
        if (body > 0) {
            const int a = static_cast<int>(255 * body);
            const auto marker = ui::hud_tint(hitmarker_colour(settings.hud.hit_colour), a);
            for (float x : {-1.0f, 1.0f}) {
                for (float y : {-1.0f, 1.0f}) {
                    const auto from = at(x * 4, y * 4);
                    const auto to = at(x * 9, y * 9);
                    overlay.AddLine(from, to, IM_COL32(11, 16, 23, a), 4 * s);
                    overlay.AddLine(from, to, marker, 2 * s);
                }
            }
        }
        if (head > 0) {
            const int a = static_cast<int>(255 * head);
            const ImVec2 chevron[]{at(-10, -21), at(0, -28), at(10, -21)};
            overlay.AddPolyline(chevron, 3, IM_COL32(11, 16, 23, a), 0, 6 * s);
            overlay.AddPolyline(chevron, 3,
                                ui::hud_tint(hitmarker_colour(settings.hud.head_colour), a), 0,
                                3.5f * s);
        }
        if (kill > 0) {
            const int a = static_cast<int>(255 * kill);
            overlay.AddCircle(center, 16 * s, IM_COL32(11, 16, 23, a), 32, 5 * s);
            overlay.AddCircle(center, 16 * s,
                              ui::hud_tint(hitmarker_colour(settings.hud.kill_colour), a), 32,
                              3 * s);
        }
    }

private:
    HitPulses pulses_;
};

}  // namespace game
