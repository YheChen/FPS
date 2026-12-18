#pragma once

#include <glm/glm.hpp>

namespace eng {
class PhysicsWorld;
}  // namespace eng

namespace game {

enum class FootfallBank { Concrete, Metal, Wood };

// Query only when a step or landing fires. A missed ray uses the base sound.
FootfallBank surface_underfoot(const eng::PhysicsWorld& world, glm::vec3 feet);

}  // namespace game
