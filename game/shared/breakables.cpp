#include "game/shared/breakables.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace game {

bool BreakState::damage(std::size_t id, BreakKind kind, float amount) {
    if (id >= kMaxBreakables || !std::isfinite(amount) || amount <= 0.0f)
        return false;
    const auto bit = std::uint64_t{1} << id;
    if (broken & bit)
        return false;
    if (kind == BreakKind::Crate && amount < health[id]) {
        health[id] -= amount;
        return false;
    }
    health[id] = 0.0f;
    broken |= bit;
    return true;
}

float blast_damage(const Breakable& piece, glm::vec3 origin, float radius, float damage) {
    const auto half = 0.5f * piece.size;
    const auto nearest = glm::clamp(origin, piece.center - half, piece.center + half);
    const auto distance = glm::distance(origin, nearest);
    return distance < radius ? damage * (1.0f - distance / radius) : 0.0f;
}

}  // namespace game
