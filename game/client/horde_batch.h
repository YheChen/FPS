#pragma once

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/rendering/light.h"
#include "game/shared/map_chunks.h"
#include "game/shared/zombies.h"

namespace game {

inline constexpr float kZombieDetailRange = 26.0f;
inline constexpr float kZombieFarInterval = 1.0f / 12.0f;

inline bool detailed_zombie(glm::vec3 feet, glm::vec3 eye) {
    const auto delta = feet - eye;
    return glm::dot(delta, delta) <= kZombieDetailRange * kZombieDetailRange;
}

inline bool visible_zombie(const glm::mat4& view_projection, glm::vec3 feet, float height) {
    // Leave space for a full-length fall in any direction and arms raised
    // above the head. Never animate or upload an entirely off-screen rig.
    const glm::vec3 extent{height, height * 1.25f, height};
    return in_view(view_projection,
                   eng::Bounds{feet - glm::vec3{height, 0.4f, height}, feet + extent});
}

// Each texture row holds the model matrix, inverse transpose (with tint
// and opacity in its spare fourth column), then all the skinning matrices.
// Rows casting shadows form a prefix. gl_InstanceID can then address the
// same data from either depth pass and the lit pass with one upload.
class HordeBatch {
public:
    static constexpr std::size_t kMaxJoints = 128;
    static constexpr std::size_t kHeader = 2;

    explicit HordeBatch(std::size_t joints) : joints_(joints <= kMaxJoints ? joints : 0) {
        if (joints <= kMaxJoints)
            data_.reserve((joints + kHeader) * kMaxZombies);
    }

    void clear() {
        data_.clear();
        shadows_ = 0;
    }

    bool append(const glm::mat4& model, glm::vec4 color, std::span<const glm::mat4> pose,
                bool shadow) {
        if (joints_ == 0 || pose.size() != joints_ || size() == kMaxZombies)
            return false;
        const auto old_count = size();
        data_.push_back(model);
        glm::mat4 normals{glm::transpose(glm::inverse(glm::mat3{model}))};
        normals[3] = color;
        data_.push_back(normals);
        data_.insert(data_.end(), pose.begin(), pose.end());
        if (shadow) {
            if (shadows_ != old_count) {
                auto* first_far = data_.data() + shadows_ * stride();
                std::swap_ranges(first_far, first_far + stride(),
                                 data_.data() + old_count * stride());
            }
            ++shadows_;
        }
        return true;
    }

    std::size_t stride() const { return joints_ + kHeader; }
    std::size_t size() const { return data_.size() / stride(); }
    std::size_t shadows() const { return shadows_; }
    std::span<const glm::mat4> matrices() const { return data_; }

private:
    std::size_t joints_ = 0;
    std::size_t shadows_ = 0;
    std::vector<glm::mat4> data_;
};

}  // namespace game
