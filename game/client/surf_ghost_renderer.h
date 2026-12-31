#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/rendering/shader.h"
#include "game/client/character_animation.h"

namespace eng {
class JointTexture;
}

namespace game {

class CharacterMesh;
class SurfRecords;

// Draw once in the transparent pass. A ghost never enters the actor list,
// shadow maps, ambient occlusion pass or the physics world.
class SurfGhostRenderer {
public:
    static std::optional<SurfGhostRenderer> create(std::string_view skinning);

    int draw(const SurfRecords& records, std::uint32_t elapsed_ticks, float alpha,
             const glm::mat4& view_projection, glm::vec3 camera, glm::vec3 rider,
             const CharacterMesh& mesh, CharacterAnimator& animator,
             const eng::JointTexture& joints);

private:
    explicit SurfGhostRenderer(eng::Shader shader);

    eng::Shader shader_;
    CharacterAnimation animation_;
    float last_tick_ = -1.0f;
    std::vector<glm::mat4> matrices_;
};

}  // namespace game
