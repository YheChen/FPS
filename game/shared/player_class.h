#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "game/shared/attachments.h"
#include "game/shared/house_rules.h"
#include "game/shared/rng.h"
#include "game/shared/weapon.h"

namespace game {

enum class GrenadeKind : std::uint8_t { Frag, Smoke, Flash };
// None is the server-assigned Gun Game loadout, never a class choice.
enum class Perk : std::uint8_t { Quickdraw, LightStep, FlakJacket, Hardline, None };

// The knife and a frag are common to every class. Only the choices travel
// from the player to the server, which derives the ownership bits itself.
struct PlayerClass {
    std::uint8_t primary = kRifleSlot;
    std::uint8_t secondary = kPistolSlot;
    GrenadeKind tactical = GrenadeKind::Smoke;
    Perk perk = Perk::Quickdraw;
    Attachments primary_parts{};
    Attachments secondary_parts{};

    bool operator==(const PlayerClass&) const = default;
};

inline constexpr std::array kPrimarySlots{kRifleSlot, kSmgSlot, kShotgunSlot, kSniperSlot,
                                          kLmgSlot};
inline constexpr std::array kSecondarySlots{kPistolSlot, kRocketSlot};
inline constexpr std::array kDefaultClasses{
    PlayerClass{},
    PlayerClass{kSmgSlot, kPistolSlot, GrenadeKind::Flash, Perk::LightStep},
    PlayerClass{kLmgSlot, kRocketSlot, GrenadeKind::Smoke, Perk::FlakJacket},
};

constexpr bool valid_perk(Perk perk) {
    return perk <= Perk::Hardline;
}

constexpr bool valid_class(PlayerClass choice) {
    return std::find(kPrimarySlots.begin(), kPrimarySlots.end(), choice.primary) !=
               kPrimarySlots.end() &&
           std::find(kSecondarySlots.begin(), kSecondarySlots.end(), choice.secondary) !=
               kSecondarySlots.end() &&
           (choice.tactical == GrenadeKind::Smoke || choice.tactical == GrenadeKind::Flash) &&
           valid_perk(choice.perk) && valid_attachments(choice.primary, choice.primary_parts) &&
           valid_attachments(choice.secondary, choice.secondary_parts);
}

constexpr Attachments attachments_for(const PlayerClass& choice, std::uint8_t slot) {
    if (slot == choice.primary)
        return choice.primary_parts;
    if (slot == choice.secondary)
        return choice.secondary_parts;
    return {};
}

inline Arsenal effective_arsenal(const Arsenal& base, const PlayerClass& choice) {
    Arsenal result = base;
    if (valid_class(choice)) {
        for (auto slot : {choice.primary, choice.secondary}) {
            if (slot < base.size())
                result.weapons[slot] =
                    fitted_weapon(base.at(slot), slot, attachments_for(choice, slot));
        }
    }
    return result;
}

constexpr bool allowed_primary(const PlayerClass& choice, const HouseRules& rules) {
    return owns_weapon(rules.weapons, choice.primary);
}

struct SpawnWeapons {
    std::uint8_t owned;
    std::uint8_t slot;
};

// Start with the actual class, shop or duel inventory. A restricted class
// keeps only allowed weapons. Give it a usable primary if the selected one
// is banned, including when only one weapon is allowed for everyone.
constexpr SpawnWeapons restricted_weapons(std::uint8_t owned, std::uint8_t slot,
                                          const HouseRules& rules,
                                          std::size_t weapon_count = kMaxWeapons) {
    if (rules.weapons == 0xff)
        return {owned, slot};
    const auto loaded = (1u << std::clamp<std::size_t>(weapon_count, 1, kMaxWeapons)) - 1u;
    const auto allowed = static_cast<std::uint8_t>(rules.weapons & loaded);
    owned &= allowed;
    if (!owns_weapon(owned, slot) && allowed != 0) {
        const auto primary = std::find_if(kPrimarySlots.begin(), kPrimarySlots.end(),
                                          [allowed](auto id) { return owns_weapon(allowed, id); });
        slot = primary != kPrimarySlots.end()
                   ? *primary
                   : static_cast<std::uint8_t>(std::countr_zero(allowed));
        owned |= static_cast<std::uint8_t>(1u << slot);
    }
    return {owned, slot};
}

constexpr std::uint8_t class_weapons(PlayerClass choice) {
    if (!valid_class(choice))
        return 0;
    return static_cast<std::uint8_t>((1u << choice.primary) | (1u << choice.secondary) |
                                     (1u << kKnifeSlot));
}

constexpr bool valid_class_mask(std::uint8_t owned) {
    for (const auto primary : kPrimarySlots) {
        for (const auto secondary : kSecondarySlots) {
            if (owned == class_weapons({primary, secondary}))
                return true;
        }
    }
    return false;
}

constexpr PlayerClass bot_class(std::uint8_t id) {
    constexpr std::array presets{
        PlayerClass{kRifleSlot,
                    kPistolSlot,
                    GrenadeKind::Smoke,
                    Perk::Quickdraw,
                    {Attachment::Scope2x, Attachment::None, Attachment::Foregrip}},
        PlayerClass{kSmgSlot,
                    kPistolSlot,
                    GrenadeKind::Flash,
                    Perk::LightStep,
                    {Attachment::RedDot, Attachment::Suppressor}},
        // Keep the support gun's hip accuracy while covering moving allies.
        kDefaultClasses[2],
        PlayerClass{kShotgunSlot,
                    kPistolSlot,
                    GrenadeKind::Flash,
                    Perk::Hardline,
                    {Attachment::None, Attachment::None, Attachment::Foregrip}}};
    return presets[hash_u32(id) % presets.size()];
}

constexpr float blast_damage(float amount, Perk perk) {
    return perk == Perk::FlakJacket ? 0.5f * amount : amount;
}

}  // namespace game
