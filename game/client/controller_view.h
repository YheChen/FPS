#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>

#include "game/client/net_client.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

inline std::uint8_t cycle_weapon(std::uint8_t current, const Arsenal& arsenal,
                                 const NetClient* net) {
    for (std::size_t offset = 1; offset <= arsenal.size(); ++offset) {
        const auto slot = static_cast<std::uint8_t>((current + offset) % arsenal.size());
        if (!net || net->owns_slot(slot))
            return slot;
    }
    return current;
}

// Only use players actually drawn. A radar ping, a teammate or a last known
// position cannot supply a target. The final chest ray is checked separately.
struct AssistTargets {
    std::array<glm::vec3, kMaxPlayers> chests{};
    std::size_t count = 0;

    void add(glm::vec3 feet, float height) {
        if (count < chests.size())
            chests[count++] = feet + glm::vec3{0, height * 0.68f, 0};
    }
    void gather(const NetClient& net, double render_tick) {
        for (const auto& [id, other] : net.players()) {
            if (id == net.my_id() || net.same_team(id) || !other.seen_in_snapshot)
                continue;
            const auto pose = other.history.sample(render_tick);
            if (pose && (pose->flags & kFlagAlive))
                add(pose->position, (pose->flags & kFlagCrouching) ? 1.15f : 1.8f);
        }
    }
    std::span<const glm::vec3> view() const { return {chests.data(), count}; }
};

}  // namespace game
