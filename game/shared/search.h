#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "game/shared/health.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

struct Interaction {
    bool use = false;
    bool moved = false;
    bool damaged = false;

    bool holding() const { return use && !moved && !damaged; }
};

// When regulation ties (normally 6-6), finish a pair of attacking
// rounds before a lead can decide overtime. First to one is sudden death.
constexpr bool search_finished(std::uint16_t a, std::uint16_t b, bool overtime,
                               std::uint16_t score_limit = 0) {
    const auto goal = score_limit ? score_limit : default_score_limit(MatchMode::Search);
    if (a < goal && b < goal)
        return false;
    return !overtime || goal == 1 || a + b <= 2 * (goal - 1) || ((a + b) % 2 == 0 && a != b);
}

inline void start_round(RoundView& round, std::uint8_t number, std::uint16_t score_limit = 0) {
    round = {};
    round.number = number;
    round.attackers = round_attackers(number, score_limit);
}

inline constexpr float kBombPickupRadius = 1.25f;
inline constexpr float kPlantRadius = 3.0f;
inline constexpr float kDefuseRadius = 2.0f;
inline constexpr int kPlantTicks = 3 * 60;
inline constexpr int kDefuseTicks = 7 * 60;

// Site order breaks ties even when the second site is closer to the player.
inline std::uint8_t plant_site(glm::vec3 feet, const Sites& sites) {
    for (std::uint8_t i = 0; i < sites.size(); ++i) {
        if (glm::distance(feet, sites[i]) <= kPlantRadius)
            return i;
    }
    return kNoPlayer;
}

// Called after damage and movement. Only living players can hold Use. The
// finishing actor survives for the transition tick so the server can pay
// them without a second, separately ordered stream of scoring events.
inline void advance_round(RoundView& round, const Sites& sites, const Contestants& players,
                          const std::array<Interaction, kMaxPlayers>& inputs) {
    if (round.phase == RoundPhase::Result) {
        round.actor = kNoPlayer;
        if (round.ticks > 0) {
            --round.ticks;
        }
        return;
    }

    const Team defenders = other_team(round.attackers);
    std::uint8_t first_attacker = kNoPlayer;
    bool defending = false;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (players[id].alive) {
            if (players[id].team == defenders) {
                defending = true;
            } else if (first_attacker == kNoPlayer) {
                first_attacker = id;
            }
        }
    }

    if (round.phase == RoundPhase::Buy) {
        round.carrier = first_attacker;
        if (first_attacker != kNoPlayer) {
            round.bomb = players[first_attacker].position;
        }
        if (first_attacker != kNoPlayer && defending && --round.ticks == 0) {
            round.phase = RoundPhase::Live;
            round.ticks = 115 * 60;
        }
        return;
    }

    const auto finish = [&](Team winner, RoundReason reason) {
        round.phase = RoundPhase::Result;
        round.reason = reason;
        round.winner = winner;
        round.carrier = kNoPlayer;
        round.progress = 0;
        round.ticks = 3 * 60;
        if (reason != RoundReason::Defused) {
            round.actor = kNoPlayer;
        }
    };
    if (round.phase == RoundPhase::Live && first_attacker == kNoPlayer) {
        finish(defenders, RoundReason::Elimination);
        return;
    }
    // Once planted, eliminating the attackers still leaves a live fuse.
    if (!defending) {
        finish(round.attackers, RoundReason::Elimination);
        return;
    }

    const auto hold = [&](std::uint8_t actor) {
        if (actor == kNoPlayer || actor != round.actor) {
            round.progress = 0;
        }
        round.actor = actor;
        if (actor != kNoPlayer) {
            ++round.progress;
        }
    };
    // A completed interaction on the last playable tick beats the clock.
    if (round.phase == RoundPhase::Live) {
        if (round.carrier != kNoPlayer) {
            const auto& carrier = players[round.carrier];
            round.bomb = carrier.position;
            if (!carrier.alive || carrier.team != round.attackers) {
                round.carrier = kNoPlayer;
            }
        }
        if (round.carrier == kNoPlayer) {
            for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
                const auto& player = players[id];
                if (player.alive && player.team == round.attackers &&
                    glm::distance(player.position, round.bomb) <= kBombPickupRadius) {
                    round.carrier = id;
                    round.bomb = player.position;
                    break;
                }
            }
        }
        std::uint8_t site = kNoPlayer;
        if (round.carrier != kNoPlayer && inputs[round.carrier].holding()) {
            site = plant_site(round.bomb, sites);
        }
        hold(site == kNoPlayer ? kNoPlayer : round.carrier);
        if (round.progress == kPlantTicks) {
            round.phase = RoundPhase::Planted;
            round.ticks = 40 * 60;
            round.site = site;
            round.carrier = kNoPlayer;
            round.progress = 0;
        } else if (--round.ticks == 0) {
            finish(defenders, RoundReason::Timeout);
        }
        return;
    }

    // A teammate arriving mid-defuse cannot take the action away or
    // inherit the existing progress. Ties on the first tick use slot order.
    std::uint8_t defuser = kNoPlayer;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& player = players[id];
        if (player.alive && player.team == defenders && inputs[id].holding() &&
            glm::distance(player.position, round.bomb) <= kDefuseRadius) {
            if (defuser == kNoPlayer || id == round.actor) {
                defuser = id;
            }
        }
    }
    hold(defuser);
    if (round.progress == kDefuseTicks) {
        finish(defenders, RoundReason::Defused);
    } else if (--round.ticks == 0) {
        finish(round.attackers, RoundReason::Detonated);
    }
}

