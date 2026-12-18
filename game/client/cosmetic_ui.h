#pragma once

#include <imgui.h>

#include <optional>

#include "game/client/cosmetic_picker.h"
#include "game/shared/cosmetics.h"

namespace game {

class NetClient;
struct Settings;

struct CosmeticScreen {
    CosmeticPicker picker;
    std::optional<Cosmetics> pending;
    double sent_at = 0.0;

    void draw(ImVec2 origin, float scale, NetClient* net, const Settings& settings);
};

}  // namespace game
