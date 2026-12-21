#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

#include "game/client/settings.h"
#include "game/shared/input_command.h"
#include "game/shared/weapon.h"

namespace game {

inline constexpr std::array kWeaponActions{Action::Weapon1, Action::Weapon2, Action::Weapon3,
                                           Action::Weapon4, Action::Weapon5, Action::Weapon6,
                                           Action::Weapon7, Action::Weapon8};
static_assert(kWeaponActions.size() == kMaxWeapons);

// A quick click can begin and end between two 60 Hz commands. Keep each
// press until the next tick, then follow the held state for subsequent ticks.
class WeaponButtons {
public:
    void update(const Settings& settings, const eng::InputState& input, bool enabled) {
        if (!enabled) {
            *this = {};
            return;
        }
        const auto sample = [&](Action action, Button button) {
            set_button(held_, button, settings.held(input, action));
            if (settings.pressed(input, action))
                set_button(pending_, button, true);
        };
        sample(Action::Fire, Button::Fire);
        sample(Action::Aim, Button::Aim);
        sample(Action::Use, Button::Use);  // A wall purchase can be a single tap.
    }

    void apply(InputCommand& command) {
        command.buttons |= held_.buttons;
        command.buttons |= pending_.buttons;
        pending_ = {};
    }

private:
    InputCommand held_{};
    InputCommand pending_{};
};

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

// The buy panel is centred. Draw and hit-test its rows in the same units
// so orientation and pixel density do not change the item under a finger.
struct ShopControls {
    static constexpr float kHalfHeight = 172;
    static constexpr float kFirstRow = 56;
    static constexpr float kRowHeight = 27;
    static float scale(float width, float height) {
        return std::min({std::clamp(std::min(width / 1280.0f, height / 720.0f), 0.75f, 1.75f),
                         width / 438.0f, height / 540.0f});
    }

    std::size_t selected = 0;

    BuyItem update(const Settings& settings, const eng::InputState& input, float width,
                   float height) {
        if (input.gamepad_connected()) {
            constexpr auto count = std::size(kShopOptions);
            if (input.was_pressed(eng::PadButton::Down))
                selected = (selected + 1) % count;
            if (input.was_pressed(eng::PadButton::Up))
                selected = (selected + count - 1) % count;
            if (input.was_pressed(eng::PadButton::A))
                return kShopOptions[selected].item;
        }
        const float s = scale(width, height);
        for (const auto& tap : input.fingers()) {
            if (tap.phase != eng::FingerPhase::Down || s <= 0)
                continue;
            const float x = (tap.x - 0.5f) * width / s;
            const float y = (tap.y - 0.5f) * height / s + kHalfHeight;
            const float row = (y - kFirstRow) / kRowHeight + 0.5f;
            if (x >= -163 && x <= 163 && row >= 0 && row < std::size(kShopOptions))
                return kShopOptions[static_cast<std::size_t>(row)].item;
        }
        return requested_purchase(settings, input);
    }
};

}  // namespace game
