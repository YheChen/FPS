#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/light.h"
#include "game/shared/map_chunks.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/zombie_economy.h"

namespace game::zombies_ui {

inline constexpr int kSignWidth = 256;
inline constexpr int kSignHeight = 128;

// Project the actual weapon triangles onto the side of the plaque. The
// outline is cached once per slot, shared by all wall buys for that gun.
inline std::vector<std::uint8_t> wall_stencil(const eng::GltfModel& model) {
    std::vector<glm::vec2> points;
    glm::vec2 low{0}, high{0};
    for (const auto& node : model.nodes) {
        if (node.mesh < 0)
            continue;
        for (const auto& primitive : model.meshes[static_cast<std::size_t>(node.mesh)].primitives) {
            for (auto i : primitive.mesh.indices) {
                const auto p =
                    node.transform * glm::vec4{primitive.mesh.vertices[i].position, 1.0f};
                const glm::vec2 point{-p.z, p.y};
                points.push_back(point);
                low = glm::min(low, point);
                high = glm::max(high, point);
            }
        }
    }
    const glm::vec2 middle{kSignWidth / 2, kSignHeight / 2};
    const auto size = glm::max(high - low, glm::vec2{0.01f});
    const float scale = std::min((kSignWidth - 44) / size.x, (kSignHeight - 32) / size.y);
    std::vector<std::uint8_t> mask(kSignWidth * kSignHeight);
    const auto index = [](int x, int y) { return static_cast<std::size_t>(y * kSignWidth + x); };
    for (auto& p : points)
        p = middle + (p - (low + high) * 0.5f) * scale;
    for (std::size_t i = 0; i + 2 < points.size(); i += 3) {
        const auto a = points[i], b = points[i + 1], c = points[i + 2];
        const glm::mat2 axes{b - a, c - a};
        if (std::abs(glm::determinant(axes)) < 0.0001f)
            continue;
        const auto inverse = glm::inverse(axes);
        const glm::ivec2 start{glm::min(a, glm::min(b, c))};
        const glm::ivec2 end{glm::max(a, glm::max(b, c))};
        for (int y = start.y; y <= end.y; ++y) {
            for (int x = start.x; x <= end.x; ++x) {
                const auto uv =
                    inverse * (glm::vec2{static_cast<float>(x), static_cast<float>(y)} - a);
                if (uv.x >= -1e-5f && uv.y >= -1e-5f && uv.x + uv.y <= 1.00001f)
                    mask[index(x, y)] = 1;
            }
        }
    }
    std::vector<std::uint8_t> pixels;
    pixels.reserve(kSignWidth * kSignHeight * 4);
    for (int y = 0; y < kSignHeight; ++y) {
        for (int x = 0; x < kSignWidth; ++x) {
            const int u = std::min(x, kSignWidth - 1 - x);
            const int v = std::min(y, kSignHeight - 1 - y);
            const int edge = std::min(u, v);
            glm::u8vec3 color{22, 34, 40};
            if (edge < 3)
                color = {95, 108, 117};
            else if (u < 11 && v > 8 && ((x + y) / 9) % 2 == 0)
                color = {255, 180, 40};
            else if (mask[index(x, y)])
                color = {55, 106, 114};
            else {
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (mask[index(x + dx, y + dy)])
                            color = {227, 255, 250};
            }
            pixels.insert(pixels.end(), {color.r, color.g, color.b, 255});
        }
    }
    return pixels;
}

// Cold Store can have 48 boards up at once, plus shutters and debris.
// Check each oriented box in local space, separately for camera and sun.
inline bool prop_in_view(const glm::mat4& projection, const glm::mat4& model) {
    constexpr eng::Bounds cube{glm::vec3{-0.5f}, glm::vec3{0.5f}};
    return in_view(projection * model, cube);
}

// Retain the selected skin's shading under the bench's violet finish.
inline glm::vec3 weapon_finish(glm::vec3 base, bool upgraded) {
    return upgraded ? glm::mix(base, glm::vec3{0.48f, 0.09f, 1.0f}, 0.45f) : base;
}

// Cabinets, lettering and collision are in the GLB. Only the indicator
// lamps and the single crate change during a run.
inline void submit_machines(const MapMarkers& map, const ZombieEconomy& economy, auto cube) {
    const auto light = [&](glm::vec3 point) {
        const auto lamp = glm::translate(glm::mat4{1}, point - glm::vec3{0, 0.43f, 0});
        cube(glm::scale(lamp, glm::vec3{0.15f}),
             economy.power ? glm::vec3{0.08f, 1.0f, 0.55f} : glm::vec3{1.0f, 0.08f, 0.04f});
    };
    if (map.power)
        light(*map.power);
    if (map.bench)
        light(*map.bench);
    for (const auto& machine : map.perk_machines)
        light(machine.position);
    if (economy.crate >= map.random_crates.size())
        return;

    const auto dock = glm::translate(glm::mat4{1}, map.random_crates[economy.crate]);
    const auto box = [&](glm::vec3 offset, glm::vec3 size, glm::vec3 tint) {
        cube(glm::scale(glm::translate(dock, offset), size), tint);
    };
    constexpr glm::vec3 ice{0.04f, 0.83f, 0.62f};
    constexpr glm::vec3 alloy{0.32f, 0.42f, 0.47f};
    constexpr glm::vec3 gold{1.0f, 0.55f, 0.04f};
    box({0, 0, 0}, {1.92f, 0.60f, 0.28f}, {0.02f, 0.08f, 0.12f});
    box({0, 0.215f, 0}, {1.98f, 0.16f, 0.32f}, alloy);
    box({0, 0.105f, 0}, {1.96f, 0.055f, 0.31f}, ice);
    for (const float side : {-1.0f, 1.0f}) {
        box({side * 0.67f, 0, 0}, {0.14f, 0.64f, 0.35f}, gold);
        box({side * 0.67f, 0.1f, 0}, {0.20f, 0.19f, 0.37f}, alloy);
        box({side * 0.67f, 0.1f, 0}, {0.065f, 0.065f, 0.38f}, ice);
    }
    // One light below the latch per draw left before the crate moves.
    const int left = kCrateUses - economy.crate_uses;
    for (int i = 0; i < left; ++i)
        box({0.18f * (static_cast<float>(i) - 1.5f), -0.15f, 0}, {0.12f, 0.08f, 0.31f}, ice);
}

// World geometry goes through the same shadow and depth passes as cover.
// Turning a marker turns its local +Z face towards the room.
inline void submit_props(const MapMarkers& map, const ZombieEconomy& economy, auto cube,
                         auto sign) {
    const auto frame = [](glm::vec3 position, glm::vec3 inward) {
        return glm::rotate(glm::translate(glm::mat4{1}, position), std::atan2(inward.x, inward.z),
                           glm::vec3{0, 1, 0});
    };
    submit_machines(map, economy, cube);
    for (const auto& gun : map.wallguns)
        sign(glm::scale(frame(gun.position, gun.inward), {1.20f, 0.60f, 0.04f}), gun.weapon);
    for (std::size_t i = 0; i < std::min(map.windows.size(), economy.boards.size()); ++i) {
        const auto& window = map.windows[i];
        const auto base = frame(window.position, window.inward);
        for (std::uint8_t j = 0; j < economy.boards[i]; ++j) {
            const float index = static_cast<float>(j);
            const auto board = glm::translate(base, {0, 0.93f + index * 0.263f, 0});
            const float tilt = j % 2 ? 0.018f : -0.013f;
            const auto model = glm::rotate(board, tilt, {0, 0, 1});
            cube(glm::scale(model, {2.04f, 0.19f, 0.067f}),
                 glm::vec3{0.48f, 0.25f, 0.095f} * (1.0f - 0.06f * index));
        }
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(16, map.barriers.size()); ++i) {
        if ((economy.opened & (1u << i)) != 0)
            continue;
        const auto& barrier = map.barriers[i];
        const auto panel = glm::scale(glm::translate(glm::mat4{1}, barrier.center), barrier.size);
        cube(panel, glm::vec3{0.10f, 0.14f, 0.16f});
        // Broken pallet rails wedged against the shutter. Attach them to the
        // paid barrier so clearing either side removes all the debris.
        const bool along_x = barrier.size.x >= barrier.size.z;
        const auto frame_yaw = along_x ? 0.0f : glm::radians(90.0f);
        const float width = std::max(barrier.size.x, barrier.size.z);
        const float face = std::min(barrier.size.x, barrier.size.z) * 0.5f;
        const auto rails = glm::rotate(glm::translate(glm::mat4{1}, barrier.center), frame_yaw,
                                       glm::vec3{0, 1, 0});
        for (const float side : {-1.0f, 1.0f}) {
            const auto debris = [&](float x, float y, float z, float length, float angle,
                                    glm::vec3 color) {
                const auto piece = glm::translate(
                    rails, {width * x, y - barrier.size.y * 0.5f, (face + z) * side});
                cube(glm::scale(glm::rotate(piece, angle, {0, 0, 1}),
                                {length * width, 0.17f, 0.075f}),
                     color);
            };
            debris(0.08f, 0.26f, 0.04f, 0.75f, -0.09f, {0.31f, 0.18f, 0.08f});
            debris(-0.20f, 0.40f, 0.12f, 0.54f, 0.24f, {0.55f, 0.31f, 0.13f});
            debris(0.23f, 0.41f, 0.12f, 0.37f, -0.39f, {0.38f, 0.24f, 0.11f});
        }
        // Bright bands on both sides, even if the opening runs north-south.
        for (int stripe = -1; stripe <= 1; stripe += 2) {
            const auto band = glm::translate(panel, {0, 0.30f * static_cast<float>(stripe), 0});
            cube(glm::scale(band, {1.009f, 0.056f, 1.009f}), glm::vec3{1.0f, 0.56f, 0.035f});
            cube(glm::scale(glm::translate(band, {0, -0.043f, 0}), {1.009f, 0.031f, 1.009f}),
                 glm::vec3{0.025f});
        }
    }
}

}  // namespace game::zombies_ui
