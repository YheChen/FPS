#pragma once

#include <algorithm>
#include <cmath>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"

namespace eng {

inline bool sound_blocked(const PhysicsWorld& world, glm::vec3 listener, glm::vec3 source) {
    // A footstep touches its own floor. Stop just short of the source so
    // that surface can't be mistaken for an intervening wall.
    constexpr float margin = 0.05f;
    const auto delta = source - listener;
    const float distance = glm::length(delta);
    return distance > margin &&
           world.raycast(listener, delta / distance, distance - margin).has_value();
}

struct SoundOcclusion {
    float amount = 0.0f;
    bool blocked = false;
    bool sampled = false;
    float elapsed = 0.0f;
};

inline void update_occlusion(SoundOcclusion& state, const PhysicsWorld& world, glm::vec3 listener,
                             glm::vec3 source, float dt) {
    // Resolve the attack of even a short sample before the first mix.
    // Later ray changes ease in over roughly three frames at 60 Hz.
    constexpr float period = 0.1f;
    constexpr float time_constant = 0.045f;
    if (!state.sampled) {
        state.blocked = sound_blocked(world, listener, source);
        state.amount = state.blocked ? 1.0f : 0.0f;
        state.sampled = true;
        return;
    }
    dt = std::max(0.0f, dt);
    state.elapsed += dt;
    if (state.elapsed >= period) {
        state.elapsed = std::fmod(state.elapsed, period);
        state.blocked = sound_blocked(world, listener, source);
    }
    const float target = state.blocked ? 1.0f : 0.0f;
    state.amount += (target - state.amount) * (1.0f - std::exp(-dt / time_constant));
}

inline float occlusion_gain(float amount) {
    return std::lerp(1.0f, 0.35f, amount);
}

inline float occlusion_cutoff(float amount, float sample_rate) {
    // Interpolate in octaves. Stay below Nyquist on lower-rate devices.
    const float open = std::min(20000.0f, sample_rate * 0.45f);
    return open * std::pow(1100.0f / open, amount);
}

}  // namespace eng
