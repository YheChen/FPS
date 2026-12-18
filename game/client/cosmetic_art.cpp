#include "game/client/cosmetic_art.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

#include "game/shared/cosmetics.h"

namespace game {
namespace {

struct Material {
    std::string_view name;
    WeaponTints palette;
};

struct PreviewPart {
    std::size_t material;
    ImVec2 a, b, c, d;
};

#include "game/client/cosmetic_art.inc"

static_assert(std::size(kStencils) == kCosmeticCount);
std::uint32_t spray_atlas = 0;

}  // namespace

WeaponTints weapon_tints(std::string_view material, glm::vec3 stock) {
    WeaponTints result;
    result.fill(stock);
    for (const auto& entry : kMaterials) {
        if (material == entry.name) {
            result = entry.palette;
            result[0] = stock;
            break;
        }
    }
    return result;
}

namespace ui {

void set_spray_atlas(std::uint32_t atlas_id) {
    spray_atlas = atlas_id;
}

void draw_cosmetic_art(ImDrawList* draw, ImVec2 center, float size, CosmeticKind kind,
                       std::uint8_t id, ImU32 color) {
    if (id > kCosmeticCount || size <= 0.0f)
        return;
    if (kind == CosmeticKind::Skin) {
        const auto point = [&](ImVec2 v) {
            return ImVec2{center.x + v.x * size, center.y + v.y * size};
        };
        for (const auto& part : kRifle) {
            // The weapon shader takes linear tints. ImGui draws in display space.
            const auto& rgb = kMaterials[part.material].palette[id];
            const auto tint = ImGui::ColorConvertFloat4ToU32(
                {std::sqrt(rgb.r), std::sqrt(rgb.g), std::sqrt(rgb.b), 1.0f});
            draw->AddQuadFilled(point(part.a), point(part.b), point(part.c), point(part.d), tint);
        }
        return;
    }
    if (id == 0)
        return;
    const ImVec2 origin{center.x - 0.5f * size, center.y - 0.5f * size};
    const auto index = static_cast<unsigned>(id) - 1u;
    if (kind == CosmeticKind::Spray && spray_atlas != 0) {
        const ImVec2 cell{(index & 1u) ? 0.5f : 0.0f, (index & 2u) ? 0.5f : 0.0f};
        draw->AddImage(spray_atlas, origin, {origin.x + size, origin.y + size}, cell,
                       {cell.x + 0.5f, cell.y + 0.5f});
    } else if (kind == CosmeticKind::Emblem) {
        // Coalesce adjacent pixels into horizontal runs. The caller supplies
        // the label colour and opacity, including any colourblind override.
        const float pixel = size / 16.0f;
        float top = origin.y;
        for (const auto row : kStencils[index]) {
            unsigned x = 0;
            while (x < 16) {
                if ((row & (0x8000u >> x)) == 0) {
                    ++x;
                    continue;
                }
                const float left = origin.x + pixel * static_cast<float>(x);
                while (x < 16 && (row & (0x8000u >> x)) != 0)
                    ++x;
                draw->AddRectFilled({left, top},
                                    {origin.x + pixel * static_cast<float>(x), top + pixel}, color);
            }
            top += pixel;
        }
    }
}

}  // namespace ui
}  // namespace game
