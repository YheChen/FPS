#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/asset_cache.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/light.h"
#include "engine/rendering/shader.h"
#include "game/shared/attachments.h"
#include "game/shared/weapon.h"

namespace game {

// A single mesh per accessory, reused by both views and every compatible
// gun. Its mounting transform and optional eye/flash point are grip-local.
class AttachmentModels {
public:
    bool load(eng::AssetCache& assets);
    std::optional<glm::vec3> sight(std::uint8_t slot, Attachments parts,
                                   std::optional<glm::vec3> stock) const;
    glm::vec3 muzzle(std::uint8_t slot, Attachments parts, glm::vec3 stock) const;

    eng::Bounds fitted_bounds(std::uint8_t slot, Attachments parts, eng::Bounds stock) const;

    // Caller binds the shared white base texture for lit passes.
    int draw(const eng::Shader& shader, const glm::mat4& grip, std::uint8_t slot, Attachments parts,
             bool depth = false) const;

private:
    struct Surface {
        eng::GpuMesh mesh;
        glm::vec3 tint;
        glm::vec3 emission;
    };
    struct Mount {
        glm::mat4 local{1.0f};
        std::size_t mesh = 0;
        glm::vec3 marker{0.0f};
        eng::Bounds bounds;
    };
    std::array<std::array<Mount, kAttachmentChoices.size()>, kMaxWeapons> mounts_{};
    std::vector<std::vector<Surface>> meshes_;
};

}  // namespace game
