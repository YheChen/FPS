#include "game/client/ping.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "game/shared/player_movement.h"

namespace game {

PingInput read_ping_input(const eng::InputState& input, const Settings& settings) {
    return {settings.pressed(input, Action::Ping) || settings.pressed(input, Action::PingAlt),
            settings.held(input, Action::Ping) || settings.held(input, Action::PingAlt),
            {input.mouse_dx(), input.mouse_dy()}};
}

std::optional<Callout> PingWheel::update(PingInput input, double now, bool enabled) {
    if (!enabled) {
        *this = {};
        return std::nullopt;
    }
    if (input.pressed && !pressed_at_) {
        pressed_at_ = now;
        cursor_ = {};
    }
    captured_ = pressed_at_.has_value();
    if (!pressed_at_)
        return std::nullopt;

    // Accumulate the drag from the press, so a flick before the wheel
    // appears still selects a sector. Bound it so reversing is easy.
    cursor_ += input.motion / 64.0f;
    cursor_ /= std::max(1.0f, glm::length(cursor_));
    open_ = now - *pressed_at_ >= 0.25;
    if (input.held)
        return std::nullopt;

    const auto request = open_ ? selection() : Callout::Auto;
    pressed_at_.reset();
    open_ = false;
    return request;
}

std::optional<Callout> PingWheel::selection() const {
    if (glm::length(cursor_) < 0.25f)
        return std::nullopt;  // Returning to the centre cancels a hold.
    if (std::abs(cursor_.x) > std::abs(cursor_.y))
        return cursor_.x > 0.0f ? Callout::Defend : Callout::OnMyWay;
    return cursor_.y > 0.0f ? Callout::Help : Callout::Enemy;
}

std::string_view ping_label(Callout callout, PingKind kind) {
    switch (callout) {
        case Callout::Enemy:
            return "Enemy here";
        case Callout::Defend:
            return "Defend here";
        case Callout::Help:
            return "Need help";
        case Callout::OnMyWay:
            return "On my way";
        case Callout::Auto:
            switch (kind) {
                case PingKind::Enemy:
                    return "Enemy here";
                case PingKind::Pickup:
                    return "Pickup here";
                case PingKind::Objective:
                    return "Objective here";
                case PingKind::Location:
                    return "Look here";
            }
    }
    return {};
}

void PingMarkers::add(const PingMsg& ping) {
    // Jitter can bring a replacement in before the old marker expires
    // locally. A sighting expires sooner than an earlier location ping.
    std::size_t count = 0;
    auto first_expiry = live_.end();
    for (auto it = live_.begin(); it != live_.end(); ++it) {
        if (it->ping.player != ping.player)
            continue;
        ++count;
        if (first_expiry == live_.end() || it->seconds_left < first_expiry->seconds_left)
            first_expiry = it;
    }
    if (count >= kMaxLivePings)
        live_.erase(first_expiry);
    live_.push_back({ping, ping_duration_ticks(ping.kind) / kTickRate});
}

void PingMarkers::advance(double seconds) {
    for (auto& marker : live_)
        marker.seconds_left -= seconds;
    std::erase_if(live_, [](const PingMarker& marker) { return marker.seconds_left <= 0.0; });
}

std::optional<PingArrow> ping_arrow(glm::vec4 clip, glm::vec2 screen, float inset) {
    if (clip.w > 0.0f && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w)
        return std::nullopt;
    const auto center = 0.5f * screen;
    const auto extent = center - inset;
    if (extent.x <= 0.0f || extent.y <= 0.0f)
        return std::nullopt;
    auto offset = glm::vec2{clip.x, -clip.y} * center;
    if (glm::length(offset) < 0.001f)
        offset = {0.0f, 1.0f};  // Directly behind us.
    const auto ratio = glm::abs(offset / extent);
    return PingArrow{center + offset / std::max(ratio.x, ratio.y), glm::normalize(offset)};
}

}  // namespace game
