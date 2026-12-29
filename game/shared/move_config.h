#pragma once

namespace game {

struct HouseRules;

struct MoveConfig {
    float max_speed = 6.0f;  // m/s horizontal, walking
    // Acceleration coefficients (1/s), Quake-style: the per-tick speed gain
    // is accel * target_speed * dt, and only ever closes the gap to the
    // target. Scaling with the target is what makes sprint actually faster -
    // with a fixed m/s^2 acceleration, friction alone would pin the terminal
    // speed to the same value no matter how high the cap was raised.
    float ground_accel = 10.0f;
    float air_accel = 2.0f;
    float max_air_speed = 12.0f;  // absolute horizontal cap, including strafe gains
    float max_slide_speed = 15.0f;
    float friction = 10.0f;    // 1/s exponential horizontal damping on ground
    float gravity = 20.0f;     // m/s^2 (snappier than 9.81 on purpose)
    float jump_speed = 7.0f;   // m/s -> apex ~1.2m
    float eye_height = 1.62f;  // camera above feet, standing

    // Sprint multiplies top speed but only while grounded and pushing
    // forward, so it cannot be used to strafe-dodge faster.
    float sprint_multiplier = 1.55f;
    // Crouch trades speed for a smaller silhouette.
    float crouch_multiplier = 0.45f;
    float crouch_eye_height = 1.0f;
    // Total capsule heights; must match CharacterConfig.
    float stand_height = 1.8f;
    float crouch_height = 1.15f;
    // A little slack so a player can always stand where they fit exactly.
    float stand_clearance_epsilon = 0.05f;

    // On steep banks retain the velocity along the contact plane.
    bool surf = false;

    bool operator==(const MoveConfig&) const = default;
};

inline constexpr MoveConfig kMove{};
// Holding the inward strafe can counter gravity on a 60 degree bank.
inline constexpr MoveConfig kSurfMove{.air_accel = 10.0f, .max_air_speed = 48.0f, .surf = true};

// Derive one config per match. The same conversion is used for live play,
// prediction and playback of recorded inputs.
MoveConfig move_config(const HouseRules& rules);

}  // namespace game
