#include "game/shared/break_damage.h"

#include <algorithm>
#include <cstddef>
#include <span>

#include "game/shared/break_collision.h"

namespace game {

bool damage_cover(BreakState& state, std::span<const Breakable> pieces, const ShotTrace& trace,
                  const WeaponConfig& weapon, float hit_distance, bool stab) {
    const auto before = state.broken;
    for (std::size_t i = 0; i < std::min(trace.piece_count, trace.pieces.size()); ++i) {
        const auto [id, distance] = trace.pieces[i];
        if (id >= pieces.size() || distance > hit_distance)
            continue;
        state.damage(id, pieces[id].kind,
                     damage_at_distance(weapon, distance, stab) * trace.multiplier(distance));
    }
    return before != state.broken;
}

bool blast_cover(BreakState& state, std::span<const Breakable> pieces,
                 const eng::PhysicsWorld& world, glm::vec3 origin, float radius, float damage,
                 float contact_radius) {
    const auto before = state.broken;
    // Every target sees the same intact geometry for this blast. A crate
    // shields the one behind it even if the first one is destroyed.
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto& piece = pieces[i];
        const auto half = piece.size * 0.5f;
        const auto nearest = glm::clamp(origin, piece.center - half, piece.center + half);
        const auto delta = nearest - origin;
        const auto distance = glm::length(delta);
        if (distance >= radius)
            continue;
        if (distance > 0.001f) {
            const auto obstruction = world.raycast(origin, delta / distance, distance);
            if (obstruction && break_index(obstruction->material) != i)
                continue;
        }
        const auto amount = distance <= contact_radius + 0.0001f
                                ? damage
                                : blast_damage(piece, origin, radius, damage);
        state.damage(i, piece.kind, amount);
    }
    return before != state.broken;
}
}  // namespace game
