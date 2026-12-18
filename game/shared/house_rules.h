#pragma once

#include <cstdint>

namespace game {

enum class MatchMode : std::uint8_t;

// Immutable for the life of a game. Zero selects the mode's usual score
// target (including no target). Each weapon slot has one bit in weapons.
struct HouseRules {
    std::uint16_t time_limit = 300;
    std::uint16_t score_limit = 0;
    float gravity_scale = 1.0f;
    float speed_scale = 1.0f;
    float jump_scale = 1.0f;
    float health_scale = 1.0f;
    float damage_scale = 1.0f;
    std::uint8_t weapons = 0xff;
    bool headshots_only = false;
    bool grenades = true;
    bool killstreaks = true;
    bool hardcore = false;

    bool operator==(const HouseRules&) const = default;
};

bool offer_headshots(MatchMode mode, std::uint8_t weapons);
bool fixed_weapons(MatchMode mode);
bool timed_rules(MatchMode mode);
std::uint16_t max_score_limit(MatchMode mode);
bool valid_rules(const HouseRules& rules, MatchMode mode);

}  // namespace game
