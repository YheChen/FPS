#pragma once

#include <array>
#include <cstddef>

#include <glm/glm.hpp>

#include "game/shared/footsteps.h"
#include "game/shared/surface.h"

namespace game {

struct FootfallClip {
    const char* file;
    float gain;
    float pitch;
};

inline FootfallClip footfall_clip(FootfallBank surface, const FootstepEvent& event) {
    struct Bank {
        std::array<const char*, kFootstepVariants> steps;
        const char* land;
    };
    static constexpr Bank banks[] = {
        {{"step1.wav", "step2.wav", "step3.wav", "step4.wav"}, "land.wav"},
        {{"step_metal1.wav", "step_metal2.wav", "step_metal3.wav", "step_metal4.wav"},
         "land_metal.wav"},
        {{"step_wood1.wav", "step_wood2.wav", "step_wood3.wav", "step_wood4.wav"},
         "land_wood.wav"}};
    const auto& bank = banks[static_cast<std::size_t>(surface)];
    if (event.landed)
        return {bank.land, event.land_gain, 1.0f};
    return {bank.steps[event.variant], event.gain, event.pitch};
}

inline float footfall_range(const FootstepEvent& event, const glm::vec3& velocity, bool crouching,
                            bool light_step, const MoveConfig& movement = kMove) {
    if (event.landed)
        return landing_hearing_range(event.land_gain, light_step);
    return footstep_hearing_range(glm::length(glm::vec2{velocity.x, velocity.z}), crouching,
                                  light_step, movement);
}

}  // namespace game
