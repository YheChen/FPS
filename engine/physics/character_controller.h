#pragma once

#include <memory>

#include <glm/glm.hpp>

namespace eng {

class PhysicsWorld;

struct CharacterConfig {
    float radius = 0.4f;          // capsule radius, meters
    float height = 1.8f;          // total standing height, meters
    float crouch_height = 1.15f;  // total crouched height, meters
    float max_slope_degrees = 50.0f;
    // Largest ledge walked up (and stuck to on the way down) without a
    // jump. Named here rather than buried in update() because the bots'
    // navigation grid (game/shared/nav.h) has to agree with it: a cell it
    // joins to its neighbour is one the controller can actually climb to.
    float step_height = 0.4f;
};

// Kinematic FPS character on Jolt's CharacterVirtual (ADR 0004). The game
// owns and integrates velocity (acceleration, friction, gravity, jumping);
// this class resolves collide-and-slide, stair stepping, and ground
// detection. `position()` is the character's FEET.
//
// Position and velocity are fully settable so client prediction can rewind
// and replay ticks (Milestone 7).
class CharacterController {
public:
    CharacterController(PhysicsWorld& world, const glm::vec3& feet_position,
                        const CharacterConfig& config = {});
    ~CharacterController();
    CharacterController(CharacterController&&) noexcept;
    CharacterController& operator=(CharacterController&&) noexcept;
    CharacterController(const CharacterController&) = delete;
    CharacterController& operator=(const CharacterController&) = delete;

    glm::vec3 position() const;
    void set_position(const glm::vec3& feet_position);

    glm::vec3 velocity() const;
    void set_velocity(const glm::vec3& velocity);

    bool on_ground() const;
    glm::vec3 ground_normal() const;

    // Sweeps the standing capsule between two feet positions without
    // disturbing the controller's current stance or contacts.
    bool standing_path_clear(PhysicsWorld& world, const glm::vec3& from, const glm::vec3& to) const;

    // Swaps between the pre-built standing and crouching capsules. Cheap (the
    // shapes are built once), so callers may set it every tick from game
    // state, keeping the controller a pure function of that state. Checking
    // for headroom before standing up is the caller's job.
    void set_crouched(PhysicsWorld& world, bool crouched);
    bool crouched() const { return crouched_; }
    float current_height() const { return crouched_ ? config_.crouch_height : config_.height; }

    // Recomputes contacts/ground state from the current position. MUST be
    // called after set_position when teleporting or replaying (prediction):
    // it makes update() a pure function of (position, velocity) instead of
    // depending on stale internal contact state.
    void refresh_ground(PhysicsWorld& world);

    // Moves by the current velocity for dt seconds, resolving collisions.
    // `gravity` is passed to Jolt for slope/stair handling; velocity
    // integration (including gravity) is the caller's responsibility.
    void update(PhysicsWorld& world, float dt, const glm::vec3& gravity);

    // Airborne slide with no stair step or ground snap. Resolve the incoming
    // velocity against the swept contacts and leave walkability unchanged.
    void update_sliding(PhysicsWorld& world, float dt, const glm::vec3& gravity);

    const CharacterConfig& config() const { return config_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    CharacterConfig config_;
    bool crouched_ = false;
};

}  // namespace eng
