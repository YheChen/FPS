#include "game/client/character_mesh.h"

#include <cstddef>
#include <optional>

#include "engine/core/log.h"
#include "game/shared/player_color.h"

namespace game {

std::optional<CharacterMesh> CharacterMesh::upload(const eng::GltfModel& model) {
    if (model.skins.size() != 1) {
        eng::log::error("Expected a single shared player rig, got {}", model.skins.size());
        return std::nullopt;
    }
    CharacterMesh out;
    for (const auto& image : model.images) {
        if (!image.valid()) {
            eng::log::error("Unreadable player texture '{}'", image.name);
            return std::nullopt;
        }
        out.images_.push_back(
            eng::Texture2D::from_pixels(image.width, image.height, image.pixels, true));
    }
    const eng::GltfMaterial fallback{};
    for (const auto& node : model.nodes) {
        if (node.skin != 0 || node.mesh < 0)
            continue;
        const auto mesh = static_cast<std::size_t>(node.mesh);
        if (mesh >= model.meshes.size())
            return std::nullopt;
        for (const auto& primitive : model.meshes[mesh].primitives) {
            const auto index = static_cast<std::size_t>(primitive.material);
            const auto& mat = index < model.materials.size() ? model.materials[index] : fallback;
            if (mat.base_color_image >= 0 &&
                static_cast<std::size_t>(mat.base_color_image) >= out.images_.size())
                return std::nullopt;
            // Joint transforms already put skinned vertices in model space.
            out.parts_.push_back({eng::GpuMesh::upload(primitive.mesh), glm::vec3{mat.base_color},
                                  mat.base_color_image, team_material(mat.name)});
        }
    }
    if (out.parts_.empty()) {
        eng::log::error("Player rig has no skinned primitives");
        return std::nullopt;
    }
    eng::log::info("Player mesh: {} surfaces, {} images", out.parts_.size(), out.images_.size());
    return out;
}

int CharacterMesh::depth() const {
    for (const auto& part : parts_)
        part.mesh.draw();
    return static_cast<int>(parts_.size());
}

int CharacterMesh::lit(const eng::Shader& shader, const eng::Texture2D& white,
                       glm::vec3 identity) const {
    for (const auto& part : parts_) {
        const auto& texture =
            part.image < 0 ? white : images_[static_cast<std::size_t>(part.image)];
        texture.bind(0);
        shader.set_vec3("u_tint", player_albedo(part.base, part.cloth, identity));
        part.mesh.draw();
    }
    white.bind(0);
    return static_cast<int>(parts_.size());
}

}  // namespace game
