#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "game/client/settings.h"
#include "game/shared/input_command.h"
#include "game/shared/weapon.h"

namespace game {

inline constexpr std::array kWeaponActions{Action::Weapon1, Action::Weapon2, Action::Weapon3,
                                           Action::Weapon4, Action::Weapon5, Action::Weapon6,
                                           Action::Weapon7, Action::Weapon8};
static_assert(kWeaponActions.size() == kMaxWeapons);

// Build the cycle in travel order starting after the current slot. This also
// handles a stale selection after a Search respawn and a burst of wheel steps.
inline std::uint8_t cycle_weapon(std::uint8_t current, std::int64_t steps, std::uint8_t owned) {
    if (!steps || !owned)
        return current;
    std::array<std::uint8_t, kMaxWeapons> order{};
    std::size_t count = 0;
    for (std::size_t i = 1; i <= kMaxWeapons; ++i) {
        const auto offset = steps > 0 ? i : kMaxWeapons - i;
        const auto slot = static_cast<std::uint8_t>((current + offset) % kMaxWeapons);
        if (owned & (1u << slot))
            order[count++] = slot;
    }
    const auto index = steps > 0 ? steps - 1 : -(steps + 1);
    return order[static_cast<std::size_t>(index) % count];
}

// The shop and the input handler use this same list, including remapped keys.
// The knife's binding buys armour and the launcher has no shop action.
struct ShopOption {
    Action action;
    BuyItem item;
    std::string_view label;
};

inline constexpr ShopOption kShopOptions[] = {
    {Action::Weapon1, BuyItem::Rifle, "Rifle"},     {Action::Weapon2, BuyItem::Smg, "SMG"},
    {Action::Weapon3, BuyItem::Shotgun, "Shotgun"}, {Action::Weapon4, BuyItem::Sniper, "Sniper"},
    {Action::Weapon5, BuyItem::Armor, "Armor"},     {Action::Weapon6, BuyItem::Pistol, "Pistol"},
    {Action::Weapon7, BuyItem::Lmg, "LMG"},         {Action::Smoke, BuyItem::Smoke, "Smoke"},
    {Action::Flash, BuyItem::Flash, "Flash"},       {Action::Grenade, BuyItem::Grenade, "Frag"},
};

inline BuyItem requested_purchase(const Settings& settings, const eng::InputState& input) {
    for (const auto& option : kShopOptions) {
        if (settings.pressed(input, option.action))
            return option.item;
    }
    return BuyItem::None;
}

}  // namespace game
