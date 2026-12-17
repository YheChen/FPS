#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

namespace game {

inline constexpr std::size_t kMaxBreakables = 64;
enum class BreakKind : std::uint8_t { Glass, Crate };

struct Breakable {
    BreakKind kind;
    glm::vec3 center;
    glm::vec3 size;  // Full dimensions in world axes.
};

struct BreakState {
    std::uint64_t broken = 0;
    std::array<float, kMaxBreakables> health;

    BreakState() { health.fill(100.0f); }

    // True once, on the hit that removes this piece.
    bool damage(std::size_t id, BreakKind kind, float amount);
};

// Linear falloff from the explosion to the nearest point on the box.
float blast_damage(const Breakable& piece, glm::vec3 origin, float radius, float damage);

}  // namespace game
