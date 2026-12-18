#pragma once

#include <glm/glm.hpp>
#include <span>

#include "engine/physics/physics_world.h"
#include "game/shared/breakables.h"
#include "game/shared/penetration.h"
#include "game/shared/weapon.h"

namespace game {
// Resolve after the player/sentry tests have shortened the ray. Return
// true only if the caller has to change collision and routes.
bool damage_cover(BreakState& state, std::span<const Breakable> pieces, const ShotTrace& trace,
                  const WeaponConfig& weapon, float hit_distance, bool stab);
bool blast_cover(BreakState& state, std::span<const Breakable> pieces,
                 const eng::PhysicsWorld& world, glm::vec3 origin, float radius, float damage,
                 float contact_radius = 0.0f);
}  // namespace game
