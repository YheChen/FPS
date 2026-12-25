#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace eng {

// Final mix, after the master gain and flash filter. Use the loudest
// channel's gain on the whole frame so clipping cannot move the stereo
// image. Immediate attack catches even a single transient. Release over
// roughly 80 ms, carrying the envelope across callback boundaries.
class MixLimiter {
public:
    void process(std::span<float> samples, std::size_t channels, std::uint32_t sample_rate) {
        if (channels == 0 || sample_rate == 0)
            return;
        const float release = 1.0f - std::exp(-1.0f / (0.08f * static_cast<float>(sample_rate)));
        while (samples.size() >= channels) {
            const auto frame = samples.first(channels);
            float peak = 0.0f;
            for (float& value : frame) {
                if (!std::isfinite(value))
                    value = 0.0f;
                peak = std::max(peak, std::abs(value));
            }
            gain_ += (1.0f - gain_) * release;
            constexpr float ceiling = 0.98f;
            if (peak * gain_ > ceiling)
                gain_ = ceiling / peak;
            for (float& value : frame)
                value *= gain_;
            samples = samples.subspan(channels);
        }
    }

private:
    float gain_ = 1.0f;
};

// A separate fade on the music bus lets the user's volume and each
// track's own fade change during speech. Only send an edge to the mixer.
// Reissuing a fade on every draw would keep restarting its ramp.
class MusicDuck {
public:
    struct Fade {
        float target;
        std::uint32_t milliseconds;
    };

    std::optional<Fade> update(bool announcer, bool chat, float dt) {
        hold_ = announcer || chat ? 0.12f : std::max(0.0f, hold_ - std::max(dt, 0.0f));
        const bool next = hold_ > 0.0f;
        if (ducked_ == next)
            return std::nullopt;
        ducked_ = next;
        return ducked_ ? Fade{0.28f, 25} : Fade{1.0f, 260};
    }

private:
    float hold_ = 0.0f;
    bool ducked_ = false;
};

}  // namespace eng
