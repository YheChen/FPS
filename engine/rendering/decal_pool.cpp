#include "engine/rendering/decal_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace eng {
namespace {
constexpr float kLifetime = 30.0f;
constexpr float kFadeTime = 5.0f;
}  // namespace

float Decal::opacity() const {
    return std::clamp((kLifetime - age_seconds) / kFadeTime, 0.0f, 1.0f);
}

void DecalPool::add(DecalKind kind, glm::vec3 position, glm::vec3 normal, float size_metres,
                    float rotation_radians) {
    add_tile(static_cast<std::uint8_t>(kind), position, normal, size_metres, rotation_radians);
}

void DecalPool::add_tile(std::uint8_t tile, glm::vec3 position, glm::vec3 normal, float size_metres,
                         float rotation_radians) {
    if (tile >= 4 || size_metres <= 0.0f || glm::dot(normal, normal) < 1e-8f) {
        return;
    }
    normal = glm::normalize(normal);
    // The horizontal faces of floors and ceilings need a different reference axis.
    const glm::vec3 axis = std::abs(normal.y) < 0.95f ? glm::vec3{0, 1, 0} : glm::vec3{0, 0, 1};
    const glm::vec3 tangent = glm::normalize(glm::cross(axis, normal));
    const glm::vec3 right =
        size_metres * (std::cos(rotation_radians) * tangent +
                       std::sin(rotation_radians) * glm::cross(normal, tangent));
    const glm::vec2 origin{(tile & 1u) ? 0.5f : 0.0f, (tile & 2u) ? 0.5f : 0.0f};
    decals_[(first_ + count_) % kCapacity] = {position, right, glm::cross(normal, right), origin};
    if (count_ == kCapacity) {
        first_ = (first_ + 1) % kCapacity;
    } else {
        ++count_;
    }
}

void DecalPool::update(float dt_seconds) {
    for (std::size_t i = 0; i < count_; ++i) {
        decals_[(first_ + i) % kCapacity].age_seconds += dt_seconds;
    }
    while (count_ && decals_[first_].age_seconds >= kLifetime) {
        first_ = (first_ + 1) % kCapacity;
        --count_;
    }
}

}  // namespace eng
