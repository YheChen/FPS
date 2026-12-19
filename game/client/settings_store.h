#pragma once

#include "game/client/settings.h"

namespace game {

#if !defined(__EMSCRIPTEN__)
class UserData;
UserData& user_data();
#endif

Settings load_settings();
void save_settings(const Settings& settings);

}  // namespace game
