#pragma once

#include <array>
#include <cstdint>

#include "game/shared/house_rules.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// Presets are shortcuts for the same values a host can edit. The network and
// replay always carry the complete rules, even for an unmodified preset.
enum class HousePreset { Standard, LowGravity, Hardcore, OneShot, Snipers, Custom };

constexpr HouseRules house_preset(HousePreset preset) {
    HouseRules rules;
    switch (preset) {
        case HousePreset::LowGravity:
            rules.gravity_scale = 0.5f;
            break;
        case HousePreset::Hardcore:
            rules.hardcore = true;
            break;
        case HousePreset::OneShot:
            rules.health_scale = 0.1f;
            rules.damage_scale = 10.0f;
            break;
        case HousePreset::Snipers:
            rules.weapons = 1u << kSniperSlot;
            rules.grenades = false;
            rules.killstreaks = false;
            break;
        case HousePreset::Standard:
        case HousePreset::Custom:
            break;
    }
    return rules;
}

constexpr HousePreset selected_preset(const HouseRules& rules) {
    for (const auto preset :
         std::array{HousePreset::Standard, HousePreset::LowGravity, HousePreset::Hardcore,
                    HousePreset::OneShot, HousePreset::Snipers}) {
        if (rules == house_preset(preset))
            return preset;
    }
    return HousePreset::Custom;
}

inline void adapt_house_rules(HouseRules& rules, MatchMode mode) {
    if (!timed_rules(mode))
        rules.time_limit = HouseRules{}.time_limit;
    if (rules.score_limit > max_score_limit(mode))
        rules.score_limit = 0;
    if (fixed_weapons(mode))
        rules.weapons = HouseRules{}.weapons;
    if (!offer_headshots(mode, rules.weapons))
        rules.headshots_only = false;
}

}  // namespace game
