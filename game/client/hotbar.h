#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "game/shared/player_class.h"
#include "game/shared/weapon.h"

namespace game {

// Positions are zero-based indices into the player's bindings. Values are
// weapon IDs used by simulation and the wire. A missing role leaves a hole.
class Hotbar {
public:
    explicit Hotbar(std::uint8_t owned, const PlayerClass& preferred = {}) {
        static_assert(kPrimarySlots.size() + kSecondarySlots.size() + 1 == kMaxWeapons);
        std::size_t extra = 3;
        const auto place = [&](std::size_t position, const auto& group, std::uint8_t choice) {
            // A shop or house rule can remove a class weapon. In that case
            // take the first owned gun in that group, independent of equip order.
            for (auto slot : group) {
                if (owns_weapon(owned, slot) && (!weapons_[position] || slot == choice))
                    weapons_[position] = slot;
            }
            for (auto slot : group) {
                if (owns_weapon(owned, slot) && weapons_[position] != slot)
                    weapons_[extra++] = slot;
            }
        };
        place(0, kPrimarySlots, preferred.primary);
        place(1, kSecondarySlots, preferred.secondary);
        if (owns_weapon(owned, kKnifeSlot))
            weapons_[2] = kKnifeSlot;
    }

    std::optional<std::uint8_t> weapon(std::size_t position) const {
        return position < weapons_.size() ? weapons_[position] : std::nullopt;
    }

    std::optional<std::size_t> index(std::uint8_t slot) const {
        for (std::size_t i = 0; i < weapons_.size(); ++i) {
            if (weapons_[i] == slot)
                return i;
        }
        return std::nullopt;
    }

    // Traverse the visible order starting after the current gun. A stale
    // selection after a respawn starts at the first or last visible gun.
    std::uint8_t cycle(std::uint8_t current, std::int64_t steps) const {
        if (!steps)
            return current;
        const auto start = index(current).value_or(steps > 0 ? kMaxWeapons - 1 : 0);
        std::array<std::uint8_t, kMaxWeapons> order{};
        std::size_t count = 0;
        for (std::size_t i = 1; i <= kMaxWeapons; ++i) {
            const auto offset = steps > 0 ? i : kMaxWeapons - i;
            if (const auto slot = weapons_[(start + offset) % kMaxWeapons])
                order[count++] = *slot;
        }
        if (!count)
            return current;
        // Subtract one before taking the magnitude, even for INT64_MIN.
        const auto offset = steps > 0 ? steps - 1 : -(steps + 1);
        return order[static_cast<std::size_t>(offset % static_cast<std::int64_t>(count))];
    }

private:
    std::array<std::optional<std::uint8_t>, kMaxWeapons> weapons_{};
};

// Observe the predicted weapon, so a cancelled request or multiple key
// presses before one simulation tick cannot become a quick-swap target.
class PreviousWeapon {
public:
    void observe(std::uint8_t active, std::uint8_t owned) {
        if (!owns_weapon(owned, active)) {
            *this = {};
            return;
        }
        if (active_ != active) {
            previous_ = active_;
            active_ = active;
        }
        if (previous_ && !owns_weapon(owned, *previous_))
            previous_.reset();
    }

    std::optional<std::uint8_t> slot() const { return previous_; }

private:
    std::optional<std::uint8_t> active_;
    std::optional<std::uint8_t> previous_;
};

}  // namespace game
