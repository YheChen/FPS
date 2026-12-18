#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include "game/shared/interpolation.h"
#include "game/shared/protocol.h"

#include "engine/rendering/particle_sim.h"
#include "game/shared/traversal.h"

namespace game {

// The timer only drives idle motes. Bursts are tied to actual crossings.
class TraversalEffects {
public:
    void update(eng::ParticlePool& pool, const Traversal& traversal, float dt);
    void burst(eng::ParticlePool& pool, glm::vec3 position, bool portal);

    // Detect effects from visible poses only. No global announcements
    // that might reveal players withheld by the visibility filter.
    const char* observe(eng::ParticlePool& pool, const Traversal& traversal, std::uint8_t id,
                        const RemoteSample& sample);

private:
    std::array<std::optional<RemoteSample>, kMaxPlayers> previous_{};
    float countdown_ = 0.0f;
    std::uint32_t sequence_ = 0;
};

}  // namespace game
