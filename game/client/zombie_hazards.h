#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/mesh_data.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/map_markers.h"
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

// Trigger boxes extend 20 cm below the floor so that a grounded player on
// a seam counts. Trace the actual XZ edges above the floor markings.
inline glm::vec3 zone_floor(glm::vec3 center, glm::vec3 size) {
    return center - glm::vec3{0, size.y * 0.5f - 0.25f, 0};
}

inline void outline_zone(glm::vec3 origin, glm::vec3 size, glm::vec3 color, auto submit) {
    for (const float side : {-0.5f, 0.5f}) {
        const auto x = origin + glm::vec3{size.x * side, 0, 0};
        const auto z = origin + glm::vec3{0, 0, size.z * side};
        submit(Hazard::Box, glm::scale(glm::translate(glm::mat4{1}, x), {0.065f, 0.055f, size.z}),
               color);
        submit(Hazard::Box, glm::scale(glm::translate(glm::mat4{1}, z), {size.x, 0.055f, 0.065f}),
               color);
    }
}

// The lever lamp changes shape as well as colour. A short amber bar
// fills while cooling, a green square is ready, red arcs mean stay away.
inline void submit_traps(const MapMarkers& map, const ZombieEconomy& economy, auto submit) {
    constexpr glm::vec3 danger{1.9f, 0.095f, 0.014f};
    for (std::size_t i = 0; i < std::min(map.traps.size(), economy.traps.size()); ++i) {
        const auto& box = map.traps[i];
        const auto& trap = economy.traps[i];
        const auto lamp = glm::translate(glm::mat4{1}, box.lever + glm::vec3{0, 0.80f, 0});
        if (trap.cooldown_ticks) {
            const float charge =
                1 - static_cast<float>(trap.cooldown_ticks) / kZombieTrapCooldownTicks;
            submit(Hazard::Box, glm::scale(lamp, {0.28f, 0.04f + 0.20f * charge, 0.28f}),
                   glm::vec3{1.3f, 0.46f, 0.01f});
        } else if (economy.power) {
            submit(Hazard::Box, glm::scale(lamp, glm::vec3{0.24f}),
                   trap.active_ticks ? danger : glm::vec3{0.025f, 1.25f, 0.21f});
        }
        if (!trap.active_ticks)
            continue;
        const auto ground = zone_floor(box.center, box.size);
        outline_zone(ground, box.size, danger, submit);
        // Two staggered arcs jump across the longest side of the grate.
        // Drive their flicker from ticks so paused games freeze in place.
        const bool along_x = box.size.x > box.size.z;
        const float span = std::max(box.size.x, box.size.z);
        const float width = std::min(box.size.x, box.size.z);
        const auto base = glm::rotate(glm::translate(glm::mat4{1}, ground),
                                      along_x ? 0.0f : glm::radians(90.0f), {0, 1, 0});
        const float time = static_cast<float>(trap.active_ticks) * 0.24f;
        for (const float side : {-1.0f, 1.0f}) {
            const float z = width * 0.25f * side;
            const float dx = span / 6.0f;
            float y = 0.65f;
            for (int j = 0; j < 6; ++j) {
                const auto segment = static_cast<float>(j);
                const float next =
                    j == 5 ? 0.65f : 0.73f + 0.45f * std::sin(time * side + 2.7f * segment);
                const float dy = next - y;
                const auto at = glm::translate(base, {(segment - 2.5f) * dx, (y + next) * 0.5f, z});
                const auto arc = glm::rotate(at, std::atan2(dy, dx), {0, 0, 1});
                submit(Hazard::Box, glm::scale(arc, {std::hypot(dx, dy) + 0.03f, 0.045f, 0.045f}),
                       glm::vec3{2.1f, 0.53f, 0.14f});
                y = next;
            }
        }
    }
}

// The perimeter remains fixed throughout the call. In the final five
// seconds the freight lift's four cable ends descend from the hatch.
inline void submit_landing(const MapMarkers& map, const ZombieEconomy& economy, auto submit,
                           auto cube) {
    if (!map.exfil || (!economy.exfil_ticks && !economy.exfil_complete))
        return;
    const auto& pad = *map.exfil;
    const auto ground = zone_floor(pad.center, pad.size);
    constexpr glm::vec3 mint{0.04f, 1.42f, 0.83f};
    outline_zone(ground, pad.size, mint, submit);
    const auto ticks = economy.exfil_ticks;
    const float radius =
        std::min(pad.size.x, pad.size.z) * (0.22f + static_cast<float>(ticks % 120) / 480.0f);
    const auto disc = glm::translate(glm::mat4{1}, ground);
    submit(Hazard::Ring, glm::scale(disc, {radius, 1, radius}), mint);
    if (ticks > 5 * 60)
        return;
    const float drop = 0.25f + 3.40f * (1.0f - static_cast<float>(ticks) / 300.0f);
    for (const float x : {-0.25f, 0.25f}) {
        for (const float z : {-0.25f, 0.25f}) {
            const auto reel = glm::translate(disc, {x * pad.size.x, 3.92f, z * pad.size.z});
            const auto line = glm::translate(reel, {0, -drop * 0.5f, 0});
            cube(glm::scale(line, {0.045f, drop, 0.045f}), glm::vec3{0.17f, 0.22f, 0.25f});
            const auto tip = glm::translate(reel, {0, -drop, 0});
            cube(glm::scale(tip, {0.25f, 0.42f, 0.25f}), glm::vec3{0.95f, 0.47f, 0.04f});
            submit(Hazard::Box, glm::scale(tip, {0.27f, 0.11f, 0.27f}), mint);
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
