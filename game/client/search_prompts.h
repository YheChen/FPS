#pragma once

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "game/client/weapon_controls.h"
#include "game/shared/health.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/search.h"
#include "game/shared/weapon.h"

namespace game::search_ui {

struct BombPrompt {
    glm::vec3 point;
    std::string message;
    bool unavailable = false;
    float progress = -1.0f;
};

// Only these two holds take precedence over a door. The server chooses a
// defuser, so a nearby teammate must never inherit another player's meter.
inline std::optional<BombPrompt> bomb_hold(const RoundView& round, const Sites& sites, Team team,
                                           std::uint8_t id, glm::vec3 feet, std::string_view use,
                                           bool holding_use, bool moving) {
    const bool planting = round.phase == RoundPhase::Live;
    std::uint8_t site = round.site;
    if (planting) {
        if (team != round.attackers || round.carrier != id)
            return std::nullopt;
        site = plant_site(feet, sites);
        if (site == kNoPlayer)
            return std::nullopt;
    } else if (round.phase != RoundPhase::Planted || team == round.attackers ||
               glm::distance(feet, round.bomb) > kDefuseRadius) {
        return std::nullopt;
    }

    const auto point = planting ? sites[site] : round.bomb;
    // The first planted snapshot can still name the successful planter.
    if (!planting && round.progress && round.actor != id)
        return BombPrompt{point, "Teammate defusing", true};
    const auto action = planting ? "plant" : "defuse";
    const char name = site < sites.size() ? "AB"[site] : '?';
    if (moving)
        return BombPrompt{point, std::format("Stand still to {} at {}", action, name), true};
    const int duration = planting ? kPlantTicks : kDefuseTicks;
    const auto progress =
        holding_use && round.actor == id
            ? std::min(1.0f, static_cast<float>(round.progress) / static_cast<float>(duration))
            : 0.0f;
    return BombPrompt{point,
                      std::format("Hold [{}] to {} at {} / {}s", use, action, name, duration / 60),
                      false, progress};
}

// Recovery is automatic. Leave enough room to see the prompt before
// stepping into range, without competing with actions bound to Use.
inline std::optional<BombPrompt> bomb_pickup(const RoundView& round, Team team, glm::vec3 feet) {
    if (round.phase != RoundPhase::Live || team != round.attackers || round.carrier != kNoPlayer)
        return std::nullopt;
    const auto distance = glm::distance(feet, round.bomb);
    if (distance > kBombPickupRadius + 2.0f)
        return std::nullopt;
    return BombPrompt{round.bomb, distance <= kBombPickupRadius ? "Picking up bomb"
                                                                : "Walk over bomb to pick it up"};
}

struct ShopOffer {
    std::string label;
    std::string status;
    bool available = false;
};

// Search and Survival keep the previous weapon in the inventory. Buying an
// owned gun again is rejected, even if its magazine is empty.
inline ShopOffer shop_offer(const ShopOption& option, const HouseRules& rules, const Wallet& wallet,
                            std::uint8_t armor, std::uint8_t grenades, std::uint8_t equipped) {
    const auto item = option.item;
    std::string label{option.label};
    if (!allowed_purchase(item, rules))
        return {label, "Disabled"};
    if (const auto slot = purchase_slot(item)) {
        if (owns_weapon(wallet.owned, *slot))
            return {label, "Owned"};
        if (equipped < kWeaponLabels.size())
            label = std::format("{} / Stow {}", label, kWeaponLabels[equipped]);
    } else if (item == BuyItem::Armor) {
        if (armor >= kMaxArmor)
            return {label, "Full"};
        if (armor)
            label = "Refill armor";
    } else if (item == BuyItem::Grenade) {
        if (grenades)
            return {label, "Owned"};
    } else if (wallet.tactical != GrenadeKind::Frag) {
        return {label, wallet.tactical == GrenadeKind::Smoke ? "Smoke equipped" : "Flash equipped"};
    }
    const int cost = price(item);
    if (wallet.money < cost)
        return {label, std::format("${} / ${} short", cost, cost - wallet.money)};
    return {label, std::format("${}", cost), true};
}

}  // namespace game::search_ui
