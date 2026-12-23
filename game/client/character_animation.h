#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/animation/skeleton.h"
#include "game/client/weapon_effects.h"

namespace game {

inline constexpr std::size_t kMaxCharacterJoints = 32;

// Interpolated snapshots, recorded actors and the practice mannequin all
// use this input. None of the blended poses enter the simulation.
struct CharacterMotion {
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    float yaw = 0.0f;
    bool on_ground = true;
    bool crouching = false;
    bool alive = true;
    bool sliding = false;
    bool mantling = false;
    float pitch = 0.0f;
    bool sprinting = false;
};

struct CharacterAnimation {
    StabAnimation stab;
    float cycle_time = 0.0f;
    float run_time = 0.0f;  // Reverses when backpedalling.
    float move_weight = 0.0f;
    float sprint_weight = 0.0f;
    float strafe = 0.0f;  // -1 = left, +1 = right.
    float crouch_weight = 0.0f;
    float air_time = 0.0f;
    bool airborne = false;
    bool sliding = false;
    bool mantling = false;
    float land_time = 10.0f;  // A newly seen player has not just landed.
    float pitch = 0.0f;
    float death_time = 0.0f;
    bool dead = false;
    glm::vec3 death_position{0.0f};
    glm::vec3 last_velocity{0.0f};
    float death_yaw = 0.0f;
};

void update_character_animation(CharacterAnimation& animation, const CharacterMotion& motion,
                                float run_speed, float dt);

// The skeleton and clip bank outlive this sampler. Only one scratch set
// is needed across all players because the renderer retains the resulting
// matrices in a single pool, including for shadow passes.
class CharacterAnimator {
public:
    CharacterAnimator(const eng::Skeleton& skeleton, const std::vector<eng::AnimationClip>& clips);
    bool valid() const;

    // Append one complete skin, return its index and give the caller the
    // model-space grip used by the held weapon and its muzzle.
    int operator()(const CharacterAnimation& state, std::vector<glm::mat4>& pool,
                   glm::mat4& hand_out);
    glm::mat4 hand(std::span<const glm::mat4> matrices) const;

private:
    void aim(eng::Pose& pose, float pitch) const;
    eng::Pose& sample(const CharacterAnimation& state);

    const eng::Skeleton& skeleton_;
    const eng::AnimationClip *idle_, *run_, *sprint_, *left_, *right_, *crouch_, *shuffle_, *jump_,
        *land_, *death_;
    int chest_, head_, arm_l_, arm_r_, grip_;
    glm::mat4 grip_bind_{1.0f};
    StabArm stab_;
    eng::Pose a_, b_, stride_, grounded_, crouched_, mixed_;
    std::vector<glm::mat4> matrices_;
};

}  // namespace game
