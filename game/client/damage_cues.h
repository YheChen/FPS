#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include <glm/glm.hpp>

#include "game/shared/grenade.h"

namespace game {
class NetClient;

// Only keep a direction, never a reference to a player. Turning rotates
// the arc, while movement by the shooter after impact cannot move it.
struct DamageCues {
    struct Arc {
        float bearing = 0;
        float remaining = 0;
    };
    std::array<Arc, 6> arcs{};
    float unknown = 0;
    static constexpr float lifetime = 0.8f;

    void hit(std::optional<glm::vec3> offset) {
        if (!offset || (offset->x == 0 && offset->z == 0)) {
            unknown = lifetime;
            return;
        }
        const auto oldest = std::min_element(
            arcs.begin(), arcs.end(), [](auto a, auto b) { return a.remaining < b.remaining; });
        *oldest = {std::atan2(offset->x, -offset->z), lifetime};
    }
    void advance(float seconds) {
        for (auto& arc : arcs)
            arc.remaining = std::max(0.0f, arc.remaining - seconds);
        unknown = std::max(0.0f, unknown - seconds);
    }
};

inline bool dangerous_frag(GrenadeKind kind, bool teammate, bool self, bool heads_only,
                           float distance) {
    return kind == GrenadeKind::Frag && (self || !teammate) && !heads_only &&
           grenade_damage_at(distance) > 0;
}

void draw_damage_cues(const DamageCues& cues, const NetClient& net, const eng::PhysicsWorld& world,
                      glm::vec3 chest, float yaw);
}  // namespace game
