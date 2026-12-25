#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/traversal.h"

namespace game {

void install_lifts(eng::PhysicsWorld& world, const Traversal& traversal);

// Safe to repeat for multiple players in one world, and to rewind before
// replaying unacknowledged commands.
void sync_lifts(eng::PhysicsWorld& world, const Traversal& traversal, std::uint32_t tick);

// Feet on the previous tick's deck move with it before applying input.
glm::vec3 lift_displacement(const Traversal& traversal, std::uint32_t tick, glm::vec3 feet);

}  // namespace game