struct Wallet {
    std::uint16_t money = 3000;
    std::uint8_t losses = 0;
    std::uint8_t owned = 1u << kKnifeSlot;     // every new life starts with the knife
    GrenadeKind tactical = GrenadeKind::Frag;  // Frag occupies its own slot, so this means empty.
};

inline void pay(Wallet& wallet, int amount) {
    const int balance = wallet.money + std::clamp(amount, -16000, 16000);
    wallet.money = static_cast<std::uint16_t>(std::clamp(balance, 0, 16000));
}

inline void pay_round(Wallet& wallet, bool won) {
    if (won) {
        wallet.losses = 0;
        pay(wallet, 3000);
    } else {
        wallet.losses = static_cast<std::uint8_t>(std::min(5, wallet.losses + 1));
        pay(wallet, 1400 + 500 * (wallet.losses - 1));
    }
}

constexpr int price(BuyItem item) {
    switch (item) {
        case BuyItem::Rifle:
            return 2200;
        case BuyItem::Smg:
            return 1300;
        case BuyItem::Shotgun:
            return 1500;
        case BuyItem::Sniper:
            return 3600;
        case BuyItem::Pistol:
            return 200;
        case BuyItem::Lmg:
            return 2800;
        case BuyItem::Armor:
            return 650;
        case BuyItem::Grenade:
        case BuyItem::Smoke:
            return 300;
        case BuyItem::Flash:
            return 200;
        case BuyItem::None:
            return 0;
    }
    return 0;
}

// Purchase IDs also cover equipment and do not track slot order. The knife
// comes free with every life and the launcher has no purchase ID.
constexpr std::optional<std::uint8_t> purchase_slot(BuyItem item) {
    switch (item) {
        case BuyItem::Rifle:
            return kRifleSlot;
        case BuyItem::Smg:
            return kSmgSlot;
        case BuyItem::Shotgun:
            return kShotgunSlot;
        case BuyItem::Sniper:
            return kSniperSlot;
        case BuyItem::Pistol:
            return kPistolSlot;
        case BuyItem::Lmg:
            return kLmgSlot;
        default:
            return std::nullopt;
    }
}

constexpr bool allowed_purchase(BuyItem item, const HouseRules& rules) {
    if (const auto slot = purchase_slot(item))
        return owns_weapon(rules.weapons, *slot);
    return item == BuyItem::Armor ||
           (rules.grenades &&
            (item == BuyItem::Grenade || item == BuyItem::Smoke || item == BuyItem::Flash));
}

// The server gates on Buy phase. Payment and inventory changes then succeed
// together so a repeated input never charges twice for the same equipment.
inline bool buy(Wallet& wallet, BuyItem item, Health& health, std::uint8_t& grenades,
                const Arsenal& arsenal) {
    const int cost = price(item);
    if (!health.alive() || cost == 0 || wallet.money < cost) {
        return false;
    }
    if (item == BuyItem::Armor) {
        if (health.armor >= kMaxArmor) {
            return false;
        }
        health.armor = kMaxArmor;
    } else if (item == BuyItem::Grenade) {
        if (grenades != 0) {
            return false;
        }
        grenades = 1;
    } else if (item == BuyItem::Smoke || item == BuyItem::Flash) {
        if (wallet.tactical != GrenadeKind::Frag)
            return false;
        wallet.tactical = item == BuyItem::Smoke ? GrenadeKind::Smoke : GrenadeKind::Flash;
    } else {
        const auto slot = purchase_slot(item);
        if (!slot || *slot >= arsenal.size() || arsenal.at(*slot).melee ||
            arsenal.at(*slot).rocket) {
            return false;
        }
        const auto bit = static_cast<std::uint8_t>(1u << *slot);
        if ((wallet.owned & bit) != 0) {
            return false;
        }
        wallet.owned |= bit;
    }
    pay(wallet, -cost);
    return true;
}

}  // namespace game
