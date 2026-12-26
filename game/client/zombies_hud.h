#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/survival.h"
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

// Use the confirmed clock even when the local player has no body to
// track. The compass is relative to the view, including when looking up.
inline std::string landing_clock(std::uint16_t ticks) {
    const int seconds = (ticks + 59) / 60;
    return std::format("{:02}:{:02}", seconds / 60, seconds % 60);
}

inline std::string pad_direction(glm::vec3 offset, glm::vec3 forward) {
    const auto ahead = offset.x * forward.x + offset.z * forward.z;
    const auto right = offset.z * forward.x - offset.x * forward.z;
    if (std::abs(right) > std::abs(ahead) * 0.5f)
        return right > 0 ? "RIGHT" : "LEFT";
    return ahead < 0 ? "BEHIND" : "AHEAD";
}

inline TopBar escape_bar(std::uint16_t round, std::uint16_t ticks, const MapMarkers& map,
                         glm::vec3 feet, glm::vec3 forward, bool participating) {
    TopBar bar;
    bar.round = std::format("ROUND {}", round);
    bar.status = ticks > kZombieExfilTicks - 4 * 60 ? "ESCAPE CALLED" : "EXTRACTION";
    bar.left = landing_clock(ticks);
    bar.fill = static_cast<float>(ticks) / kZombieExfilTicks;
    bar.alert = ticks <= 10 * 60;
    bar.detail = "LANDING PAD";
    if (participating && map.exfil) {
        const auto& pad = *map.exfil;
        if (zombie_inside(feet, pad.center, pad.size)) {
            bar.detail = "ON PAD / HOLD";
        } else {
            const auto offset = pad.center - feet;
            bar.detail = std::format("PAD {} {:.0f}m", pad_direction(offset, forward),
                                     glm::length(glm::vec2{offset.x, offset.z}));
        }
    }
    return bar;
}

inline std::string_view escape_result(const MatchSummaryMsg& summary, std::uint8_t id) {
    if (!summary.exfil_complete)
        return "RUN OVER";
    if (id == kNoPlayer)
        return summary.escaped_mask ? "EXTRACTED" : "NO ESCAPES";
    return zombie_escaped(summary.escaped_mask, id) ? "YOU ESCAPED" : "LEFT BEHIND";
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
    float progress = -1.0f;
};

using Casualties = std::array<std::optional<glm::vec3>, kMaxPlayers>;

// Revives take Use in casualty slot order, even if a machine is nearer.
// Moving prevents a revive but does not prevent shopping or repairing.
inline std::uint8_t revive_target(const Casualties& casualties, const SurvivalView& wave,
                                  glm::vec3 feet, bool moving, ZombieUse item) {
    if (moving && item != ZombieUse::None)
        return kNoPlayer;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (casualties[id] && (!wave.revive_ticks[id] || wave.reviving == id) &&
            glm::distance(feet, *casualties[id]) <= kReviveRadius)
            return id;
    return kNoPlayer;
}

inline Prompt revive_prompt(std::string_view key, std::string_view name, const SurvivalView& wave,
                            std::uint8_t target, bool relay, bool held, bool moving) {
    const auto seconds = (wave.bleed_ticks[target] + 59) / 60;
    const auto progress = held && !moving && wave.reviving == target
                              ? static_cast<float>(wave.revive_ticks[target]) / kReviveTicks
                              : 0.0f;
    return {std::format("Hold [{}]  Revive {} / Stay still for {}  ({}s left)", key, name,
                        relay ? "1.5s" : "3s", seconds),
            moving, progress};
}

