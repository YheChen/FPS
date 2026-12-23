#include "game/client/character_animation.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/core/assert.h"
#include "game/shared/player_movement.h"

namespace game {

void update_character_animation(CharacterAnimation& animation, const CharacterMotion& motion,
                                float run_speed, float dt) {
    if (!motion.alive) {
        // Keep corpses at the last visible position during spawn interpolation.
        if (!animation.dead) {
            animation.dead = true;
            animation.death_position = motion.position;
            animation.death_yaw = motion.yaw;
        }
        animation.death_time += dt;
        return;
    }
    if (animation.dead)
        animation = {};

    animation.stab.advance(dt);
    animation.last_velocity = motion.velocity;
    animation.pitch = motion.pitch;
    const glm::vec2 horizontal{motion.velocity.x, motion.velocity.z};
    const float speed = glm::length(horizontal);
    const float target = glm::clamp(speed / std::max(run_speed, 0.01f), 0.0f, 1.0f);
    const auto ease = [dt](float& current, float goal, float rate) {
        current += (goal - current) * std::min(1.0f, dt * rate);
    };
    ease(animation.move_weight, target, 9.0f);
    ease(animation.sprint_weight, motion.sprinting ? 1.0f : 0.0f, 9.0f);
    ease(animation.crouch_weight, motion.crouching ? 1.0f : 0.0f, 12.0f);

    const glm::vec2 forward{std::sin(motion.yaw), -std::cos(motion.yaw)};
    const glm::vec2 right{std::cos(motion.yaw), std::sin(motion.yaw)};
    const auto direction = speed > 0.05f ? horizontal / speed : forward;
    ease(animation.strafe, glm::dot(direction, right), 10.0f);

    // Keep the side-step cycling through a reversal of forward velocity.
    const float rate = glm::mix(1.0f, std::max(1.0f, speed / 3.0f), animation.move_weight);
    animation.cycle_time += dt * rate;
    animation.run_time += dt * rate * glm::clamp(glm::dot(direction, forward) * 3.0f, -1.0f, 1.0f);

    const bool was_airborne = animation.airborne;
    animation.sliding = motion.sliding;
    animation.mantling = motion.mantling;
    animation.airborne = !motion.on_ground;
    animation.air_time = motion.on_ground ? 0.0f : animation.air_time + dt;
    animation.land_time = was_airborne && motion.on_ground ? 0.0f : animation.land_time + dt;
}

CharacterAnimator::CharacterAnimator(const eng::Skeleton& skeleton,
                                     const std::vector<eng::AnimationClip>& clips)
    : skeleton_(skeleton),
      idle_(eng::find_clip(clips, "idle")),
      run_(eng::find_clip(clips, "run")),
      sprint_(eng::find_clip(clips, "sprint")),
      left_(eng::find_clip(clips, "strafe_left")),
      right_(eng::find_clip(clips, "strafe_right")),
      crouch_(eng::find_clip(clips, "crouch_idle")),
      shuffle_(eng::find_clip(clips, "crouch_move")),
      jump_(eng::find_clip(clips, "jump")),
      land_(eng::find_clip(clips, "land")),
      death_(eng::find_clip(clips, "death")),
      chest_(skeleton.find("chest")),
      head_(skeleton.find("head")),
      arm_l_(skeleton.find("arm_l_upper")),
      arm_r_(skeleton.find("arm_r_upper")),
      grip_(skeleton.find("hand_r")),
      stab_(skeleton) {
    if (!shuffle_)
        shuffle_ = crouch_;
    if (!jump_)
        jump_ = idle_;
    if (grip_ >= 0)
        grip_bind_ = glm::inverse(skeleton.joints()[static_cast<std::size_t>(grip_)].inverse_bind);
}

bool CharacterAnimator::valid() const {
    return idle_ && run_ && crouch_ && death_ && chest_ >= 0 && grip_ >= 0 &&
           skeleton_.joint_count() <= kMaxCharacterJoints;
}

eng::Pose& CharacterAnimator::sample(const CharacterAnimation& state) {
    if (!state.dead && state.sliding) {
        // Hold the leading knee up instead of shuffling at sprint speed.
        eng::sample_clip(skeleton_, *shuffle_, 0.0f, false, a_);
        return a_;
    }
    if (!state.dead && state.airborne && !state.mantling) {
        eng::sample_clip(skeleton_, *jump_, state.air_time, false, a_);
        return a_;
    }

    eng::sample_clip(skeleton_, *run_, state.run_time, true, stride_);
    if (sprint_ && state.sprint_weight > 0.0f) {
        const float phase = state.run_time / std::max(run_->duration_seconds, 0.01f);
        eng::sample_clip(skeleton_, *sprint_, phase * sprint_->duration_seconds, true, a_);
        eng::blend_poses(stride_, a_, state.sprint_weight, stride_);
    }
    const auto* strafe = state.strafe < 0.0f ? left_ : right_;
    if (strafe && state.strafe != 0.0f) {
        eng::sample_clip(skeleton_, *strafe, state.cycle_time, true, a_);
        eng::blend_poses(stride_, a_, std::abs(state.strafe), stride_);
    }
    eng::sample_clip(skeleton_, *idle_, state.cycle_time, true, a_);
    eng::blend_poses(a_, stride_, state.move_weight, grounded_);

    if (state.crouch_weight > 0.0f || state.mantling) {
        eng::sample_clip(skeleton_, *crouch_, state.cycle_time, true, a_);
        eng::sample_clip(skeleton_, *shuffle_, state.cycle_time, true, b_);
        eng::blend_poses(a_, b_, state.move_weight, crouched_);
        eng::blend_poses(grounded_, crouched_, state.crouch_weight, grounded_);
    }
    if (state.dead) {
        // One shot. A body without a physics slot holds the last key.
        eng::sample_clip(skeleton_, *death_, state.death_time, false, a_);
        eng::blend_poses(grounded_, a_, state.death_time / 0.15f, mixed_);
    } else if (state.mantling) {
        const float phase = std::min(1.0f, state.air_time / (kMantleTicks * kTickSeconds));
        eng::sample_clip(skeleton_, *jump_, phase * jump_->duration_seconds, false, a_);
        eng::blend_poses(a_, crouched_, 0.5f * std::sin(phase * std::numbers::pi_v<float>), mixed_);
    } else if (land_ && state.land_time < land_->duration_seconds) {
        eng::sample_clip(skeleton_, *land_, state.land_time, false, a_);
        const float weight = 1.0f - state.land_time / std::max(land_->duration_seconds, 0.01f);
        eng::blend_poses(grounded_, a_, weight, mixed_);
    } else {
        return grounded_;
    }
    return mixed_;
}

void CharacterAnimator::aim(eng::Pose& pose, float pitch) const {
    // Pitch about the character's right axis even if the parent is twisted
    // by the running cycle. Limit torso bend to keep the head over its hit
    // zone. Arms and neck take the rest of the turn independently.
    const auto turn = [&](int joint, float angle) {
        if (joint < 0)
            return;
        const auto index = static_cast<std::size_t>(joint);
        const auto frame = eng::parent_rotation(skeleton_, pose, index);
        const glm::vec3 axis = glm::conjugate(frame) * glm::vec3{1, 0, 0};
        pose.rotations[index] = glm::normalize(glm::angleAxis(angle, axis) * pose.rotations[index]);
    };
    const float bend = 0.22f * pitch;
    turn(chest_, bend);
    turn(head_, pitch * 0.65f - bend);
    turn(arm_l_, pitch - bend);
    turn(arm_r_, pitch - bend);
}

glm::mat4 CharacterAnimator::hand(std::span<const glm::mat4> matrices) const {
    // Recover the socket's global transform from the skinning matrix.
    ENG_ASSERT(grip_ >= 0 && static_cast<std::size_t>(grip_) < matrices.size());
    return matrices[static_cast<std::size_t>(grip_)] * grip_bind_;
}

int CharacterAnimator::operator()(const CharacterAnimation& state, std::vector<glm::mat4>& pool,
                                  glm::mat4& hand_out) {
    ENG_ASSERT(valid());
    auto& pose = sample(state);
    if (!state.dead) {
        stab_.apply(pose, state.stab.progress);
        if (state.pitch != 0.0f)
            aim(pose, state.pitch);
    }
    eng::pose_to_joint_matrices(skeleton_, pose, matrices_);
    hand_out = hand(matrices_);
    const int offset = static_cast<int>(pool.size());
    pool.insert(pool.end(), matrices_.begin(), matrices_.end());
    return offset;
}

}  // namespace game
