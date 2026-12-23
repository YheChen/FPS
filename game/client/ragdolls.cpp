#include "game/client/ragdolls.h"

#include <cstdint>
#include <span>
#include <utility>

#include "engine/core/log.h"
#include "game/client/net_client.h"

namespace game {
namespace {

glm::vec3 impulse(const DeathImpact& hit, glm::vec3 chest) {
    const glm::vec3 direction = hit.origin ? chest - *hit.origin : hit.ray;
    const float length = glm::length(direction);
    if (length < 0.0001f)
        return {};
    const bool explosion = hit.source == KillSource::Grenade ||
                           hit.source == KillSource::Airstrike || hit.source == KillSource::Rocket;
    return direction * ((explosion ? 190.0f : 105.0f) / length);
}

}  // namespace

void Ragdolls::clear() {
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        remove(id);
}

void Ragdolls::remove(std::uint8_t player) {
    if (player >= slots_.size())
        return;
    auto& slot = slots_[player];
    if (slot.body)
        world_.remove_ragdoll(slot.body->handle);
    slot = {};
}

// Start the lifetime from the notification, even if visibility suppresses
// this player's pose or we have yet to interpolate to the death snapshot.
void Ragdolls::died(std::uint8_t player) {
    if (player < slots_.size()) {
        remove(player);
        slots_[player].age = 0.0f;
    }
}

bool Ragdolls::visible(std::uint8_t player) const {
    return player < slots_.size() && slots_[player].age < kLifetime;
}

void Ragdolls::advance(float dt) {
    bool live = false;
    for (std::uint8_t id = 0; id < slots_.size(); ++id) {
        auto& slot = slots_[id];
        if (!visible(id))
            continue;
        slot.age += dt;
        if (!visible(id)) {
            remove(id);
        } else if (slot.body && world_.ragdoll_active(slot.body->handle)) {
            live = true;
        }
    }
    if (live) {
        step_.advance(dt);
        while (step_.consume_tick())
            world_.step(static_cast<float>(step_.tick_seconds()));
    }
}

bool Ragdolls::needs_pose(std::uint8_t player) const {
    return player < slots_.size() && !slots_[player].attempted;
}

bool Ragdolls::skin(std::uint8_t player, const DeathImpact& hit, const glm::mat4& model,
                    glm::vec3 velocity, std::span<glm::mat4> matrices) {
    if (player >= slots_.size())
        return false;
    auto& slot = slots_[player];
    if (!slot.attempted) {
        slot.attempted = true;
        auto rig = eng::RagdollRig::create(skeleton_, model, matrices);
        if (!rig)
            return false;
        const auto& spine = rig->parts()[1];
        const glm::vec3 chest = (spine.start + spine.end) * 0.5f;
        // A teleport or a newly revealed track can give a spurious velocity.
        const float speed = glm::length(velocity);
        if (speed > 20.0f)
            velocity *= 20.0f / speed;
        const auto handle = world_.add_ragdoll(rig->parts(), velocity, impulse(hit, chest));
        if (!handle) {
            eng::log::warn(
                "Ragdoll: physics could not allocate a body for player {}, using death clip",
                player);
            return false;
        }
        rig->bind(world_.ragdoll_pose(*handle));
        slot.body = Body{*handle, std::move(*rig)};
        eng::log::info("Ragdoll: player {}", player);
    }
    if (!slot.body)
        return false;
    slot.body->rig.skin(world_.ragdoll_pose(slot.body->handle), matrices);
    return true;
}

}  // namespace game
