#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>

#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

// Zombies (M126): the text of the top bar, free of ImGui so the tests can
// read it. survival_hud.h draws it.
namespace game::zombies_ui {

struct TopBar {
    std::string round;   // left, large
    std::string status;  // middle, first line
    std::string detail;  // middle, second line
    std::string left;    // right, large
    float fill = 0.0f;   // the strip under the bar, 0..1
    bool alert = false;  // drawn in the danger colour
};

// `team` is the number of players on the players' team, for the round size.
inline TopBar top_bar(std::uint16_t round, const SurvivalView& view, std::size_t team) {
    TopBar bar;
    bar.round = std::format("ROUND {}", round);
    if (view.break_ticks > 0) {
        bar.status = std::format("ROUND {} CLEARED", round);
        bar.detail = std::format("NEXT IN {}s", (view.break_ticks + 59) / 60);
        bar.fill = std::clamp(static_cast<float>(view.break_ticks) / kZombieBreakTicks, 0.0f, 1.0f);
        return bar;
    }
    const auto total =
        std::max(zombie_round_total(round, std::max<std::size_t>(team, 1)), view.remaining);
    const auto remaining = view.wave == round ? view.remaining : total;
    bar.status = "ZOMBIES";
    bar.detail = std::format("{:.0f} HEALTH", zombie_health(round));
    bar.left = std::format("{} LEFT", remaining);
    bar.fill = total ? static_cast<float>(remaining) / static_cast<float>(total) : 0.0f;
    bar.alert = remaining != 0 && remaining <= 3;
    return bar;
}

// Shown to a player who bled out and waits for the next round.
inline std::string out_line() {
    return "OUT   /   BACK NEXT ROUND";
}

}  // namespace game::zombies_ui
