#pragma once

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "engine/rendering/camera.h"
#include "game/client/weapon_effects.h"
#include "game/shared/weapon.h"

namespace game {

// The held weapon runs on the render clock. None of its motion feeds back into aim.
struct ViewmodelState {
    // Which weapon is drawn. 0xFF means "nothing yet", so the first frame
    // raises the starting weapon instead of silently skipping the animation.
    std::uint8_t slot = 0xFF;
    float raise_remaining = 0.0f;
    float raise_seconds = 0.0f;
    float reload_remaining = 0.0f;
    float reload_seconds = 0.0f;
    bool was_reloading = false;
    float recoil = 0.0f;
    float recoil_velocity = 0.0f;
    StabAnimation stab;
    int shots = 0;  // parity only, so consecutive kicks alternate sideways
    float bob_distance = 0.0f;
    float bob_weight = 0.0f;
    glm::vec3 last_position{0.0f};
    bool position_valid = false;
    // The aim the gun has caught up to. The gap to the camera's is the lag.
    float sway_yaw = 0.0f;
    float sway_pitch = 0.0f;
    bool sway_valid = false;
};

// Shared with the killcam so a wrap at pi never spins the long way around.
float shortest_yaw_delta(float from, float to);
void fire_viewmodel(ViewmodelState& state, const WeaponConfig& config, bool stab);
void update_viewmodel(ViewmodelState& state, const WeaponConfig& config, std::uint8_t slot,
                      bool reloading, bool quickdraw, const glm::vec3& position,
                      const glm::vec3& velocity, bool on_ground, float run_speed, float yaw,
                      float pitch, float dt);
glm::mat4 viewmodel_transform(const ViewmodelState& state, const eng::Camera& camera, float reach,
                              bool melee, float ads_fraction,
                              const std::optional<glm::vec3>& sight);

}  // namespace game
