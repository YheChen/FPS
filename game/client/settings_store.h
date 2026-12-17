#pragma once

#include "game/client/settings.h"

namespace game {

Settings load_settings();
void save_settings(const Settings& settings);

}  // namespace game
