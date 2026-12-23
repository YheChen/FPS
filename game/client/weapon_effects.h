#pragma once

#include <algorithm>
#include <cstddef>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/animation/skeleton.h"
#include "game/shared/weapon.h"

namespace game {

// Only bullets leave tracers, wall sparks and bullet holes. A melee hit
// still has a ray for damage and blood. A rocket has its own trail.
constexpr bool fires_bullets(const WeaponConfig& weapon) {
    return !weapon.melee && !weapon.rocket;
}

struct StabAnimation {
    float progress = 1.0f;
    float rate = 0.0f;

    void start(const WeaponConfig& weapon) {
        progress = 0.0f;
        rate = 1.0f / weapon.stab_seconds();
    }
    void advance(float dt) { progress = std::min(1.0f, progress + dt * rate); }
};

struct StabPose {
    glm::vec3 offset;    // grip displacement in metres, right/up/forward
    glm::vec3 rotation;  // pitch, yaw and roll in radians
};

inline float stab_drive(float progress) {
    return glm::smoothstep(0.10f, 0.23f, progress);
}

// A short wind-up by the shoulder, a point-first thrust, then a slower
// pull down and back. The blade starts and finishes in its normal grip.
inline StabPose stab_pose(float progress) {
    const float drive = stab_drive(progress);
    const float pull = glm::smoothstep(0.28f, 0.73f, progress);
    const float windup = glm::smoothstep(0.0f, 0.10f, progress) - drive;
    const float thrust = drive - pull;
    const float recover = pull - glm::smoothstep(0.73f, 1.0f, progress);
    return {
        windup * glm::vec3{0.09f, 0.22f, -0.12f} + thrust * glm::vec3{-0.11f, 0.20f, 0.24f} +
            recover * glm::vec3{-0.04f, -0.03f, 0.02f},
        windup * glm::vec3{0.72f, 0.28f, -0.78f} + thrust * glm::vec3{-0.34f, 0.32f, 0.20f} +
            recover * glm::vec3{-0.12f, 0.18f, 0.35f},
    };
}

// Layer the same attack over locomotion for other players. The hand is an
// attachment joint. Counter-rotate it as the arm extends so the blade points
// at the opponent instead of swinging up along the forearm.
class StabArm {
public:
    explicit StabArm(const eng::Skeleton& rig)
        : rig_(rig),
          shoulder_(rig.find("arm_r_upper")),
          elbow_(rig.find("arm_r_lower")),
          wrist_(rig.find("wrist_r")),
          palm_(rig.find("palm_r")),
          grip_(rig.find("hand_r")) {}

    void apply(eng::Pose& pose, float progress) const {
        if (progress >= 1.0f || shoulder_ < 0 || elbow_ < 0 || grip_ < 0)
            return;
        const float weight = glm::smoothstep(0.0f, 0.10f, progress) *
                             (1.0f - glm::smoothstep(0.28f, 0.92f, progress));
        const auto bend = [&](int joint, glm::vec3 windup, glm::vec3 strike) {
            auto& rotation = pose.rotations[static_cast<std::size_t>(joint)];
            const auto target =
                glm::slerp(glm::quat(windup), glm::quat(strike), stab_drive(progress));
            rotation = glm::slerp(rotation, target, weight);
        };
        bend(shoulder_, {-0.45f, 0.0f, 0.58f}, {1.32f, 0.30f, 0.0f});
        bend(elbow_, {2.35f, 0.0f, 0.0f}, {0.35f, 0.0f, 0.0f});
        // Straighten the fingers and wrist from their two-handed grip. The
        // socket now hangs below both, so account for the whole chain.
        for (int joint : {wrist_, palm_})
            if (joint >= 0)
                bend(joint, glm::vec3{0.0f}, glm::vec3{0.0f});
        const auto grip = static_cast<std::size_t>(grip_);
        const auto frame = eng::parent_rotation(rig_, pose, grip);
        const auto target = glm::conjugate(frame) * glm::quat(stab_pose(progress).rotation);
        pose.rotations[grip] = glm::slerp(pose.rotations[grip], target, weight);
    }

private:
    const eng::Skeleton& rig_;
    int shoulder_;
    int elbow_;
    int wrist_;
    int palm_;
    int grip_;
};

}  // namespace game
