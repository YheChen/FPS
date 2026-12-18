#pragma once

#include <imgui.h>

#include <cstddef>

#include "game/client/challenge_feed.h"
#include "game/shared/challenges.h"

namespace game {

inline constexpr ImU32 kTitleColor = IM_COL32(113, 231, 208, 255);

struct ChallengeScreen {
    bool achievements = false;
    std::size_t page = 0;

    // Returns the number of achievement pages for the current viewport.
    std::size_t draw(ImVec2 origin, float scale, const ChallengeProgress& progress, bool solo);
};

float draw_challenge_notice(ImDrawList* draw, ImVec2 origin, float scale,
                            const ChallengeNotice& notice);
void draw_challenge_banner(ImDrawList* draw, const ChallengeNotice& notice);

}  // namespace game
