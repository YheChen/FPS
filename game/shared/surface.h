#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace eng {
struct GltfModel;
struct GltfNode;
struct GltfPrimitive;
class PhysicsWorld;
}  // namespace eng

namespace game {

// Stored in the static mesh's material tag. Zero is the physics default.
enum class Surface : std::uint32_t { Concrete, Metal, Wood };

std::uint32_t surface_tag(const eng::GltfModel& map, const eng::GltfNode& node,
                          const eng::GltfPrimitive& primitive);

// Query only when a step or landing fires. A missed ray uses the base sound.
Surface surface_underfoot(const eng::PhysicsWorld& world, glm::vec3 feet);

}  // namespace game
