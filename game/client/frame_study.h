#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <string>

#include "engine/rendering/camera.h"

namespace game {

// Drive animation from the frame index, never from the time under test.
// After measuring, keep the final pose for the pass probes and screenshot.
class FrameStudy {
public:
    static constexpr std::size_t kWarmup = 12;
    static constexpr std::size_t kSamples = 72;
    static constexpr std::size_t kProbes = 4;
    enum class Pass : std::size_t { Shadow, Occlusion, World, Resolve };
    bool profiling() const { return frame_ >= kWarmup + kSamples && !complete(); }
    bool complete() const { return frame_ >= kWarmup + kSamples + kProbes; }
    bool final_frame() const { return frame_ + 1 == kWarmup + kSamples + kProbes; }
    float seconds() const {
        return static_cast<float>(std::min(frame_, kWarmup + kSamples - 1)) / 60.0f;
    }

    // Strafe along the sorter in Cold Store, looking back across the belt.
    void cold_store(eng::Camera& camera) const {
        const float t = static_cast<float>(std::min(frame_, kWarmup + kSamples - 1)) /
                        static_cast<float>(kWarmup + kSamples - 1);
        camera.position = {-4.5f + 6.0f * t, 1.65f, 14.5f - 0.5f * t};
        camera.yaw = 0.65f - 0.90f * t;
        camera.pitch = 0.03f;
    }

    void begin_probe(double time) { marker_ = time; }
    void mark(Pass pass, double time) {
        costs_[static_cast<std::size_t>(pass)] +=
            1000.0 * (time - marker_) / static_cast<double>(kProbes);
        marker_ = time;
    }
    // Intervals between swaps include CPU, driver and presentation waits.
    // Synchronous stage probes are deliberately outside this distribution.
    bool present(double time, int draws) {
        if (complete())
            return false;
        if (frame_ >= kWarmup && frame_ < kWarmup + kSamples) {
            samples_[frame_ - kWarmup] = (time - previous_) * 1000.0;
            draws_ += static_cast<double>(draws) / static_cast<double>(kSamples);
        }
        previous_ = time;
        ++frame_;
        return complete();
    }
    struct Times {
        double median, p95;
    };
    Times times() const {
        auto sorted = samples_;
        std::sort(sorted.begin(), sorted.end());
        return {(sorted[kSamples / 2 - 1] + sorted[kSamples / 2]) * 0.5,
                sorted[(95 * kSamples + 99) / 100 - 1]};
    }
    std::string report(int width, int height) const {
        const auto values = times();
        return std::format(
            R"({{"frames":{},"median_ms":{:.3f},"p95_ms":{:.3f},"width":{},"height":{},"draws":{:.2f},"shadow_ms":{:.3f},"ao_ms":{:.3f},"world_ms":{:.3f},"resolve_ms":{:.3f}}})",
            kSamples, values.median, values.p95, width, height, draws_, costs_[0], costs_[1],
            costs_[2], costs_[3]);
    }

private:
    std::size_t frame_ = 0;
    double previous_ = 0;
    double marker_ = 0;
    double draws_ = 0;
    std::array<double, kSamples> samples_{};
    std::array<double, 4> costs_{};
};
}  // namespace game
