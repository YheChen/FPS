#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "game/shared/pickups.h"

namespace game {

struct PickupPrompt {
    std::size_t index;
    bool useful;
};

// Test collection on copies so the HUD has no parallel version of the
// server's caps, upgrade rules or reload logic. Prefer a usable overlapping
// item. Narrow the view cone before paying for a cover ray.
template <class Visible>
std::optional<PickupPrompt> pickup_prompt(std::span<const PickupSpawn> items,
                                          std::span<const std::uint16_t> cooldowns,
                                          const Health& health, const Loadout& loadout,
                                          const Arsenal& arsenal, glm::vec3 eye, glm::vec3 forward,
                                          Visible visible) {
    if (items.size() != cooldowns.size() || !health.alive())
        return std::nullopt;
    std::optional<PickupPrompt> best;
    float rank = 0;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (cooldowns[i])
            continue;
        const auto point = items[i].position + glm::vec3{0, 0.62f, 0};
        const auto delta = point - eye;
        const float distance = glm::length(delta);
        if (distance > 5 || distance < 0.001f)
            continue;
        const float alignment = glm::dot(forward, delta) / distance;
        if (alignment < 0.82f || !visible(point))
            continue;
        auto hp = health;
        auto guns = loadout;
        const bool useful = collect_pickup(items[i].kind, hp, guns, arsenal);
        const float score = (useful ? 1.0f : 0.0f) + alignment - distance * 0.01f;
        if (score > rank) {
            rank = score;
            best = PickupPrompt{i, useful};
        }
    }
    return best;
}
}  // namespace game
