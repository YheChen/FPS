#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/light.h"
#include "engine/rendering/render_target.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"
#include "game/client/attachment_models.h"
#include "game/client/cosmetic_art.h"
#include "game/shared/attachments.h"

namespace game {

struct RenderPrimitive {
    eng::GpuMesh gpu;
    game::WeaponTints colors{};
};

// Each kit piece has a grip-local transform and one or more materials.
struct WeaponModel {
    // Which primitives to draw and where. `primitive` indexes `primitives`.
    struct Part {
        glm::mat4 local{1.0f};
        int primitive = 0;
    };
    std::vector<RenderPrimitive> primitives;
    std::vector<Part> parts;
    const eng::GltfModel* geometry = nullptr;  // Owned by the asset cache, used for wall signs.
    std::optional<eng::Texture2D> atlas;

    // The stock finish samples the kit palette. Equipped skins supply the
    // full colour of each material, just as they do for the untextured knife.
    const eng::Texture2D& texture(std::uint8_t skin, const eng::Texture2D& white) const {
        return skin == 0 && atlas ? *atlas : white;
    }

    // Grip-local muzzle, from the asset's `muzzle` marker node. Absent on a
    // melee weapon, and that absence is what stops a knife from spitting
    // fire: the flash position is a property of the ASSET, so four weapons of
    // four different lengths need no `if (weapon == ...)` in the client.
    std::optional<glm::vec3> muzzle;
    // Grip-local eye position for aiming, from the asset's `sight` marker:
    // put the camera exactly there and the weapon's own sights line up with
    // the middle of the screen. Absent on the sniper, which has an optic
    // rather than irons and is looked THROUGH rather than along, and on the
    // knife, which has no sights -- and in both cases the absence is what
    // keeps them on the plain zoom they had before this marker existed.
    std::optional<glm::vec3> sight;
    // How far the geometry reaches forward of the grip. The arm extends by
    // whatever this leaves over, so every weapon presents its business end
    // at the same distance -- see kViewmodelBusinessEnd.
    float reach = 0.0f;
    eng::Bounds bounds;  // Grip-local stock geometry, before adding attachments.

    bool loaded() const { return !parts.empty(); }
};

// Shares the exact GPU assets used in play. The only extra textures are
// the panel's colour and depth buffers, created on the first visit.
class WeaponPreview {
public:
    WeaponPreview(std::span<const WeaponModel> weapons, const AttachmentModels& attachments,
                  const eng::Texture2D& white)
        : weapons_(weapons), attachments_(attachments), white_(white) {}

    // Called between the world pass and ImGui submission. Zero radians is
    // side-on. The texture is borrowed, bottom-left origin, or 0 on failure.
    std::uint32_t draw(std::uint8_t slot, Attachments parts, std::uint8_t skin, float yaw);

private:
    std::span<const WeaponModel> weapons_;
    const AttachmentModels& attachments_;
    const eng::Texture2D& white_;
    std::optional<eng::RenderTarget> target_;
    std::optional<eng::Shader> shader_;
    bool initialized_ = false;

    struct View {
        std::uint8_t slot;
        Attachments parts;
        std::uint8_t skin;
        float yaw;
        bool operator==(const View&) const = default;
    };
    std::optional<View> last_;
};

}  // namespace game
