#pragma once

#include <cctype>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/shared/duel.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

// Text for the Duel (M104) HUD. Pure so the wording is unit-tested; the
// drawing lives with the rest of the match HUD in match_hud.cpp.
namespace game::duel_ui {

inline std::string upper(std::string_view text) {
    std::string out(text);
    for (auto& c : out)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

inline std::string weapon_round(std::uint8_t round) {
    return upper(kWeaponNames[duel_weapon(round)]) + " ROUND";
}

inline std::string round_line(const RoundView& round) {
    return std::format("ROUND {}   /   {}   /   FIRST TO {}", round.number,
                       weapon_round(round.number), kDuelRoundsToWin);
}

// The big centre banner, or empty while the round is live.
struct Banner {
    std::string title;
    std::string detail;
    bool good = true;
};

inline Banner banner(const RoundView& round, Team mine, bool opponent_present) {
    if (round.phase == RoundPhase::Buy) {
        if (!opponent_present)
            return {"WAITING FOR OPPONENT", "SHARE THE INVITE LINK FROM THE SESSION MENU", true};
        return {weapon_round(round.number), std::to_string((round.ticks + 59) / 60), true};
    }
    if (round.phase != RoundPhase::Result)
        return {};
    if (round.reason == RoundReason::Timeout)
        return {"DRAW", "TIME RAN OUT", false};
    if (round.reason == RoundReason::Draw)
        return {"DRAW", "TRADED", false};
    const bool won = round.winner == mine;
    return {won ? "ROUND WON" : "ROUND LOST",
            "NEXT: " + weapon_round(next_duel_round(round.number)), won};
}

}  // namespace game::duel_ui
