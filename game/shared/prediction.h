#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

#include <glm/glm.hpp>

#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"

// Client-side prediction with server reconciliation (ADR 0002). Lives in
// game/shared so it can be unit-tested headlessly.
//
// Flow per tick:   tick(cmd)            - simulate locally, remember cmd
// Per snapshot:    reconcile(server...) - rewind to the server's state and
//                  replay every input the server has not yet processed.
// The visual correction is exposed as a decaying smoothing offset so
// corrections never snap the camera.
namespace game {

class DoorCollision;

class Prediction {
public:
    Prediction(eng::PhysicsWorld& world, const glm::vec3& spawn, const Traversal& traversal = {},
               const MoveConfig& movement = kMove);

    const MoveConfig& movement() const { return movement_; }
    const PlayerState& state() const { return state_; }
    const PlayerState& previous_state() const { return previous_state_; }
    std::uint32_t predicted_tick() const { return predicted_tick_; }

    // The map owns the colliders. A fresh snapshot supplies the starting
    // mask when unacknowledged Use edges are replayed.
    void track_doors(DoorCollision& collision, std::uint32_t opened);
    std::uint32_t open_doors() const { return predicted_doors_; }

    // Predict one fixed tick locally and store the command for replay.
    TraversalEvent tick(const InputCommand& command);

    struct ReconcileResult {
        float error_meters = 0.0f;  // |predicted - replayed| at the newest tick
        bool corrected = false;
        std::size_t replayed = 0;
        // Set only when the original prediction missed a teleport.
        std::optional<float> exit_yaw;
    };

    // Rewind every timer and button edge. A correction during a mantle
    // must resume the server's chosen path even if a later input turns away.
    // Pass the snapshot tick on maps with lifts. The first pending command
    // will run on the next tick, regardless of its input sequence number.
    ReconcileResult reconcile(const PlayerState& authoritative, std::uint32_t last_processed_seq,
                              std::optional<float> authoritative_yaw = std::nullopt,
                              std::optional<std::uint32_t> server_tick = std::nullopt);
    ReconcileResult reconcile(const glm::vec3& position, const glm::vec3& velocity, bool on_ground,
                              std::uint32_t last_processed_seq);

    // Commands the server has not acknowledged yet (oldest first).
    const std::deque<InputCommand>& pending() const { return pending_; }

    // Visual smoothing: add to the rendered position; decays to zero.
    glm::vec3 smoothing_offset() const { return smoothing_offset_; }
    void update_smoothing(float dt);

    // Hard reset (respawn/teleport): clears pending inputs and smoothing.
    void reset(const glm::vec3& position, bool infected = false, std::uint32_t server_tick = 0);

    static constexpr std::size_t kMaxPending = 128;
    static constexpr float kSnapThresholdMeters = 2.0f;

private:
    void predict_door(const InputCommand& command);
    DoorCollision* doors_ = nullptr;
    std::uint32_t confirmed_doors_ = 0;
    std::uint32_t predicted_doors_ = 0;
    bool confirmed_use_ = false;
    bool predicted_use_ = false;
    eng::PhysicsWorld* world_;
    eng::CharacterController controller_;
    Traversal traversal_;
    MoveConfig movement_;
    PlayerState state_{};
    PlayerState previous_state_{};
    std::uint32_t predicted_tick_ = 0;
    std::deque<InputCommand> pending_;
    glm::vec3 smoothing_offset_{0.0f};
};

}  // namespace game
