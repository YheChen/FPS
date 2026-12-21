#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/light.h"
#include "game/shared/map_chunks.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"

namespace game::zombies_ui {

inline constexpr int kSignWidth = 256;
inline constexpr int kSignHeight = 128;

// The weapon models are made of boxes, facing -Z, with the grip at the
// origin. Project their side faces onto a plaque, then outline the union
// so the magazine, sights and stock all follow the actual weapon asset.
// Done once per gun and shared by every marker for it.
inline std::vector<std::uint8_t> wall_stencil(const auto& boxes) {
    const auto project = [](glm::vec4 axis) { return glm::vec2{-axis.z, axis.y}; };
    glm::vec2 low{0}, high{0};
    for (const auto& box : boxes) {
        const auto center = project(box.local[3]);
        const auto radius =
            (glm::abs(project(box.local[1])) + glm::abs(project(box.local[2]))) * 0.5f;
        low = glm::min(low, center - radius);
        high = glm::max(high, center + radius);
    }
    const glm::vec2 middle{kSignWidth / 2, kSignHeight / 2};
    const auto size = glm::max(high - low, glm::vec2{0.01f});
    const float scale = std::min((kSignWidth - 44) / size.x, (kSignHeight - 32) / size.y);
    std::vector<std::uint8_t> mask(kSignWidth * kSignHeight);
    const auto index = [](int x, int y) { return static_cast<std::size_t>(y * kSignWidth + x); };
    for (const auto& box : boxes) {
        const auto center = middle + (project(box.local[3]) - (low + high) * 0.5f) * scale;
        const glm::mat2 axes{project(box.local[1]) * scale, project(box.local[2]) * scale};
        if (std::abs(glm::determinant(axes)) < 0.0001f)
            continue;
        const auto inverse = glm::inverse(axes);
        const auto half = (glm::abs(axes[0]) + glm::abs(axes[1])) * 0.5f;
        for (int y = static_cast<int>(center.y - half.y); y <= static_cast<int>(center.y + half.y);
             ++y) {
            for (int x = static_cast<int>(center.x - half.x);
                 x <= static_cast<int>(center.x + half.x); ++x) {
                const auto local = glm::abs(
                    inverse * (glm::vec2{static_cast<float>(x), static_cast<float>(y)} - center));
                if (local.x <= 0.5f && local.y <= 0.5f)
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

// World geometry goes through the same shadow and depth passes as cover.
// Turning a marker turns its local +Z face towards the room.
inline void submit_props(const MapMarkers& map, const ZombieEconomy& economy, auto cube,
                         auto sign) {
    const auto frame = [](glm::vec3 position, glm::vec3 inward) {
        return glm::rotate(glm::translate(glm::mat4{1}, position), std::atan2(inward.x, inward.z),
                           glm::vec3{0, 1, 0});
    };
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
