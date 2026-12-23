#pragma once

#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"

namespace game {

// All surfaces of the player share a pose, including the shadow and AO passes.
class CharacterMesh {
public:
    static std::optional<CharacterMesh> upload(const eng::GltfModel& model);
    int depth() const;
    int lit(const eng::Shader& shader, const eng::Texture2D& white, glm::vec3 identity) const;

private:
    struct Surface {
        eng::GpuMesh mesh;
        glm::vec3 base;
        int image;
        bool cloth;
    };
    std::vector<Surface> parts_;
    std::vector<eng::Texture2D> images_;
};

}  // namespace game
