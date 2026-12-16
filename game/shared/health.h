#pragma once

#include <algorithm>
#include <cmath>

#include "game/shared/hitscan.h"

namespace game {

inline constexpr float kMaxArmor = 100.0f;

struct Health {
    float current = 100.0f;
    float max = 100.0f;
    float armor = 0.0f;

    bool alive() const { return current > 0.0f; }
};

inline float absorbed_damage(const Health& health, float amount, HitZone zone) {
    return std::min(health.armor, amount * (zone == HitZone::Head ? 0.25f : 0.5f));
}

// Applies damage; returns true exactly when this call caused death.
// Damage on an already-dead target is ignored.
inline bool apply_damage(Health& health, float amount, HitZone zone = HitZone::Torso) {
    if (!health.alive() || !std::isfinite(amount) || amount <= 0.0f) {
        return false;
    }
    // Zone and distance multipliers have already been applied. One armor
    // point pays for one absorbed point, including fractional pellet damage.
    const float absorbed = absorbed_damage(health, amount, zone);
    health.armor -= absorbed;
    health.current -= amount - absorbed;
    if (health.current <= 0.0f) {
        health.current = 0.0f;
        health.armor = 0.0f;
        return true;
    }
    return false;
}

inline void reset_health(Health& health) {
    health.current = health.max;
    health.armor = 0.0f;
}

}  // namespace game
