#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/bot.h"
#include "game/shared/grenade.h"
#include "game/shared/hitscan.h"
#include "game/shared/objectives.h"
#include "game/shared/penetration.h"
#include "game/shared/protocol.h"

namespace game {

struct StreakState {
    std::uint8_t kills = 0;
    std::uint8_t rewards = 0;
    std::uint16_t uav_ticks = 0;
};

enum class Reward : std::uint8_t { None, Uav, Airstrike, Sentry };

constexpr std::uint8_t reward_threshold(Reward reward, bool hardline = false) {
    switch (reward) {
        case Reward::Uav:
            return hardline ? 2 : 3;
        case Reward::Airstrike:
            return hardline ? 4 : 5;
        case Reward::Sentry:
            return hardline ? 6 : 7;
        case Reward::None:
            return 0;
    }
    return 0;
}

inline void earn_kill(StreakState& streak, bool hardline = false) {
    if (streak.kills == std::numeric_limits<std::uint8_t>::max()) {
        return;
    }
    ++streak.kills;
    if (streak.kills == reward_threshold(Reward::Uav, hardline)) {
        streak.rewards |= 1u;
    } else if (streak.kills == reward_threshold(Reward::Airstrike, hardline)) {
        streak.rewards |= 2u;
    } else if (streak.kills == reward_threshold(Reward::Sentry, hardline)) {
        streak.rewards |= 4u;
    }
}

inline Reward next_reward(const StreakState& streak) {
    if ((streak.rewards & 1u) != 0) {
        return Reward::Uav;
    }
    if ((streak.rewards & 2u) != 0) {
        return Reward::Airstrike;
    }
    return (streak.rewards & 4u) != 0 ? Reward::Sentry : Reward::None;
}

// The caller commits only after finding a legal placement. A failed attempt
// leaves the oldest reward available for the next button press.
inline void consume_reward(StreakState& streak, Reward reward) {
    if (reward == Reward::None || reward != next_reward(streak)) {
        return;
    }
    if (reward == Reward::Uav) {
        streak.uav_ticks = 10 * 60;
    }
    // The oldest pending reward is always the lowest set bit.
    streak.rewards = static_cast<std::uint8_t>(streak.rewards & (streak.rewards - 1u));
}

inline glm::vec3 mark_strike(const eng::PhysicsWorld& world, glm::vec3 eye, float yaw,
                             float pitch) {
    const auto aim = view_direction(yaw, pitch);
    const auto sight = world.raycast(eye, aim, 60.0f);
    // Pull a wall hit back onto its visible side before projecting down.
    // Aiming at open sky marks the lane ahead, never an airborne explosion.
    glm::vec3 point = eye + view_direction(yaw, 0.0f) * 12.0f;
    if (sight) {
        if (sight->normal.y > 0.65f) {
            return sight->position;
        }
        point = sight->position + 0.05f * sight->normal;
    }
    constexpr glm::vec3 down{0.0f, -1.0f, 0.0f};
    if (const auto floor = world.raycast(point, down, 80.0f)) {
        return floor->position;
    }
    // A mark outside the playable map falls back to the caller's footing.
    const auto footing = world.raycast(eye, down, 80.0f);
    return footing ? footing->position : eye;
}

inline std::array<glm::vec3, 5> strike_blasts(const StrikeView& strike) {
    const auto step = view_direction(strike.yaw, 0.0f) * 2.5f;
    const auto center = strike.position + glm::vec3{0.0f, 0.9f, 0.0f};
    return {center - 2.0f * step, center - step, center, center + step, center + 2.0f * step};
}

inline constexpr float kSentryRadius = 0.45f;

inline std::optional<glm::vec3> place_sentry(const eng::PhysicsWorld& world, glm::vec3 feet,
                                             float yaw) {
    constexpr glm::vec3 up{0.0f, 1.0f, 0.0f};
    const auto start = feet + up * 0.75f;
    const auto ahead = start + view_direction(yaw, 0.0f) * 1.5f;
    const auto floor = world.raycast(ahead, -up, 1.25f);
    if (!floor || floor->normal.y < 0.8f || floor->distance < 0.25f) {
        return std::nullopt;
    }
    const auto center = floor->position + up * 0.75f;
    if (!blast_visible(world, start, center) || world.raycast(center, up, kSentryRadius)) {
        return std::nullopt;
    }
    // Test room for the housing and support for the feet at each edge.
    for (const auto side :
         std::array<glm::vec3, 4>{{{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}}}) {
        if (world.raycast(center, side, kSentryRadius) ||
            !world.raycast(center + side * kSentryRadius, -up, 1.05f)) {
            return std::nullopt;
        }
    }
    return center;
}

struct Sentry {
    SentryView view{};
    Team team = Team::A;
    int cooldown = 0;
};

// Deployments belong to the server. This step owns the aim and cooldown
// only, returning the player slot to damage on a firing tick.
inline std::optional<std::uint8_t> step_sentry(Sentry& sentry, const Contestants& players,
                                               MatchMode mode, const eng::PhysicsWorld& world,
                                               std::span<const SmokeCloud> smoke = {},
                                               std::uint32_t tick = 0) {
    auto& view = sentry.view;
    if (view.health == 0 || view.ticks == 0) {
        return std::nullopt;
    }
    if (sentry.cooldown > 0) {
        --sentry.cooldown;
    }
    float nearest = std::numeric_limits<float>::max();
    std::optional<std::uint8_t> target;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const Contestant& player = players[id];
        if (!player.alive || id == view.owner ||
            (mode != MatchMode::Ffa && player.team == sentry.team)) {
            continue;
        }
        const glm::vec3 chest = player.position + glm::vec3{0.0f, 0.9f, 0.0f};
        const float distance = glm::distance(view.position, chest);
        if (distance < nearest && !smoke_blocks(smoke, view.position, chest, tick) &&
            blast_visible(world, view.position, chest)) {
            nearest = distance;
            target = id;
        }
    }
    if (!target) {
        return std::nullopt;
    }
    const float wanted = yaw_towards(view.position, players[*target].position);
    const float delta = shortest_angle_delta(view.yaw, wanted);
    constexpr float turn = glm::radians(180.0f) / 60.0f;
    view.yaw = shortest_angle_delta(0.0f, view.yaw + std::clamp(delta, -turn, turn));
    if (sentry.cooldown > 0 || std::abs(delta) > turn) {
        return std::nullopt;
    }
    sentry.cooldown = 12;
    return target;
}

inline std::optional<float> hit_sentry(const SentryView& view, glm::vec3 eye, glm::vec3 dir) {
    if (view.health == 0 || view.ticks == 0) {
        return std::nullopt;
    }
    return ray_sphere(eye, dir, view.position, kSentryRadius);
}

}  // namespace game