// The server chooses a target again when it consumes the Use command.
// Describe the last confirmed wallet and the predicted magazine, even when
// the player is holding another weapon.
inline Prompt use_prompt(std::string_view key, const MapMarkers& map, const ZombieTarget& target,
                         const ZombieEconomy& economy, std::uint32_t points, const Loadout& loadout,
                         const Arsenal& arsenal, std::uint8_t allowed, bool gamepad = false,
                         std::uint16_t round = 0, bool held = false,
                         std::uint8_t repair_ticks = 0) {
    if (target.kind == ZombieUse::Window && target.index < economy.boards.size()) {
        const auto count = economy.boards[target.index];
        if (count < kWindowBoards)
            return {std::format("Hold [{}]  Repair window / {} of {} boards", key, count,
                                kWindowBoards),
                    false, held ? static_cast<float>(repair_ticks) / kRepairTicks : 0.0f};
    }
    // The controller shares a button with reload, so a purchase starts at
    // the hold threshold. Keyboard and touch Use can be a single tap.
    const auto action = [&](std::string_view verb) {
        return std::format("{}[{}]  {}", gamepad ? "Hold " : "", key, verb);
    };
    const auto priced = [&](std::string_view verb, std::uint32_t price,
                            std::string_view detail = {}) {
        if (points < price)
            return Prompt{
                std::format("{} for {} / Need {} more", action(verb), price, price - points), true};
        if (detail.empty())
            return Prompt{std::format("{} for {}", action(verb), price)};
        return Prompt{std::format("{} for {} / {}", action(verb), price, detail)};
    };
    if (target.kind == ZombieUse::Trap && target.index < map.traps.size() &&
        target.index < economy.traps.size()) {
        const auto& trap = economy.traps[target.index];
        if (!economy.power)
            return {std::format("Arc trap for {} / Power required", kZombieTrapPrice), true};
        if (trap.active_ticks)
            return {
                std::format("Live trap   /   Stay clear for {}s", (trap.active_ticks + 59) / 60),
                true};
        if (trap.cooldown_ticks)
            return {std::format("Cooling   /   Ready in {}s", (trap.cooldown_ticks + 59) / 60),
                    true};
        return priced("Fire arc trap", kZombieTrapPrice, "Hurts everyone");
    }
    if (target.kind == ZombieUse::Beacon && map.beacon && map.exfil) {
        if (economy.exfil_ticks || economy.exfil_complete)
            return {};
        if (round < kZombieExfilRound)
            return {std::format("Escape beacon   /   Unlocks at round {}", kZombieExfilRound),
                    true};
        return priced("Call escape", kZombieBeaconPrice,
                      std::format("Arrives in {}s", kZombieExfilTicks / 60));
    }
    if (target.kind == ZombieUse::Power && map.power && !economy.power)
        return {action("Turn on power for the team")};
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
        return priced(std::format("Buy {}", name), price,
                      effects.at(static_cast<std::size_t>(perk)));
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
        return priced(std::format("Upgrade {}", kWeaponNames[slot]), kZombieBenchPrice,
                      "Includes refill");
    }
    if (target.kind == ZombieUse::Crate && target.index == economy.crate &&
        target.index < map.random_crates.size()) {
        bool any = false;
        for (std::uint8_t slot = 0; slot < kMaxWeapons; ++slot) {
            if (!available(slot))
                continue;
            if (!owns_weapon(loadout.owned, slot))
                return priced("Draw a new gun", kZombieCratePrice);
            any = true;
        }
        if (!any)
            return {"Guns disabled by house rules", true};
        return priced("Refill a random gun", kZombieCratePrice);
    }
    if (target.kind == ZombieUse::Barrier && target.index < map.barriers.size()) {
        const auto price = map.barriers[target.index].price;
        return priced("Open barrier", price);
    }
    if (target.kind == ZombieUse::WallGun && target.index < map.wallguns.size()) {
        const auto& gun = map.wallguns[target.index];
        if (!available(gun.weapon))
            return {"Weapon disabled by house rules", true};
        const auto name = kWeaponNames[gun.weapon];
        const bool ammo = owns_weapon(loadout.owned, gun.weapon);
        if (ammo &&
            loadout.weapons[gun.weapon].ammo >=
                weapon_capacity(arsenal.at(gun.weapon), owns_weapon(loadout.upgrades, gun.weapon)))
            return {std::format("{} / Magazine full", name), true};
        if (ammo)
            return priced(std::format("Refill {} ammo", name), gun.ammo_price);
        return priced(std::format("Add {}", name), gun.price);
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
