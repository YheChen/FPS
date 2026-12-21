#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/mesh_data.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

namespace game::zombies_ui {

// Ground warnings are lit, depth-tested world geometry. Use a single mesh per
// outline so a full horde of spitters doesn't cost a draw call per segment.
enum class Hazard { Pool, Ring, Box };

inline eng::MeshData hazard_disc(bool ring) {
    constexpr std::uint32_t sides = 48;
    eng::MeshData mesh;
    if (!ring)
        mesh.vertices.emplace_back();
    for (std::uint32_t i = 0; i < sides; ++i) {
        const float angle = static_cast<float>(i) * (2.0f * std::numbers::pi_v<float> / sides);
        const glm::vec3 direction{std::cos(angle), 0, -std::sin(angle)};
        mesh.vertices.push_back({direction});
        const auto next = (i + 1) % sides;
        if (ring) {
            mesh.vertices.push_back({direction * 0.945f});
            const auto a = i * 2;
            const auto b = next * 2;
            mesh.indices.insert(mesh.indices.end(), {a, b, b + 1, a, b + 1, a + 1});
        } else {
            mesh.indices.insert(mesh.indices.end(), {0u, i + 1, next + 1});
        }
    }
    return mesh;
}

inline void submit_acid(std::span<const AcidView> acid, auto submit) {
    for (const auto& patch : acid) {
        const auto base = glm::translate(glm::mat4{1}, patch.position);
        const float time = static_cast<float>(patch.ticks);
        if (!patch.landed) {
            const auto spin = glm::rotate(base, time * 0.12f, glm::normalize(glm::vec3{1, 0, 1}));
            submit(Hazard::Box, glm::scale(spin, glm::vec3{0.24f}), glm::vec3{0.64f, 1.5f, 0.08f});
            continue;
        }
        const auto disc = glm::scale(base, {kAcidRadius, 1, kAcidRadius});
        const float pulse = 1.0f + 0.24f * std::cos(time * 0.21f);
        submit(Hazard::Pool, glm::translate(disc, {0, 0.018f, 0}), glm::vec3{0.11f, 0.34f, 0.012f});
        submit(Hazard::Ring, glm::translate(disc, {0, 0.027f, 0}),
               glm::vec3{0.58f, 1.0f, 0.02f} * pulse);
        // One moving ripple per half-second damage interval.
        const float wave = 0.94f - 0.028f * static_cast<float>(patch.ticks % 30);
        submit(Hazard::Ring, glm::scale(glm::translate(disc, {0, 0.026f, 0}), {wave, 1, wave}),
               glm::vec3{0.31f, 0.83f, 0.04f});
    }
}

// Feet, facing and action come from the same delayed sample as the figure.
// The boss can't pivot during a wind-up. Show the full danger zone now.
inline void submit_boss_warning(const ZombiePose& pose, auto submit) {
    if (pose.kind != ZombieKind::Boss || pose.state != ZombieState::WindUp)
        return;
    const glm::vec3 warning{1.6f, 0.13f, 0.02f};
    const auto ground = glm::translate(glm::mat4{1}, pose.feet + glm::vec3{0, 0.038f, 0});
    const auto base = glm::rotate(ground, -pose.yaw, {0, 1, 0});
    if (pose.action == BossAction::Slam) {
        const auto ring = glm::scale(base, {kBossSlamRadius, 1, kBossSlamRadius});
        submit(Hazard::Ring, ring, warning);
        const float progress =
            std::clamp(static_cast<float>(pose.state_age) / kBossSlamWindUpTicks, 0.05f, 1.0f);
        submit(Hazard::Ring, glm::scale(ring, {progress, 1, progress}),
               glm::vec3{1.1f, 0.42f, 0.06f});
    } else if (pose.action == BossAction::Charge) {
        constexpr float length = kBossChargeSpeed * kBossChargeTicks * kTickSeconds;
        for (const auto side : {-1.0f, 1.0f}) {
            const auto rail = glm::translate(base, {side * kBossChargeRadius, 0, -length * 0.5f});
            submit(Hazard::Box, glm::scale(rail, {0.1f, 0.04f, length}), warning);
            const auto tip = glm::translate(base, {0.37f * side, 0, -length * 0.6f});
            submit(Hazard::Box,
                   glm::scale(glm::rotate(tip, side * 0.8f, {0, 1, 0}), {0.14f, 0.04f, 1.1f}),
                   warning);
        }
    }
}

// Player-relative floor radar. Only landed pools near this storey count.
inline constexpr float kAcidRange = 16.0f;
inline std::optional<glm::vec2> acid_blip(const AcidView& patch, glm::vec3 feet, float yaw) {
    const auto gap = patch.position - feet;
    if (!patch.landed || std::abs(gap.y) > 2.0f ||
        glm::length(glm::vec2{gap.x, gap.z}) > kAcidRange)
        return std::nullopt;
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return glm::vec2{gap.x * c + gap.z * s, gap.z * c - gap.x * s};
}

}  // namespace game::zombies_ui
