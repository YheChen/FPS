#pragma once

#include <cstdint>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/rendering/camera.h"
#include "game/client/hud_bindings.h"
#include "game/shared/player_movement.h"

namespace eng {
class PhysicsWorld;
}

namespace game {
class NetClient;
struct Traversal;

// Submit in server Use order. Only the first action is drawn on a frame.
// Negative progress means an immediate action rather than a hold.
void draw_interaction(const eng::Camera& camera, glm::vec3 point, std::string_view message,
                      bool unavailable = false, float progress = -1.0f);

void draw_door_prompt(const eng::Camera& camera, const HudBindings& hints, const NetClient* net,
                      const Traversal& traversal, const eng::PhysicsWorld& world,
                      const PlayerState& player, const MoveConfig& movement,
                      std::uint32_t open_doors, float yaw, float pitch);

}  // namespace game
