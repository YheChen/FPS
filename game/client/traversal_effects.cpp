#include "game/client/traversal_effects.h"

#include <cmath>

namespace game {
namespace {
eng::EmitParams sparks(glm::vec3 position, bool portal) {
    eng::EmitParams p;
    p.position = position + glm::vec3{0, 0.08f, 0};
    p.color_start =
        portal ? glm::vec4{1.9f, 0.20f, 1.6f, 0.0f} : glm::vec4{2.4f, 1.2f, 0.15f, 0.0f};
    p.color_end = {};
    p.speed = 2.1f;
    p.cone_radians = 0.12f;
    p.size_start = 0.09f;
    p.lifetime_seconds = 0.58f;
    p.drag = 0.65f;
    p.count = 2;
    return p;
}
}  // namespace

void TraversalEffects::update(eng::ParticlePool& pool, const Traversal& traversal, float dt) {
    countdown_ -= dt;
    if (countdown_ > 0.0f)
        return;
    countdown_ = 0.055f;
    const auto emit = [&](glm::vec3 position, bool portal) {
        const float angle = static_cast<float>(sequence_ % 997) * 2.4f;
        const glm::vec3 rim{std::sin(angle), 0.0f, std::cos(angle)};
        pool.emit(sparks(position + rim * 0.65f, portal), ++sequence_);
    };
    for (const auto& pad : traversal.pads)
        emit(pad.position, false);
    for (const auto& portal : traversal.teleporters) {
        emit(portal.entry, true);
        emit(portal.exit, true);
    }
}

void TraversalEffects::burst(eng::ParticlePool& pool, glm::vec3 position, bool portal) {
    auto p = sparks(position, portal);
    p.count = 32;
    p.cone_radians = 1.25f;
    p.speed = 5.0f;
    p.drag = 2.8f;
    p.size_start = 0.14f;
    pool.emit(p, ++sequence_);
}
const char* TraversalEffects::observe(eng::ParticlePool& pool, const Traversal& traversal,
                                      std::uint8_t id, const RemoteSample& sample) {
    const auto previous = previous_[id];
    previous_[id] = sample;
    if (!previous || sample.tick < previous->tick ||
        sample.tick - previous->tick > 2u * kSnapshotDivisor ||
        (sample.flags & previous->flags & kFlagAlive) == 0)
        return nullptr;
    if (sample.teleport_cooldown > previous->teleport_cooldown) {
        burst(pool, sample.position, true);
        return "teleport.wav";
    }
    if ((previous->flags & kFlagOnGround) && !(sample.flags & kFlagOnGround) &&
        sample.position.y > previous->position.y) {
        for (const auto& pad : traversal.pads) {
            if (in_traversal_trigger(previous->position, pad.position, true)) {
                burst(pool, pad.position, false);
                return "jumppad.wav";
            }
        }
    }
    return nullptr;
}

}  // namespace game
