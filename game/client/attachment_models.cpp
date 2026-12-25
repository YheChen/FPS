#include "game/client/attachment_models.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/core/log.h"

namespace game {

bool AttachmentModels::load(eng::AssetCache& assets) {
    const auto* model = assets.model("models/attachments.glb");
    if (!model)
        return false;
    meshes_.clear();
    for (const auto& mesh : model->meshes) {
        auto& surfaces = meshes_.emplace_back();
        for (const auto& part : mesh.primitives) {
            const auto material = static_cast<std::size_t>(part.material);
            if (material >= model->materials.size())
                return false;
            const auto& finish = model->materials[material];
            surfaces.push_back(
                {eng::GpuMesh::upload(part.mesh), glm::vec3{finish.base_color}, finish.emissive});
        }
    }
    const auto find = [&](std::string_view key) {
        return std::ranges::find(model->nodes, key, &eng::GltfNode::name);
    };
    for (std::uint8_t slot = 0; slot < kMaxWeapons; ++slot) {
        for (const auto part : kAttachmentChoices) {
            if (part == Attachment::None || !attachment_allowed(slot, part))
                continue;
            const auto index = static_cast<std::size_t>(part);
            const auto key = std::format("{}_{}", kWeaponNames[slot], index);
            const auto node = find(key);
            if (node == model->nodes.end() ||
                static_cast<std::size_t>(node->mesh) >= meshes_.size()) {
                eng::log::error("Missing attachment mount '{}'", key);
                return false;
            }
            auto& mount = mounts_[slot][index];
            mount.local = node->transform;
            mount.mesh = static_cast<std::size_t>(node->mesh);
            mount.bounds = {};
            for (const auto& primitive : model->meshes[mount.mesh].primitives) {
                for (const auto& vertex : primitive.mesh.vertices)
                    mount.bounds.expand(glm::vec3{mount.local * glm::vec4{vertex.position, 1.0f}});
            }
            const auto socket = attachment_spec(part).socket;
            if (socket == Socket::Optic || socket == Socket::Muzzle) {
                const auto marker = find(key + "_marker");
                if (marker == model->nodes.end()) {
                    eng::log::error("Missing attachment marker '{}'", key);
                    return false;
                }
                mount.marker = glm::vec3{marker->transform[3]};
            }
        }
    }
    return true;
}

std::optional<glm::vec3> AttachmentModels::sight(std::uint8_t slot, Attachments parts,
                                                 std::optional<glm::vec3> stock) const {
    if (parts.optic != Attachment::None && valid_attachments(slot, parts))
        return mounts_[slot][static_cast<std::size_t>(parts.optic)].marker;
    return stock;
}

glm::vec3 AttachmentModels::muzzle(std::uint8_t slot, Attachments parts, glm::vec3 stock) const {
    if (parts.muzzle != Attachment::None && valid_attachments(slot, parts))
        return mounts_[slot][static_cast<std::size_t>(parts.muzzle)].marker;
    return stock;
}

eng::Bounds AttachmentModels::fitted_bounds(std::uint8_t slot, Attachments parts,
                                            eng::Bounds stock) const {
    if (!valid_attachments(slot, parts))
        return stock;
    for (const auto part : {parts.optic, parts.muzzle, parts.grip, parts.magazine}) {
        if (part == Attachment::None)
            continue;
        const auto& bounds = mounts_[slot][static_cast<std::size_t>(part)].bounds;
        stock.expand(bounds.min);
        stock.expand(bounds.max);
    }
    return stock;
}

int AttachmentModels::draw(const eng::Shader& shader, const glm::mat4& grip, std::uint8_t slot,
                           Attachments parts, bool depth) const {
    if (parts == Attachments{} || !valid_attachments(slot, parts))
        return 0;
    int calls = 0;
    for (const auto part : {parts.optic, parts.muzzle, parts.grip, parts.magazine}) {
        if (part == Attachment::None)
            continue;
        const auto& mount = mounts_[slot][static_cast<std::size_t>(part)];
        const auto model = grip * mount.local;
        shader.set_mat4("u_model", model);
        if (!depth)
            shader.set_mat3("u_normal_matrix", glm::mat3(glm::transpose(glm::inverse(model))));
        for (const auto& surface : meshes_[mount.mesh]) {
            if (!depth) {
                shader.set_vec3("u_tint", surface.tint);
                shader.set_vec3("u_emissive", surface.emission);
            }
            surface.mesh.draw();
            ++calls;
        }
    }
    if (!depth)
        shader.set_vec3("u_emissive", glm::vec3{0.0f});
    return calls;
}

}  // namespace game
