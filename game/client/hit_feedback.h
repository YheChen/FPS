#pragma once

#include <imgui.h>

#include <algorithm>
#include <initializer_list>
#include <optional>

#include "game/shared/protocol.h"

namespace game {

// One crosshair, one sound per frame. When several pellets or targets
// connect together, keep the strongest confirmation (Kill > Headshot > Body).
class HitFeedback {
public:
    void confirm(HitKind kind) {
        if (!pending_ || kind > *pending_) {
            pending_ = kind;
        }
    }

    struct Cue {
        const char* file;
        float pitch;
    };

    std::optional<Cue> update(float dt) {
        if (!pending_) {
            remaining_ = std::max(0.0f, remaining_ - dt);
            return std::nullopt;
        }
        kind_ = *pending_;
        pending_.reset();
        remaining_ = kind_ == HitKind::Kill ? 0.35f : 0.18f;
        if (kind_ == HitKind::Kill) {
            return Cue{"kill.wav", 1.0f};
        }
        return Cue{"hit.wav", kind_ == HitKind::Headshot ? 1.45f : 1.0f};
    }

    void draw(ImDrawList& overlay, ImVec2 center) const {
        if (remaining_ <= 0.0f) {
            return;
        }
        const int alpha = static_cast<int>(255.0f * std::min(1.0f, remaining_ / 0.18f));
        const bool kill = kind_ == HitKind::Kill;
        const bool head = kind_ == HitKind::Headshot;
        const ImU32 color = kill   ? IM_COL32(255, 70, 70, alpha)
                            : head ? IM_COL32(255, 196, 64, alpha)
                                   : IM_COL32(255, 255, 255, alpha);
        const float outer = head || kill ? 15.0f : 12.0f;
        const float thickness = head || kill ? 3.0f : 2.0f;
        if (kill) {
            overlay.AddCircle(center, 10.0f, color, 24, 2.0f);
        }
        for (float sx : {-1.0f, 1.0f}) {
            for (float sy : {-1.0f, 1.0f}) {
                overlay.AddLine({center.x + sx * 5.0f, center.y + sy * 5.0f},
                                {center.x + sx * outer, center.y + sy * outer}, color, thickness);
            }
        }
    }

private:
    std::optional<HitKind> pending_;
    HitKind kind_ = HitKind::Body;
    float remaining_ = 0.0f;
};

}  // namespace game
