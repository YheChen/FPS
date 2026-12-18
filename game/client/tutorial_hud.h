#pragma once

#include "engine/rendering/camera.h"
#include "game/client/settings.h"
#include "game/client/tutorial.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"

namespace game {

void draw_tutorial(const Tutorial& tutorial, const eng::Camera& camera, const Settings& settings,
                   const PlayerState& player, const Loadout& loadout, const Arsenal& arsenal,
                   bool touch, bool controller);

}  // namespace game
