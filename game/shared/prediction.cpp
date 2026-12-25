#include "game/shared/prediction.h"

#include <cmath>
#include <cstdint>
#include <optional>

#include "engine/core/log.h"
#include "game/shared/door_collision.h"
#include "game/shared/lift_motion.h"

namespace game {

Prediction::Prediction(eng::PhysicsWorld& world, const glm::vec3& spawn, const Traversal& traversal,
                       const MoveConfig& movement)
    : world_(&world), controller_(world, spawn), traversal_(traversal), movement_(movement) {
    configure_jump_pads(traversal_, movement_);
    state_.position = spawn;
    previous_state_ = state_;
}

void Prediction::track_doors(DoorCollision& collision, std::uint32_t opened) {
    doors_ = &collision;
    confirmed_doors_ = opened;
    if (pending_.empty()) {
        predicted_doors_ = opened;
        doors_->apply(*world_, opened);
    }
}

void Prediction::predict_door(const InputCommand& command) {
    const bool use = has_button(command, Button::Use);
    const bool pressed = use && !predicted_use_;
    predicted_use_ = use;
    if (!doors_ || !pressed)
        return;
    const auto index = usable_door(traversal_, *world_, state_, command, movement_);
    if (!index)
        return;
    const auto bit = std::uint32_t{1} << *index;
    if ((predicted_doors_ & bit) && blocks_door(traversal_.doors[*index], state_))
        return;
    predicted_doors_ ^= bit;
    doors_->apply(*world_, predicted_doors_);
}

TraversalEvent Prediction::tick(const InputCommand& command) {
    previous_state_ = state_;
    predict_door(command);
    const auto event = advance_player(state_, command, kTickSeconds, controller_, *world_,
                                      movement_, traversal_, ++predicted_tick_);
    if (event.exit_yaw) {
        // Never interpolate a camera path through the walls between gates.
        previous_state_ = state_;
        smoothing_offset_ = {};
    }
    pending_.push_back(command);
    if (pending_.size() > kMaxPending) {
        // Server has been silent for >2 seconds; stop growing.
        confirmed_use_ = has_button(pending_.front(), Button::Use);
        pending_.pop_front();
        eng::log::warn("Prediction: pending input overflow (server not acking)");
    }
    return event;
}

Prediction::ReconcileResult Prediction::reconcile(const glm::vec3& position,
                                                  const glm::vec3& velocity, bool on_ground,
                                                  std::uint32_t last_processed_seq) {
    return reconcile(PlayerState{position, velocity, on_ground}, last_processed_seq);
}

Prediction::ReconcileResult Prediction::reconcile(const PlayerState& authoritative,
                                                  std::uint32_t last_processed_seq,
                                                  std::optional<float> authoritative_yaw,
                                                  std::optional<std::uint32_t> server_tick) {
    ReconcileResult result;

    // Drop everything the server has already consumed.
    while (!pending_.empty() && pending_.front().sequence <= last_processed_seq) {
        confirmed_use_ = has_button(pending_.front(), Button::Use);
        pending_.pop_front();
    }

    const glm::vec3 predicted_position = state_.position;
    const bool predicted_teleport = state_.tech.teleport_cooldown > 0;

    // Rewind to the authoritative state and replay unacked inputs with the
    // exact shared movement code.
    state_ = authoritative;
    // One command runs per server tick. Command sequences and map ticks
    // can differ after packet loss, held inputs or a late join.
    predicted_tick_ =
        server_tick.value_or(predicted_tick_ - static_cast<std::uint32_t>(pending_.size()));
    sync_lifts(*world_, traversal_, predicted_tick_);
    predicted_use_ = confirmed_use_;
    predicted_doors_ = confirmed_doors_;
    if (doors_)
        doors_->apply(*world_, predicted_doors_);
    for (const InputCommand& command : pending_) {
        predict_door(command);
        const auto event = advance_player(state_, command, kTickSeconds, controller_, *world_,
                                          movement_, traversal_, ++predicted_tick_);
        if (event.exit_yaw) {
            authoritative_yaw = event.exit_yaw;
        }
    }
    // Replaying the same crossing on several delayed snapshots must
    // never undo turns the player has already made since arriving.
    const bool teleported = state_.tech.teleport_cooldown > 0;
    if (teleported && !predicted_teleport) {
        result.exit_yaw = authoritative_yaw;
    }
    result.replayed = pending_.size();
    result.error_meters = glm::length(predicted_position - state_.position);

    if (result.error_meters > 1e-4f) {
        result.corrected = true;
        if (result.error_meters > kSnapThresholdMeters || predicted_teleport != teleported) {
            // Teleport-sized error: snap, do not smooth.
            smoothing_offset_ = {0.0f, 0.0f, 0.0f};
        } else {
            // Carry the visual difference and decay it over ~100 ms.
            smoothing_offset_ += predicted_position - state_.position;
        }
        previous_state_ = state_;
    }
    return result;
}

void Prediction::update_smoothing(float dt) {
    const float decay = std::exp(-15.0f * dt);
    smoothing_offset_ *= decay;
    if (glm::dot(smoothing_offset_, smoothing_offset_) < 1e-8f) {
        smoothing_offset_ = {0.0f, 0.0f, 0.0f};
    }
}

void Prediction::reset(const glm::vec3& position, bool infected, std::uint32_t server_tick) {
    predicted_tick_ = server_tick;
    sync_lifts(*world_, traversal_, predicted_tick_);
    state_ = {};
    state_.infected = infected;
    state_.position = position;
    previous_state_ = state_;
    pending_.clear();
    confirmed_use_ = predicted_use_ = false;
    predicted_doors_ = confirmed_doors_;
    if (doors_)
        doors_->apply(*world_, predicted_doors_);
    smoothing_offset_ = {0.0f, 0.0f, 0.0f};
    controller_.set_position(position);
    controller_.set_velocity({0.0f, 0.0f, 0.0f});
}

}  // namespace game
