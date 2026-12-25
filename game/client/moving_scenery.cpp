#include "game/client/moving_scenery.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace game {
namespace {

constexpr glm::vec3 kUp{0, 1, 0};
constexpr glm::vec3 kSteel{0.09f, 0.24f, 0.33f};
constexpr glm::vec3 kSilver{0.44f, 0.61f, 0.65f};
constexpr glm::vec3 kAmber{1.0f, 0.47f, 0.12f};
constexpr glm::vec3 kTrim{0.05f, 0.09f, 0.12f};

glm::mat4 facing(glm::vec3 center, glm::vec3 normal) {
    return {glm::vec4{glm::cross(kUp, normal), 0}, glm::vec4{kUp, 0}, glm::vec4{normal, 0},
            glm::vec4{center, 1}};
}

void box(std::vector<SceneryPart>& parts, const glm::mat4& frame, glm::vec3 offset, glm::vec3 size,
         glm::vec3 tint) {
    parts.push_back({glm::scale(glm::translate(frame, offset), size), tint});
}

void draw_door(std::vector<SceneryPart>& parts, const Door& door, float phase) {
    const auto normal = door.size.x >= door.size.z ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const float w = std::max(door.size.x, door.size.z);
    const float h = door.size.y;
    const float d = std::min(door.size.x, door.size.z);
    const glm::vec3 hinge{-0.5f * w, 0, 0};
    const float angle = glm::smoothstep(0.0f, 1.0f, phase) * (std::numbers::pi_v<float> * 0.5f);
    const auto pivot = glm::translate(facing(door.center, normal), hinge);
    const auto leaf = glm::translate(glm::rotate(pivot, angle, kUp), -hinge);
    box(parts, leaf, {}, {w, h, d}, door.metal ? kSteel : glm::vec3{0.32f, 0.14f, 0.065f});

    // Trim runs through the leaf so both approaches see the same details.
    if (door.metal) {
        box(parts, leaf, {0, 0.22f * h, 0}, {0.64f * w, 0.19f * h, d + 0.02f}, kTrim);
        for (int i = -1; i <= 1; ++i) {
            const float y = (0.22f + 0.05f * static_cast<float>(i)) * h;
            box(parts, leaf, {0, y, 0}, {0.6f * w, 0.023f * h, d + 0.04f}, kSilver);
        }
    } else {
        for (int i = -2; i <= 2; ++i) {
            const float x = 0.19f * w * static_cast<float>(i);
            const glm::vec3 wood =
                i % 2 == 0 ? glm::vec3{0.68f, 0.34f, 0.15f} : glm::vec3{0.59f, 0.27f, 0.11f};
            box(parts, leaf, {x, 0, 0}, {0.18f * w, 0.97f * h, d + 0.012f}, wood);
        }
    }
    box(parts, leaf, {0, -0.42f * h, 0}, {0.96f * w, 0.12f * h, d + 0.025f}, kTrim);
    box(parts, leaf, {0.37f * w, -0.13f * h, 0}, {0.1f * w, 0.13f * h, d + 0.04f}, kTrim);
    box(parts, leaf, {0.32f * w, -0.12f * h, 0}, {0.16f * w, 0.025f * h, d + 0.12f}, kAmber);
}

void draw_ladder(std::vector<SceneryPart>& parts, const Ladder& ladder) {
    // The marker is a climb volume. Put the rungs against its wall, leaving
    // room for the camera, and extend the handrails just above the landing.
    const auto normal = ladder.outward;
    const float depth = glm::dot(glm::abs(normal), ladder.size);
    const float width = glm::dot(glm::abs(glm::cross(kUp, normal)), ladder.size);
    const float h = ladder.size.y;
    const auto frame = facing(ladder.center - normal * (0.5f * depth - 0.08f), normal);
    const float span = std::min(1.0f, 0.8f * width);
    for (const float side : {-0.5f, 0.5f}) {
        const float x = side * span;
        box(parts, frame, {x, 0.15f, 0}, {0.085f, h + 0.3f, 0.12f}, kAmber);
        box(parts, frame, {x, 0.5f * h + 0.24f, 0}, {0.095f, 0.14f, 0.13f}, kTrim);
    }
    const int count = std::max(1, static_cast<int>(std::round(h / 0.32f)));
    const float spacing = h / static_cast<float>(count);
    for (int i = 0; i < count; ++i) {
        const float y = (static_cast<float>(i) + 0.5f) * spacing - 0.5f * h;
        box(parts, frame, {0, y, 0}, {span, 0.06f, 0.075f}, kSilver);
    }
}

void draw_lift(std::vector<SceneryPart>& parts, const Lift& lift, std::uint32_t tick) {
    const auto frame = glm::translate(glm::mat4{1.0f}, lift_position(lift, tick));
    const auto size = lift.size;
    const float deck = 0.5f * size.y;
    box(parts, frame, {}, size, kSteel);
    // The lower stop is flush with the floor. Raise the wearing surface and
    // its amber border a few millimetres to prevent depth fighting there.
    box(parts, frame, {0, deck, 0}, {size.x, 0.012f, size.z}, kTrim);
    box(parts, frame, {0, deck, 0}, {0.84f * size.x, 0.016f, 0.84f * size.z}, kSteel);
    for (const float side : {-0.46f, 0.46f}) {
        box(parts, frame, {side * size.x, deck, 0}, {0.04f * size.x, 0.02f, 0.96f * size.z},
            kAmber);
        box(parts, frame, {0, deck, side * size.z}, {0.88f * size.x, 0.02f, 0.04f * size.z},
            kAmber);
    }
    for (int i = -2; i <= 2; ++i) {
        const float z = 0.14f * size.z * static_cast<float>(i);
        box(parts, frame, {0, deck, z}, {0.6f * size.x, 0.024f, 0.04f * size.z}, kSilver);
    }
}

}  // namespace

std::span<const SceneryPart> MovingScenery::update(const Traversal& traversal,
                                                   std::uint32_t open_doors,
                                                   std::uint32_t server_tick, float dt, bool snap) {
    parts_.clear();
    constexpr float swing_seconds = 0.25f;
    const float step = std::max(0.0f, dt) / swing_seconds;
    for (std::size_t i = 0; i < std::min(traversal.doors.size(), kMaxDoors); ++i) {
        const float target = (open_doors & (1u << i)) != 0 ? 1.0f : 0.0f;
        float& phase = phase_[i];
        phase = snap || !initialized_ ? target : phase + std::clamp(target - phase, -step, step);
        draw_door(parts_, traversal.doors[i], phase);
    }
    initialized_ = true;
    for (const auto& ladder : traversal.ladders) {
        draw_ladder(parts_, ladder);
    }
    for (const auto& lift : traversal.lifts) {
        draw_lift(parts_, lift, server_tick);
    }
    return parts_;
}

void MovingScenery::reset() {
    initialized_ = false;
    parts_.clear();
}

}  // namespace game
