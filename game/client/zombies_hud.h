#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

// Zombies (M126): the text of the top bar, free of ImGui so the tests can
// read it. survival_hud.h draws it.
namespace game::zombies_ui {

struct TopBar {
    std::string round;   // left, large
    std::string status;  // middle, first line
    std::string detail;  // middle, second line
    std::string left;    // right, large
    float fill = 0.0f;   // the strip under the bar, 0..1
    bool alert = false;  // drawn in the danger colour
};

// `team` is the number of players on the players' team, for the round size.
inline TopBar top_bar(std::uint16_t round, const SurvivalView& view, std::size_t team) {
    TopBar bar;
    bar.round = std::format("ROUND {}", round);
    if (view.break_ticks > 0) {
        bar.status = std::format("ROUND {} CLEARED", round);
        bar.detail = std::format("NEXT IN {}s", (view.break_ticks + 59) / 60);
        bar.fill = std::clamp(static_cast<float>(view.break_ticks) / kZombieBreakTicks, 0.0f, 1.0f);
        return bar;
    }
    const auto total =
        std::max(zombie_round_total(round, std::max<std::size_t>(team, 1)), view.remaining);
    const auto remaining = view.wave == round ? view.remaining : total;
    bar.status = "ZOMBIES";
    bar.detail = std::format("{:.0f} HEALTH", zombie_health(round));
    bar.left = std::format("{} LEFT", remaining);
    bar.fill = total ? static_cast<float>(remaining) / static_cast<float>(total) : 0.0f;
    bar.alert = remaining != 0 && remaining <= 3;
    return bar;
}

struct BossBar {
    std::string_view warning;
    float fill = 0.0f;
    bool open = false;
};

inline BossBar boss_bar(const ZombieBossView& view) {
    if (!view.serial)
        return {};
    const float fill = static_cast<float>(view.health) / 1000.0f;
    switch (view.action) {
        case BossAction::Charge:
            return {"CHARGE   /   SIDESTEP", fill, false};
        case BossAction::Slam:
            return {"SLAM   /   GET CLEAR", fill, false};
        case BossAction::Open:
            return {"EXPOSED   /   FIRE", fill, true};
        case BossAction::None:
            return {"ARMORED", fill, false};
    }
    return {};
}

inline std::string machine_line(const MapMarkers& map, const ZombieEconomy& economy) {
    std::string line;
    if (map.power)
        line = economy.power ? "POWER ON" : "POWER OFF";
    if (economy.crate < map.random_crates.size()) {
        if (!line.empty())
            line += "   /   ";
        const auto pad = economy.crate;
        const auto room = pad < map.crate_rooms.size() && !map.crate_rooms[pad].empty()
                              ? map.crate_rooms[pad]
                              : std::format("C{}", pad + 1);
        line += std::format("CRATE {}  {}/{}", room, kCrateUses - economy.crate_uses, kCrateUses);
    }
    return line;
}

inline std::string perk_line(const Loadout& loadout) {
    std::string line;
    for (const auto perk : {ZombiePerk::Hull, ZombiePerk::Ratchet, ZombiePerk::Relay,
                            ZombiePerk::Pulse, ZombiePerk::Hush}) {
        if (!has_zombie_perk(loadout.zombie_perks, perk))
            continue;
        if (!line.empty())
            line += "   /   ";
        line += zombie_perk_name(perk);
    }
    if (owns_weapon(loadout.upgrades, loadout.slot))
        line += line.empty() ? "UPGRADED" : "   /   UPGRADED";
    return line;
}

struct Prompt {
    std::string text;
    bool unavailable = false;
};

// The server chooses a target again when it consumes the Use command.
// Describe the last confirmed wallet and the predicted magazine, even when
// the player is holding another weapon.
inline Prompt use_prompt(std::string_view key, const MapMarkers& map, const ZombieTarget& target,
                         const ZombieEconomy& economy, std::uint32_t points, const Loadout& loadout,
                         const Arsenal& arsenal, std::uint8_t allowed, bool gamepad = false) {
    if (target.kind == ZombieUse::Window && target.index < economy.boards.size()) {
        const auto count = economy.boards[target.index];
        if (count < kWindowBoards)
            return {std::format("Hold {} to repair window   /   {} of {} boards", key, count,
                                kWindowBoards)};
    }
    // The controller shares a button with reload, so a purchase starts at
    // the hold threshold. Keyboard and touch Use can be a single tap.
    const auto action = [&] {
        return gamepad ? std::format("Hold {} to", key) : std::format("{}:", key);
    };
    if (target.kind == ZombieUse::Power && map.power && !economy.power)
        return {std::format("{} turn on power for the team", action())};
    if (target.kind == ZombieUse::Perk && target.index < map.perk_machines.size()) {
        constexpr std::array<std::string_view, 5> effects{
            "+50 health", "Faster reload", "Faster revive", "Faster fire", "Delay attacks"};
        const auto perk = map.perk_machines[target.index].perk;
        const auto price = zombie_perk_price(perk);
        const auto name = zombie_perk_name(perk);
        if (!economy.power)
            return {std::format("{} for {}   /   Power required", name, price), true};
        if (has_zombie_perk(loadout.zombie_perks, perk))
            return {std::format("{}   /   Already owned", name), true};
        if (std::popcount(loadout.zombie_perks) >= 4)
            return {std::format("{}   /   Four perks equipped", name), true};
        return {std::format("{} buy {} for {}   /   {}", action(), name, price,
                            effects.at(static_cast<std::size_t>(perk))),
                points < price};
    }
    const auto available = [&](std::uint8_t slot) {
        return owns_weapon(allowed, slot) && slot < arsenal.size() && !arsenal.at(slot).melee;
    };
    if (target.kind == ZombieUse::Bench && map.bench) {
        const auto slot = loadout.slot;
        if (!economy.power)
            return {std::format("Upgrade for {}   /   Power required", kZombieBenchPrice), true};
        if (!available(slot) || !owns_weapon(loadout.owned, slot))
            return {"Equip a gun to upgrade it", true};
        if (owns_weapon(loadout.upgrades, slot))
            return {std::format("{}   /   Already upgraded", kWeaponNames[slot]), true};
        return {
            std::format("{} upgrade {} for {}", action(), kWeaponNames[slot], kZombieBenchPrice),
            points < kZombieBenchPrice};
    }
    if (target.kind == ZombieUse::Crate && target.index == economy.crate &&
        target.index < map.random_crates.size()) {
        for (std::uint8_t slot = 0; slot < kMaxWeapons; ++slot) {
            if (available(slot))
                return {std::format("{} draw a random gun for {}", action(), kZombieCratePrice),
                        points < kZombieCratePrice};
        }
        return {"Guns disabled by house rules", true};
    }
    if (target.kind == ZombieUse::Barrier && target.index < map.barriers.size()) {
        const auto price = map.barriers[target.index].price;
        return {std::format("{} open barrier for {}", action(), price), points < price};
    }
    if (target.kind == ZombieUse::WallGun && target.index < map.wallguns.size()) {
        const auto& gun = map.wallguns[target.index];
        if (!owns_weapon(allowed, gun.weapon) || gun.weapon >= arsenal.size())
            return {"Weapon disabled by house rules", true};
        const auto name = kWeaponNames[gun.weapon];
        const bool ammo = owns_weapon(loadout.owned, gun.weapon);
        if (ammo &&
            loadout.weapons[gun.weapon].ammo >=
                weapon_capacity(arsenal.at(gun.weapon), owns_weapon(loadout.upgrades, gun.weapon)))
            return {std::format("{}   /   Magazine full", name)};
        const auto price = ammo ? gun.ammo_price : gun.price;
        return {std::format("{} buy {}{} for {}", action(), name, ammo ? " ammo" : "", price),
                points < price};
    }
    return {};
}

// A new arrival starts out dead, with no down or previous death.
// They do not increase the current round's frozen horde size.
constexpr bool joining_next_round(bool alive, bool downed, std::uint16_t deaths) {
    return !alive && !downed && deaths == 0;
}

inline std::string_view out_line(bool joining) {
    return joining ? "JOINING NEXT ROUND" : "OUT   /   BACK NEXT ROUND";
}

}  // namespace game::zombies_ui
