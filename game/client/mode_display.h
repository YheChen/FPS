#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/shared/objectives.h"
#include "game/shared/party.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// The web menu is available before the map packages. Restrict the selector
// to shipped maps with window and horde spawn markers without loading them.
inline constexpr std::array<std::string_view, 1> kZombieMaps{"maps/depot.glb"};

// Room setup, the live HUD and the final scoreboard all use the wire order.
struct ModeDisplay {
    std::string_view menu;
    std::string_view heading;
    std::string_view stat{};
    std::string_view award = "MOST OBJECTIVES";
};

inline constexpr std::array kModes{
    ModeDisplay{"Free for All", "FREE FOR ALL"},
    ModeDisplay{"Team Deathmatch", "TEAM DEATHMATCH"},
    ModeDisplay{"Capture the Flag", "CAPTURE THE FLAG"},
    ModeDisplay{"Domination", "DOMINATION"},
    ModeDisplay{"Search & Destroy", "SEARCH & DESTROY"},
    ModeDisplay{"Gun Game", "GUN GAME", "RUNG", "HIGHEST RUNG"},
    ModeDisplay{"Kill Confirmed", "KILL CONFIRMED", "TAGS", "MOST TAGS   /   CONFIRMS + DENIALS"},
    ModeDisplay{"Hardpoint", "HARDPOINT", "HILL (s)", "MOST TIME ON HILL   /   SECONDS"},
    ModeDisplay{"Survival", "SURVIVAL", "REVIVES", "MOST REVIVES"},
    ModeDisplay{"Infected", "INFECTED"},
    ModeDisplay{"One in the Chamber", "ONE IN THE CHAMBER", "LIVES", "LAST STANDING"},
    ModeDisplay{"1v1 Duel", "1V1 DUEL", "ROUNDS", "MOST ROUNDS"},
    ModeDisplay{"Zombies", "ZOMBIES", "REVIVES", "MOST REVIVES"}};
static_assert(kModes.size() == static_cast<std::size_t>(kLastMatchMode) + 1);

constexpr const ModeDisplay& mode_display(MatchMode mode) {
    return kModes[static_cast<std::size_t>(mode)];
}

constexpr std::string_view infected_side(Team team) {
    return team == Team::A ? "SURVIVORS" : "INFECTED";
}

inline std::string survivor_count(std::uint16_t count) {
    return std::format("{} {}", count, count == 1 ? "SURVIVOR" : "SURVIVORS");
}

// A map rotation and its first snapshot travel on separate channels. Avoid
// ranking a new match on data from the old one while the second arrives.
inline std::uint16_t live_objective_score(MatchMode mode, const ObjectiveState& state,
                                          std::uint8_t id, std::uint16_t deaths = 0) {
    if (mode != state.mode || id >= kMaxPlayers)
        return 0;
    if (mode == MatchMode::GunGame)
        return static_cast<std::uint16_t>(state.rungs[id] + 1);
    if (mode == MatchMode::Oitc)
        return lives_left(deaths);
    return state.objective_counts[id];
}

inline std::string objective_event_text(const ObjectiveEventMsg& event, std::string_view actor) {
    const char* verb = "took";
    switch (event.kind) {
        case ObjectiveKind::Taken:
            break;
        case ObjectiveKind::Dropped:
            verb = "dropped";
            break;
        case ObjectiveKind::Returned:
            verb = "returned";
            break;
        case ObjectiveKind::Captured:
            verb = "captured";
            break;
        case ObjectiveKind::PointCaptured:
            return std::format("Team {} captured {}", team_name(event.team), "ABC"[event.index]);
        case ObjectiveKind::Promoted:
        case ObjectiveKind::Demoted:
            return std::format("{} {} to {}  /  rung {}", actor,
                               event.kind == ObjectiveKind::Promoted ? "advanced" : "fell back",
                               kWeaponNames[kGunLadder[event.index]], event.index + 1);
        case ObjectiveKind::Confirmed:
            return std::format("{} confirmed a kill for team {}", actor, team_name(event.team));
        case ObjectiveKind::Denied:
            return std::format("{} denied a kill", actor);
        case ObjectiveKind::HillChanged:
            return std::format("Hardpoint moved to hill {}", event.index + 1);
    }
    const auto flag = team_name(static_cast<Team>(event.index));
    if (event.player == kNoPlayer)
        return std::format("Flag {} returned home", flag);
    return std::format("{} {} flag {}", actor, verb, flag);
}

}  // namespace game
