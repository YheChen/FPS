#pragma once

#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/settings.h"
#include "game/shared/protocol.h"

namespace game {

struct PingInput {
    bool pressed;
    bool held;
    glm::vec2 motion;
};

PingInput read_ping_input(const eng::InputState& input, const Settings& settings);

class PingWheel {
public:
    // A press owns the mouse through the release frame, even when a quick
    // tap starts and ends between two renders. Losing control cancels it.
    std::optional<Callout> update(PingInput input, double now, bool enabled);
    bool captures_look() const { return captured_; }
    bool open() const { return open_; }
    std::optional<Callout> selection() const;
    glm::vec2 cursor() const { return cursor_; }

private:
    std::optional<double> pressed_at_;
    bool captured_ = false;
    bool open_ = false;
    glm::vec2 cursor_{0.0f};  // Unit disc, positive Y down.
};

std::string_view ping_label(Callout callout, PingKind kind);

struct PingMarker {
    PingMsg ping;
    double seconds_left;
};

class PingMarkers {
public:
    void add(const PingMsg& ping);
    void advance(double seconds);
    std::span<const PingMarker> active() const { return live_; }

private:
    std::vector<PingMarker> live_;
};

struct PingArrow {
    glm::vec2 tip;
    glm::vec2 direction;
};

// Empty for a point inside the view. Clip space retains orientation even
// for points behind the camera, where the perspective divide would flip it.
std::optional<PingArrow> ping_arrow(glm::vec4 clip, glm::vec2 screen, float inset);

}  // namespace game
