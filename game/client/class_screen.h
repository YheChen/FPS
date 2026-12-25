#pragma once

#include <imgui.h>

#include <array>
#include <optional>

#include "game/client/settings.h"
#include "game/shared/player_class.h"

namespace game {

struct MenuStatus;

class ClassScreen {
public:
    // True starts the firing range with the selected, saved class.
    bool draw(ImVec2 origin, float scale, const MenuStatus& status, Settings& settings);
    bool back();

private:
    enum class Edit { None, Rename, Duplicate, Reset };
    enum class Tab { Loadout, Primary, Sidearm };
    Edit edit_ = Edit::None;
    Tab tab_ = Tab::Loadout;
    std::optional<PlayerClass> proposal_;
    std::array<char, kMaxClassNameLength + 1> name_{};
    bool focus_name_ = false;
    bool invalid_name_ = false;
    bool inspect_ = false;
    float yaw_ = 0.0f;
};

}  // namespace game
