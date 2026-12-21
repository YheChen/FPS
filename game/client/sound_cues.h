#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

#include <glm/glm.hpp>
#include "engine/audio/audio_engine.h"

namespace game {

// One bearing per 15 degrees per sound family. Multiple shots from one
// direction cannot occlude the rest of the display. Keep no source identity,
// world position or history after the current audio frame.
struct SoundCue {
    float bearing = 0.0f;  // clockwise, forward is zero
    float loudness = 0.0f;
    eng::SoundKind kind = eng::SoundKind::Other;
};
inline constexpr std::size_t kCueSectors = 24;
using SoundCues = std::array<SoundCue, kCueSectors * 3>;

inline SoundCues sound_cues(std::span<const eng::PlayingSound> playing, const glm::vec3& listener,
                            float yaw) {
    SoundCues cues{};
    constexpr float circle = 2.0f * std::numbers::pi_v<float>;
    for (const auto& source : playing) {
        if (source.kind == eng::SoundKind::Other || !(source.loudness > 0.0f) ||
            !(source.hearing_range > 0.0f))
            continue;
        const glm::vec3 delta = source.position - listener;
        if (glm::length(delta) > source.hearing_range || (delta.x == 0.0f && delta.z == 0.0f))
            continue;
        const float bearing = std::remainder(std::atan2(delta.x, -delta.z) - yaw, circle);
        if (!std::isfinite(bearing))
            continue;
        const auto sector = static_cast<std::size_t>(std::round((bearing / circle + 1.0f) *
                                                                static_cast<float>(kCueSectors))) %
                            kCueSectors;
        const std::size_t track = source.kind == eng::SoundKind::Zombie    ? 2u
                                  : source.kind == eng::SoundKind::Gunfire ? 1u
                                                                           : 0u;
        auto& cue = cues[sector + track * kCueSectors];
        if (source.loudness > cue.loudness)
            cue = {bearing, std::min(1.0f, source.loudness), source.kind};
    }
    return cues;
}

void draw_sound_cues(const SoundCues& cues);

}  // namespace game
