#pragma once

#include <string_view>

#include "game/client/settings.h"

namespace game {

class NetClient;

std::string_view perk_name(Perk perk);
std::string_view perk_description(Perk perk);

bool can_choose_class(const NetClient& net);
void update_class_picker(NetClient& net, Settings& settings, const eng::InputState& input,
                         bool touch_change);
void draw_class_picker(const NetClient& net, const Settings& settings, bool touch, bool gamepad);

}  // namespace game
