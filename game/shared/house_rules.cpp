#include "game/shared/house_rules.h"

#include <cstdint>

#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

bool fixed_weapons(MatchMode mode) {
    return mode == MatchMode::GunGame || party_mode(mode);
}

bool timed_rules(MatchMode mode) {
    return mode == MatchMode::Ffa || mode == MatchMode::Tdm || mode == MatchMode::Ctf ||
           mode == MatchMode::Domination || mode == MatchMode::KillConfirmed ||
           mode == MatchMode::Hardpoint;
}

std::uint16_t max_score_limit(MatchMode mode) {
    if (round_mode(mode))
        return 15;
    return timed_rules(mode) ? 1000 : 0;
}

bool offer_headshots(MatchMode mode, std::uint8_t weapons) {
    // Splash damage has no head zone. Gun Game requires a rocket kill, and
    // a Duel launcher round needs an allowed sidearm to remain winnable.
    // Zombies attack with melee swings, which cannot hit a head zone.
    if (mode == MatchMode::GunGame || mode == MatchMode::Zombies || weapons == (1u << kRocketSlot))
        return false;
    return mode != MatchMode::Duel || !owns_weapon(weapons, kRocketSlot) ||
           owns_weapon(weapons, kPistolSlot) || owns_weapon(weapons, kKnifeSlot);
}

bool valid_rules(const HouseRules& rules, MatchMode mode) {
    if (rules.headshots_only && !offer_headshots(mode, rules.weapons))
        return false;
    // Positive comparisons reject infinities and NaNs as well as outliers.
    const auto movement = [](float scale) { return scale >= 0.5f && scale <= 2.0f; };
    return mode <= kLastMatchMode && rules.time_limit >= 10 && rules.time_limit <= 1800 &&
           (timed_rules(mode) || rules.time_limit == HouseRules{}.time_limit) &&
           rules.score_limit <= max_score_limit(mode) && movement(rules.gravity_scale) &&
           movement(rules.speed_scale) && movement(rules.jump_scale) &&
           rules.health_scale >= 0.1f && rules.health_scale <= 1.5f &&
           rules.damage_scale >= 0.25f && rules.damage_scale <= 10.0f && rules.weapons &&
           (!fixed_weapons(mode) || rules.weapons == 0xff);
}

}  // namespace game
