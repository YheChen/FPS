#pragma once

#include <cctype>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/shared/duel.h"
#include "game/shared/house_rules.h"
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

inline std::string weapon_round(std::uint8_t round, const HouseRules& rules = {}) {
    return upper(kWeaponNames[duel_weapon(round, rules.weapons)]) + " ROUND";
}

inline std::string round_line(const RoundView& round, const HouseRules& rules = {}) {
    return std::format("ROUND {}   /   {}   /   FIRST TO {}", round.number,
                       weapon_round(round.number, rules),
                       rules.score_limit ? rules.score_limit : kDuelRoundsToWin);
}

// The big centre banner, or empty while the round is live.
struct Banner {
    std::string title;
    std::string detail;
    bool good = true;
};

inline Banner banner(const RoundView& round, Team mine, bool opponent_present,
                     const HouseRules& rules = {}) {
    if (round.phase == RoundPhase::Buy) {
        if (!opponent_present)
            return {"WAITING FOR OPPONENT", "SHARE THE INVITE LINK FROM THE SESSION MENU", true};
        return {weapon_round(round.number, rules), std::to_string((round.ticks + 59) / 60), true};
    }
    if (round.phase != RoundPhase::Result)
        return {};
    if (round.reason == RoundReason::Timeout)
        return {"DRAW", "TIME RAN OUT", false};
    if (round.reason == RoundReason::Draw)
        return {"DRAW", "TRADED", false};
    const bool won = round.winner == mine;
    return {won ? "ROUND WON" : "ROUND LOST",
            "NEXT: " + weapon_round(next_duel_round(round.number), rules), won};
}

}  // namespace game::duel_ui
