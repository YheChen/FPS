#pragma once

#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/rendering/camera.h"
#include "game/client/net_client.h"

namespace game {

std::string objective_event_text(const ObjectiveEventMsg& event, std::string_view actor);

void draw_match_hud(const NetClient& net, const eng::Camera& camera, double render_tick);

// World position of the label's anchor. Drawn underneath scoreboard and menus.
void draw_world_label(const eng::Camera& camera, const glm::vec3& anchor, std::string_view label,
                      const glm::vec3& color);

}  // namespace game
