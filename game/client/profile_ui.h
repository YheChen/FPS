#pragma once

#include <imgui.h>

#include <array>
#include <optional>
#include <string>

#include "game/client/settings.h"
#include "game/shared/protocol.h"

namespace game {

// The draft stays out of Settings until the player explicitly switches.
struct ProfileEditor {
    bool revealed = false;
    bool restored = false;
    double copied_until = 0;
    std::array<char, kProfileSecretLength + 2> draft{};  // Reject overlong pastes.

    void draw(ImDrawList* draw, ImVec2 origin, float width, float scale, Settings& settings,
              bool lobby, std::optional<RankTier> tier);
};

void copy_text(const std::string& value, const char* prompt);

}  // namespace game
