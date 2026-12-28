#pragma once

#include <array>
#include <cstddef>

#include "engine/rendering/postfx.h"
#include "engine/rendering/sky.h"

namespace eng {
struct NetSimConfig;
}

namespace game {

class NetClient;
struct PlayerState;
struct PredictionErrors;
struct Settings;

// Keep the frame graph current even when the diagnostics panel is closed.
class DebugHud {
public:
    void sample(double seconds);
    void draw(int draw_calls, const PlayerState& player, const NetClient* net,
              std::size_t pending_inputs, const PredictionErrors& errors,
              eng::NetSimConfig& sim_config, bool& draw_physics, bool& fly_mode, Settings& settings,
              const eng::PostFx& postfx, eng::PostFx::Settings& postfx_settings,
              eng::Sky::Params& sky_params) const;

private:
    std::array<float, 240> frame_ms_history{};
    std::size_t frame_ms_cursor = 0;
};

}  // namespace game
