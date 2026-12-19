#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

std::string_view match_mode_name(MatchMode mode);
std::optional<MatchMode> match_mode_from_name(std::string_view name);

inline constexpr std::array kGunLadder{kPistolSlot, kSmgSlot,    kRifleSlot,  kShotgunSlot,
                                       kLmgSlot,    kSniperSlot, kRocketSlot, kKnifeSlot};
static_assert(kGunLadder.size() == kMaxWeapons);
inline constexpr std::uint16_t kConfirmGoal = 30;
inline constexpr std::uint16_t kHardpointGoal = 150;
inline constexpr float kPointRadius = 3.0f;

constexpr std::uint16_t default_score_limit(MatchMode mode) {
    switch (mode) {
        case MatchMode::Ctf:
            return 3;
        case MatchMode::Domination:
            return 200;
        case MatchMode::KillConfirmed:
            return kConfirmGoal;
        case MatchMode::Hardpoint:
            return kHardpointGoal;
        case MatchMode::Search:
        case MatchMode::Duel:
            return 7;
        default:
            return 0;
    }
}

void equip_rung(Loadout& loadout, const Arsenal& arsenal, std::uint8_t rung);
// Resolve one enemy kill. Returns true only for the winning knife kill.
bool gun_game_kill(std::uint8_t& killer_rung, std::uint8_t& victim_rung, std::uint8_t weapon);
bool in_zone(glm::vec3 position, const PointState& zone);

struct Contestant {
    Team team = Team::A;
    glm::vec3 position{0.0f};
    bool alive = false;
};
using Contestants = std::array<Contestant, kMaxPlayers>;

// The server advances this once, after everyone's movement and combat.
// All ties use slot order except that a friendly return wins a simultaneous touch.
struct Objectives {
    ObjectiveLayout layout{};
    ObjectiveState state{};
    std::array<std::uint16_t, 2> scores{};
    std::array<int, 3> held_ticks{};  // per point in Domination, per team in Hardpoint

    std::uint16_t goal = 0;

    void reset(MatchMode mode, const ObjectiveLayout& markers, std::uint16_t score_limit = 0);
    std::optional<ObjectiveEventMsg> drop(std::uint8_t id, glm::vec3 position);
    void drop_tag(Team victim, glm::vec3 position);
    std::vector<ObjectiveEventMsg> advance(const Contestants& players);
    bool won() const;
};

}  // namespace game
