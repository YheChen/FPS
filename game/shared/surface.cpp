#include "game/shared/surface.h"

#include <cstddef>
#include <cstdint>

#include "engine/assets/gltf_loader.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"

namespace game {

std::uint32_t surface_tag(const eng::GltfModel& map, const eng::GltfNode& node,
                          const eng::GltfPrimitive& primitive) {
    if (node.name.ends_with(":metal"))
        return static_cast<std::uint32_t>(Surface::Metal);
    if (node.name.ends_with(":wood"))
        return static_cast<std::uint32_t>(Surface::Wood);
    if (node.name.ends_with(":concrete"))
        return static_cast<std::uint32_t>(Surface::Concrete);

    // Untagged maps keep the original impact decal material rule.
    if (primitive.material >= 0 &&
        static_cast<std::size_t>(primitive.material) < map.materials.size()) {
        const auto& material = map.materials[static_cast<std::size_t>(primitive.material)];
        if (material.name == "mat_pillar" || material.metallic >= 0.5f)
            return static_cast<std::uint32_t>(Surface::Metal);
    }
    return static_cast<std::uint32_t>(Surface::Concrete);
}

Surface surface_underfoot(const eng::PhysicsWorld& world, glm::vec3 feet) {
    // Interpolated feet can straddle the lip of a ramp. Probe one walkable
    // step either side of them without picking up a floor far below a ledge.
    constexpr float step = eng::CharacterConfig{}.step_height;
    constexpr glm::vec3 down{0.0f, -1.0f, 0.0f};
    const auto hit = world.raycast(feet - down * step, down, 2.0f * step);
    if (!hit || hit->material > static_cast<std::uint32_t>(Surface::Wood))
        return Surface::Concrete;
    return static_cast<Surface>(hit->material);
}

}  // namespace game
