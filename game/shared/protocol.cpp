#include "game/shared/protocol.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "engine/assets/paths.h"
#include "engine/core/sha1.h"
#include "game/shared/bot.h"
#include "game/shared/box_map.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/party.h"
#include "game/shared/series.h"
#include "game/shared/survival.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

namespace game {

namespace {

constexpr float kMaxPitch = 1.5533f;  // ~89 degrees
constexpr float kPi = std::numbers::pi_v<float>;
constexpr std::uint8_t kKnownPlayerFlags =
    kFlagOnGround | kFlagAlive | kFlagCrouching | kFlagTeamB | kFlagSprinting;
// The same pose flags also appear in highlights. Only snapshots carry Light Step.
constexpr std::uint8_t kSnapshotLightStep = 1u << 5;

enum class RoomAction : std::uint8_t { QuickPlay = 0, Join = 1, Create = 2 };
constexpr std::string_view kHexDigits = "0123456789abcdef";

std::optional<RankTier> read_tier(eng::ByteReader& r) {
    const auto value = r.u8();
    if (!value || *value > static_cast<std::uint8_t>(RankTier::Diamond))
        return std::nullopt;
    return static_cast<RankTier>(*value);
}

void write_parts(eng::ByteWriter& w, const Attachments& parts) {
    w.u8(static_cast<std::uint8_t>(parts.optic));
    w.u8(static_cast<std::uint8_t>(parts.muzzle));
    w.u8(static_cast<std::uint8_t>(parts.grip));
    w.u8(static_cast<std::uint8_t>(parts.magazine));
}

std::optional<Attachments> read_parts(eng::ByteReader& r, std::uint8_t slot) {
    const auto optic = r.u8();
    const auto muzzle = r.u8();
    const auto grip = r.u8();
    const auto magazine = r.u8();
    if (!optic || !muzzle || !grip || !magazine || slot >= kMaxWeapons)
        return std::nullopt;
    const Attachments parts{static_cast<Attachment>(*optic), static_cast<Attachment>(*muzzle),
                            static_cast<Attachment>(*grip), static_cast<Attachment>(*magazine)};
    if (!valid_attachments(slot, parts))
        return std::nullopt;
    return parts;
}

// WeaponStatus has no mode and must accept every valid inventory. Survival
// starts with a class and may add purchases, even to a launcher loadout.
bool valid_ownership(std::uint8_t mask, std::optional<MatchMode> mode, const HouseRules& rules) {
    // A private loadout can omit the knife. Every owned slot still has to be allowed.
    if (rules.weapons != 0xff)
        return mask != 0 && (mask & rules.weapons) == mask;
    if (mode == MatchMode::GunGame) {
        return std::has_single_bit(mask);
    }
    if ((!mode || coop_mode(*mode)) && owns_weapon(mask, kKnifeSlot) &&
        (owns_weapon(mask, kRocketSlot) || owns_weapon(mask, kPistolSlot)) &&
        std::any_of(kPrimarySlots.begin(), kPrimarySlots.end(),
                    [mask](auto slot) { return owns_weapon(mask, slot); })) {
        return true;
    }
    return valid_class_mask(mask) || (!mode && std::has_single_bit(mask)) ||
           ((!mode || round_mode(*mode)) && owns_weapon(mask, kKnifeSlot) &&
            !owns_weapon(mask, kRocketSlot));
}

bool valid_zombie_loadout(std::uint8_t perks, std::uint8_t upgrades, std::uint8_t owned) {
    return !(perks & 0xe0u) && std::popcount(perks) <= 4 && !owns_weapon(upgrades, kKnifeSlot) &&
           (upgrades & owned) == upgrades;
}

// A delta can change a team flag while inheriting health or the private
// inventory. Check them together after reconstructing every player row.
bool valid_player_state(const Snapshot& m, std::uint8_t owner, const HouseRules& rules) {
    const auto mode = m.objectives.mode;
    const bool no_classes = mode == MatchMode::GunGame || mode == MatchMode::Oitc;
    bool infected_owner = false;
    for (const auto& player : m.players) {
        const bool infected = mode == MatchMode::Infected && (player.flags & kFlagTeamB);
        const bool hull = mode == MatchMode::Zombies &&
                          has_zombie_perk(m.economy.perks[player.player_id], ZombiePerk::Hull);
        const float maximum =
            (infected ? static_cast<float>(kInfectedHealth) : 100.0f) * rules.health_scale +
            (hull ? kZombieHullBonus : 0.0f);
        if (player.health > std::ceil(maximum) || (player.light_step && (infected || no_classes))) {
            return false;
        }
        if (player.player_id == owner)
            infected_owner = infected;
    }

    if (mode == MatchMode::Zombies && owner < kMaxPlayers &&
        !valid_zombie_loadout(m.economy.perks[owner], m.economy.upgrades[owner], m.owned))
        return false;

    if (party_mode(mode) && (!m.pickup_ticks.empty() || m.streak != 0))
        return false;
    if ((party_mode(mode) || mode == MatchMode::GunGame) &&
        (m.rewards != 0 || (!infected_owner && m.uav_ticks != 0) || !m.strikes.empty() ||
         !m.sentries.empty())) {
        return false;
    }
    if (infected_owner)
        return m.owned == kInfectedWeapons && m.perk == Perk::None &&
               m.uav_ticks <= infection_reveal(0);
    if (mode == MatchMode::Oitc)
        return m.owned == kChamberWeapons && m.perk == Perk::None && m.rockets.empty();
    return valid_ownership(m.owned, mode, rules) &&
           (mode == MatchMode::GunGame || mode == MatchMode::Duel ? m.perk == Perk::None
                                                                  : valid_perk(m.perk));
}

void write_room_settings_body(eng::ByteWriter& w, const RoomSettingsMsg& m) {
    w.str(m.map);
    w.u8(static_cast<std::uint8_t>(m.mode));
    w.u8(m.bots);
    w.u8(m.skill);
    write_house_rules(w, m.rules);
    w.u8(m.spectators ? 1u : 0u);
    w.u8(m.ready_up ? 1u : 0u);
    w.u8(m.best_of);
    w.u8(m.overtime ? 1u : 0u);
    w.u8(m.pauses ? 1u : 0u);
}

std::optional<std::string> read_room_map(eng::ByteReader& r) {
    auto map = r.str(64);
    if (!map || eng::normalize_asset_path(*map) != *map || eng::asset_path_escapes_root(*map) ||
        map->contains(':') || std::any_of(map->begin(), map->end(), [](char c) {
            return static_cast<unsigned char>(c) < 32 || c == 127;
        })) {
        return std::nullopt;
    }
    return map;
}

constexpr bool valid_series_length(std::uint8_t count) {
    return count == 1 || count == 3 || count == 5;
}

bool valid_series_progress(SeriesStage stage, std::uint8_t count, std::uint8_t index,
                           std::uint8_t score_a, std::uint8_t score_b) {
    const int wins = score_a + score_b;
    if (stage == SeriesStage::Off || stage == SeriesStage::Ban || stage == SeriesStage::Pick) {
        return index == 0 && wins == 0 && (stage == SeriesStage::Pick ? count < 5 : count == 0);
    }
    if (!valid_series_length(count) || index >= count) {
        return false;
    }
    // Intermission still names the map that just ended. Draws replay that map.
    const int target = count / 2 + 1;
    const int leader = std::max(score_a, score_b);
    if (stage == SeriesStage::Finished) {
        return leader == target && wins == index + 1;
    }
    return leader < target && (wins == index || wins == index + 1);
}

void write_position(eng::ByteWriter& w, const glm::vec3& position) {
    w.f32(position.x);
    w.f32(position.y);
    w.f32(position.z);
}

std::optional<glm::vec3> read_position(eng::ByteReader& r) {
    const auto x = r.f32();
    const auto y = r.f32();
    const auto z = r.f32();
    if (!x || !y || !z) {
        return std::nullopt;
    }
    return glm::vec3{*x, *y, *z};
}

std::optional<GrenadeKind> read_grenade_kind(eng::ByteReader& r) {
    const auto kind = r.u8();
    if (!kind || *kind > static_cast<std::uint8_t>(GrenadeKind::Flash))
        return std::nullopt;
    return static_cast<GrenadeKind>(*kind);
}

std::optional<Callout> read_callout(eng::ByteReader& r) {
    const auto callout = r.u8();
    if (!callout || *callout > static_cast<std::uint8_t>(Callout::OnMyWay)) {
        return std::nullopt;
    }
    return static_cast<Callout>(*callout);
}

std::optional<MatchMode> read_mode(eng::ByteReader& r) {
    const auto mode = r.u8();
    if (!mode || *mode > static_cast<std::uint8_t>(kLastMatchMode)) {
        return std::nullopt;
    }
    return static_cast<MatchMode>(*mode);
}

bool has_objective_counts(MatchMode mode) {
    return mode == MatchMode::KillConfirmed || mode == MatchMode::Hardpoint || coop_mode(mode);
}

void write_objectives(eng::ByteWriter& w, const ObjectiveState& state) {
    w.u8(static_cast<std::uint8_t>(state.mode));
    if (state.mode == MatchMode::Ctf) {
        for (const FlagState& flag : state.flags) {
            w.u8(static_cast<std::uint8_t>(flag.status));
            w.u8(flag.carrier);
            write_position(w, flag.position);
            w.u16(flag.return_ticks);
        }
    } else if (state.mode == MatchMode::Domination) {
        for (const PointState& point : state.points) {
            write_position(w, point.position);
            w.u8(point.owner);
            w.u8(point.capturing);
            w.u16(point.progress);
            w.u8(point.contested ? 1u : 0u);
        }
    } else if (state.mode == MatchMode::GunGame) {
        for (const auto rung : state.rungs) {
            w.u8(rung);
        }
    } else if (state.mode == MatchMode::KillConfirmed) {
        const auto count = std::min(state.tags.size(), kMaxTags);
        w.u8(static_cast<std::uint8_t>(count));
        for (std::size_t i = 0; i < count; ++i) {
            const auto& tag = state.tags[i];
            w.u8(static_cast<std::uint8_t>(tag.team));
            write_position(w, tag.position);
            w.u16(tag.ticks);
        }
    } else if (state.mode == MatchMode::Hardpoint) {
        w.u8(state.hill_index);
        write_position(w, state.hill.position);
        w.u8(state.hill.owner);
        w.u8(state.hill.contested ? 1u : 0u);
        w.u16(state.hill_ticks);
        if (state.hill_ticks <= kHillWarningTicks) {
            write_position(w, state.next_hill);
        }
    }
    if (has_objective_counts(state.mode)) {
        for (const auto score : state.objective_counts) {
            w.u16(score);
        }
    }
}

bool read_objectives(eng::ByteReader& r, ObjectiveState& state) {
    const auto mode = read_mode(r);
    if (!mode) {
        return false;
    }
    state.mode = *mode;
    if (*mode == MatchMode::Ctf) {
        for (FlagState& flag : state.flags) {
            const auto status = r.u8();
            const auto carrier = r.u8();
            const auto position = read_position(r);
            const auto ticks = r.u16();
            if (!status || *status > static_cast<std::uint8_t>(FlagStatus::Dropped) || !carrier ||
                !position || !ticks || *ticks > kFlagReturnTicks) {
                return false;
            }
            const auto value = static_cast<FlagStatus>(*status);
            if ((value == FlagStatus::Carried ? *carrier >= kMaxPlayers : *carrier != kNoPlayer) ||
                (value == FlagStatus::Dropped) != (*ticks > 0)) {
                return false;
            }
            flag = {value, *carrier, *position, *ticks};
        }
    } else if (*mode == MatchMode::Domination) {
        for (PointState& point : state.points) {
            const auto position = read_position(r);
            const auto owner = r.u8();
            const auto capturing = r.u8();
            const auto progress = r.u16();
            const auto contested = r.u8();
            if (!position || !owner || (*owner > 1 && *owner != kNoPlayer) || !capturing ||
                (*capturing > 1 && *capturing != kNoPlayer) || !progress ||
                *progress > kPointCaptureTicks || !contested || *contested > 1) {
                return false;
            }
            point = {*position, *owner, *capturing, *progress, *contested == 1};
        }
    } else if (*mode == MatchMode::GunGame) {
        for (auto& rung : state.rungs) {
            const auto value = r.u8();
            if (!value || *value >= kMaxWeapons) {
                return false;
            }
            rung = *value;
        }
    } else if (*mode == MatchMode::KillConfirmed) {
        const auto count = r.u8();
        if (!count || *count > kMaxTags) {
            return false;
        }
        state.tags.reserve(*count);
        for (std::uint8_t i = 0; i < *count; ++i) {
            const auto team = r.u8();
            const auto position = read_position(r);
            const auto ticks = r.u16();
            if (!team || *team > 1 || !position || !ticks || *ticks == 0 ||
                *ticks > kTagLifetimeTicks) {
                return false;
            }
            state.tags.push_back({static_cast<Team>(*team), *position, *ticks});
        }
    } else if (*mode == MatchMode::Hardpoint) {
        const auto index = r.u8();
        const auto position = read_position(r);
        const auto owner = r.u8();
        const auto contested = r.u8();
        const auto ticks = r.u16();
        if (!index || *index >= kMaxHills || !position || !owner ||
            (*owner > 1 && *owner != kNoPlayer) || !contested || *contested > 1 ||
            (*contested && *owner != kNoPlayer) || !ticks || *ticks == 0 || *ticks > kHillTicks) {
            return false;
        }
        state.hill_index = *index;
        state.hill.position = *position;
        state.hill.owner = *owner;
        state.hill.contested = *contested == 1;
        state.hill_ticks = *ticks;
        if (*ticks <= kHillWarningTicks) {
            const auto next = read_position(r);
            if (!next) {
                return false;
            }
            state.next_hill = *next;
        }
    }
    if (has_objective_counts(*mode)) {
        for (auto& score : state.objective_counts) {
            const auto value = r.u16();
            if (!value) {
                return false;
            }
            score = *value;
        }
    }
    return true;
}

// Each player may have one active strike and one active sentry. Both lists
// carry the same pose and lifetime. Only sentries have health.
template <typename View>
void write_deployments(eng::ByteWriter& w, const std::vector<View>& views) {
    const auto count = std::min<std::size_t>(views.size(), kMaxPlayers);
    w.u8(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& view = views[i];
        w.u8(view.owner);
        write_position(w, view.position);
        w.f32(view.yaw);
        w.u16(view.ticks);
        if constexpr (std::is_same_v<View, SentryView>) {
            w.u8(view.health);
        }
    }
}

template <typename View>
bool read_deployments(eng::ByteReader& r, std::vector<View>& views) {
    constexpr bool is_sentry = std::is_same_v<View, SentryView>;
    constexpr std::uint16_t max_ticks = is_sentry ? 1800 : 120;
    const auto count = r.u8();
    if (!count || *count > kMaxPlayers) {
        return false;
    }
    std::array<bool, kMaxPlayers> seen{};
    views.reserve(*count);
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto owner = r.u8();
        const auto position = read_position(r);
        const auto yaw = r.f32();
        const auto ticks = r.u16();
        if (!owner || *owner >= kMaxPlayers || seen[*owner] || !position || !yaw ||
            std::abs(*yaw) > 3.15f || !ticks || *ticks == 0 || *ticks > max_ticks) {
            return false;
        }
        seen[*owner] = true;
        View view{*owner, *position, *yaw, *ticks};
        if constexpr (is_sentry) {
            const auto health = r.u8();
            if (!health || *health == 0 || *health > 100) {
                return false;
            }
            view.health = *health;
        }
        views.push_back(view);
    }
    return true;
}

bool valid_player_or_none(std::uint8_t id) {
    return id < kMaxPlayers || id == kNoPlayer;
}

bool valid_killer(std::uint8_t killer, std::uint8_t source) {
    return valid_player_or_none(killer) &&
           source <= static_cast<std::uint8_t>(KillSource::Zombie) &&
           (source != static_cast<std::uint8_t>(KillSource::Zombie) || killer == kNoPlayer);
}

bool valid_rocket_velocity(glm::vec3 velocity) {
    // Allow for rounding when recovering a launch velocity from two points.
    return std::abs(glm::length(velocity) - kRocketSpeed) <= 0.01f;
}

bool read_rockets(eng::ByteReader& r, std::vector<RocketView>& rockets) {
    const auto count = r.u8();
    if (!count || *count > kMaxRockets) {
        return false;
    }
    rockets.reserve(*count);
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto shooter = r.u8();
        const auto sequence = r.u32();
        const auto position = read_position(r);
        const auto velocity = read_position(r);
        if (!shooter || *shooter >= kMaxPlayers || !sequence || !position || !velocity ||
            !valid_rocket_velocity(*velocity)) {
            return false;
        }
        for (const auto& previous : rockets) {
            if (previous.shooter == *shooter && previous.input_sequence == *sequence) {
                return false;
            }
        }
        rockets.push_back({*shooter, *sequence, *position, *velocity});
    }
    return true;
}

void write_round(eng::ByteWriter& w, const Snapshot& m) {
    const auto& round = m.round;
    w.u8(static_cast<std::uint8_t>(round.phase));
    w.u8(static_cast<std::uint8_t>(round.reason));
    w.u8(static_cast<std::uint8_t>(round.attackers));
    w.u8(static_cast<std::uint8_t>(round.winner));
    w.u8(round.number);
    w.u16(round.ticks);
    w.u8(round.carrier);
    write_position(w, round.bomb);
    w.u8(round.site);
    w.u8(round.actor);
    w.u16(round.progress);
    w.u16(m.money);
}

bool read_round(eng::ByteReader& r, Snapshot& m, const HouseRules& rules) {
    constexpr std::array<std::uint16_t, 4> max_ticks{600, 6900, 2400, 180};
    const auto phase = r.u8();
    const auto reason = r.u8();
    const auto attackers = r.u8();
    const auto winner = r.u8();
    const auto number = r.u8();
    const auto ticks = r.u16();
    // Only a duel can end a round level.
    const auto last_reason =
        m.objectives.mode == MatchMode::Duel ? RoundReason::Draw : RoundReason::Defused;
    if (!phase || *phase >= max_ticks.size() || !reason ||
        *reason > static_cast<std::uint8_t>(last_reason) || !attackers || !winner || *winner > 1 ||
        !number || *number == 0 ||
        *attackers != static_cast<std::uint8_t>(round_attackers(
                          *number, m.objectives.mode == MatchMode::Search ? rules.score_limit
                                                                          : std::uint16_t{0})) ||
        !ticks || *ticks > max_ticks[*phase]) {
        return false;
    }
    const auto carrier = r.u8();
    const auto bomb = read_position(r);
    const auto site = r.u8();
    const auto actor = r.u8();
    const auto progress = r.u16();
    const auto money = r.u16();
    if (!carrier || !valid_player_or_none(*carrier) || !bomb || !site ||
        (*site > 1 && *site != kNoPlayer) || !actor || !valid_player_or_none(*actor) || !progress ||
        *progress > 420 || !money || *money > 16000) {
        return false;
    }
    m.round = {static_cast<RoundPhase>(*phase),
               static_cast<RoundReason>(*reason),
               static_cast<Team>(*attackers),
               static_cast<Team>(*winner),
               *number,
               *ticks,
               *carrier,
               *bomb,
               *site,
               *actor,
               *progress};
    m.money = *money;
    return true;
}

// M87. Index by slot, never by row order: two consecutive visibility masks
// can refer to entirely different sets of players.
static_assert(kMaxPlayers <= 16);
constexpr std::uint16_t bit(std::size_t index) {
    return static_cast<std::uint16_t>(1u << index);
}

void write_survival(eng::ByteWriter& w, const Snapshot& m) {
    const auto& view = m.survival;
    w.u16(view.wave);
    w.u16(view.remaining);
    w.u16(view.break_ticks);
    w.u16(view.down_mask);
    w.u16(view.boss_mask);
    for (std::size_t id = 0; id < kMaxPlayers; ++id) {
        if (view.down_mask & bit(id)) {
            w.u16(view.bleed_ticks[id]);
            w.u16(view.revive_ticks[id]);
        }
    }
    w.u16(m.money);
    w.u8(view.reviving);
    if (m.objectives.mode == MatchMode::Zombies) {
        w.u8(view.repair_window);
        w.u8(view.repair_ticks);
    }
}

bool read_survival(eng::ByteReader& r, Snapshot& m) {
    const auto wave = r.u16();
    const auto remaining = r.u16();
    const auto pause = r.u16();
    const auto down = r.u16();
    const auto boss = r.u16();
    if (!wave || !remaining || !pause || !down || !boss || (*down & *boss))
        return false;
    if (m.objectives.mode == MatchMode::Zombies) {
        // Zombies are not players, so no player slot is ever a boss. A
        // measurement crowd (--zombie-crowd) can outnumber an early round.
        const auto most =
            std::max<std::uint32_t>(zombie_round_total(*wave, kMaxZombiePlayers), kMaxZombieCrowd);
        if (*wave > kMaxZombieRound || *remaining > most || *pause > kZombieBreakTicks ||
            *boss != 0)
            return false;
    } else if (*wave > kMaxSurvivalWave || *remaining > survival_wave_size(*wave) ||
               *pause > kSurvivalBreakTicks ||
               (*boss && (!std::has_single_bit(*boss) || *wave % 5 != 0 || *remaining == 0))) {
        return false;
    }
    // Replace the entire section so a revive clears both inherited timers.
    auto& view = m.survival;
    view = {*wave, *remaining, *pause, *down, *boss};
    for (std::size_t id = 0; id < kMaxPlayers; ++id) {
        if (view.down_mask & bit(id)) {
            const auto bleed = r.u16();
            const auto revive = r.u16();
            if (!bleed || *bleed == 0 || *bleed > kBleedTicks || !revive || *revive > kReviveTicks)
                return false;
            view.bleed_ticks[id] = *bleed;
            view.revive_ticks[id] = *revive;
        }
    }
    const auto money = r.u16();
    if (!money || *money > 16000)
        return false;
    m.money = *money;
    const auto reviving = r.u8();
    if (!reviving || !valid_player_or_none(*reviving) ||
        (*reviving != kNoPlayer && !view.revive_ticks[*reviving]))
        return false;
    view.reviving = *reviving;
    if (m.objectives.mode == MatchMode::Zombies) {
        const auto window = r.u8();
        const auto ticks = r.u8();
        if (!window || !ticks || *ticks >= kRepairTicks ||
            (*ticks == 0 ? *window != kNoRepairWindow : *window >= m.economy.boards.size()) ||
            (*ticks && view.reviving != kNoPlayer))
            return false;
        view.repair_window = *window;
        view.repair_ticks = *ticks;
    }
    return true;
}

// A delta can hide a player or change a team's slot without updating the
// wave section. Validate inherited masks against today's visible roster too.
// Zombies has no enemy players at all.
bool valid_survival_masks(const Snapshot& m, std::uint16_t present, std::uint8_t owner) {
    // The actor or board count can change without a new wave section.
    const auto& view = m.survival;
    if (view.repair_ticks && (view.repair_window >= m.economy.boards.size() ||
                              m.economy.boards[view.repair_window] >= kWindowBoards))
        return false;
    bool can_hold = false;
    std::uint16_t enemies = 0;
    for (const auto& player : m.players) {
        if (player.flags & kFlagTeamB)
            enemies |= bit(player.player_id);
        else if (player.player_id == owner && (player.flags & kFlagAlive))
            can_hold = !(view.down_mask & bit(owner));
    }
    if (!can_hold && (view.reviving != kNoPlayer || view.repair_ticks))
        return false;
    if (m.objectives.mode == MatchMode::Zombies &&
        (enemies || m.players.size() > kMaxZombiePlayers))
        return false;
    return !(m.survival.down_mask & (~present | enemies)) && !(m.survival.boss_mask & ~enemies);
}

// M126. Zombies ascend by serial. A delta row moves a zombie the baseline
// already had by at most 127 units on each axis; anything else is sent whole.
constexpr std::uint8_t kZombieFlash = 1u << 6;
constexpr std::uint8_t kZombieDelta = 1u << 7;

const ZombieView* find_zombie(std::span<const ZombieView> zombies, std::uint16_t serial) {
    const auto it = std::lower_bound(
        zombies.begin(), zombies.end(), serial,
        [](const ZombieView& zombie, std::uint16_t value) { return zombie.serial < value; });
    return it != zombies.end() && it->serial == serial ? &*it : nullptr;
}

void write_zombies(eng::ByteWriter& w, std::span<const ZombieView> zombies,
                   std::span<const ZombieView> baseline) {
    const auto count = std::min(zombies.size(), kMaxZombieViews);
    w.u8(static_cast<std::uint8_t>(count));
    for (const auto& zombie : zombies.first(count)) {
        const auto* old = find_zombie(baseline, zombie.serial);
        std::array<int, 3> step{};
        bool delta = old != nullptr;
        for (std::size_t axis = 0; old && axis < 3; ++axis) {
            step[axis] = zombie.position[axis] - old->position[axis];
            delta = delta && step[axis] >= -127 && step[axis] <= 127;
        }
        w.u8(static_cast<std::uint8_t>(
            static_cast<unsigned>(zombie.state) | (static_cast<unsigned>(zombie.kind) << 3) |
            (zombie.flash ? kZombieFlash : 0u) | (delta ? kZombieDelta : 0u)));
        w.u16(zombie.serial);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (delta)
                w.u8(static_cast<std::uint8_t>(static_cast<std::int8_t>(step[axis])));
            else
                w.u16(static_cast<std::uint16_t>(zombie.position[axis]));
        }
        w.u8(zombie.yaw);
    }
}

bool read_zombies(eng::ByteReader& r, std::vector<ZombieView>& zombies,
                  std::span<const ZombieView> baseline) {
    const auto count = r.u8();
    if (!count || *count > kMaxZombieViews)
        return false;
    zombies.clear();
    zombies.reserve(*count);
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto head = r.u8();
        const auto serial = r.u16();
        if (!head || !serial || !*serial ||
            (*head & 7u) > static_cast<unsigned>(kLastZombieState) ||
            ((*head >> 3) & 7u) > static_cast<unsigned>(kLastZombieKind) ||
            (!zombies.empty() && *serial <= zombies.back().serial)) {
            return false;
        }
        ZombieView zombie;
        zombie.serial = *serial;
        zombie.state = static_cast<ZombieState>(*head & 7u);
        zombie.kind = static_cast<ZombieKind>((*head >> 3) & 7u);
        zombie.flash = (*head & kZombieFlash) != 0;
        const auto* old = (*head & kZombieDelta) ? find_zombie(baseline, *serial) : nullptr;
        if ((*head & kZombieDelta) && !old)
            return false;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (old) {
                const auto step = r.u8();
                if (!step || *step == 128)
                    return false;
                const int moved = old->position[axis] + static_cast<std::int8_t>(*step);
                if (moved < std::numeric_limits<std::int16_t>::min() ||
                    moved > std::numeric_limits<std::int16_t>::max())
                    return false;
                zombie.position[axis] = static_cast<std::int16_t>(moved);
            } else {
                const auto word = r.u16();
                if (!word)
                    return false;
                zombie.position[axis] = static_cast<std::int16_t>(*word);
            }
        }
        const auto yaw = r.u8();
        if (!yaw)
            return false;
        zombie.yaw = *yaw;
        zombies.push_back(zombie);
    }
    return true;
}

// The hazard section is independent of the horde. A stationary spitter
// need not be resent just because the projectile moved.
void write_hazards(eng::ByteWriter& w, const Snapshot& frame) {
    const auto& boss = frame.boss;
    const auto count = std::min(frame.acid.size(), kMaxAcid);
    w.u8(static_cast<std::uint8_t>(count | (boss.serial ? 0x80u : 0u)));
    if (boss.serial) {
        w.u16(boss.serial);
        w.u16(boss.health);
        w.u8(static_cast<std::uint8_t>(boss.action));
        w.u8(boss.ticks);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& acid = frame.acid[i];
        for (int axis = 0; axis < 3; ++axis) {
            const float units = acid.position[axis] * kZombieUnitsPerMetre;
            w.u16(static_cast<std::uint16_t>(std::lround(std::clamp(units, -32768.0f, 32767.0f))));
        }
        w.u16(static_cast<std::uint16_t>(acid.ticks | (acid.landed ? 0x8000u : 0u)));
    }
}

bool read_hazards(eng::ByteReader& r, Snapshot& frame) {
    const auto head = r.u8();
    if (!head || (*head & 0x7fu) > kMaxAcid)
        return false;
    frame.boss = {};
    if (*head & 0x80u) {
        const auto serial = r.u16();
        const auto health = r.u16();
        const auto action = r.u8();
        const auto ticks = r.u8();
        if (!serial || !*serial || !health || !*health || *health > 1000 || !action ||
            *action > static_cast<unsigned>(BossAction::Open) || !ticks ||
            ((*action == 0) != (*ticks == 0)))
            return false;
        frame.boss = {*serial, *health, static_cast<BossAction>(*action), *ticks};
    }
    frame.acid.clear();
    for (unsigned i = 0; i < (*head & 0x7fu); ++i) {
        AcidView acid;
        for (int axis = 0; axis < 3; ++axis) {
            const auto word = r.u16();
            if (!word)
                return false;
            acid.position[axis] =
                static_cast<float>(static_cast<std::int16_t>(*word)) / kZombieUnitsPerMetre;
        }
        const auto time = r.u16();
        if (!time)
            return false;
        acid.landed = (*time & 0x8000u) != 0;
        acid.ticks = static_cast<std::uint16_t>(*time & 0x7fffu);
        if (!acid.ticks || acid.ticks > (acid.landed ? kAcidTicks : 120u))
            return false;
        frame.acid.push_back(acid);
    }
    return true;
}

// Validate the merged state, including when only one section was replaced.
bool valid_boss(const Snapshot& frame) {
    std::uint16_t active = 0;
    for (const auto& row : frame.zombies) {
        if (row.state == ZombieState::Charging && row.kind != ZombieKind::Boss)
            return false;
        if (row.kind == ZombieKind::Boss && row.state != ZombieState::Dying) {
            if (active)
                return false;
            const auto action = frame.boss.action;
            const auto ticks = frame.boss.ticks;
            if (row.state == ZombieState::Charging) {
                if (action != BossAction::Charge || ticks > kBossChargeTicks)
                    return false;
            } else if (row.state == ZombieState::WindUp) {
                if (!((action == BossAction::Charge && ticks <= kBossChargeWindUpTicks) ||
                      (action == BossAction::Slam && ticks <= kBossSlamWindUpTicks)))
                    return false;
            } else if (row.state == ZombieState::Recover) {
                if (action != BossAction::Open || ticks > kBossOpenTicks)
                    return false;
            } else if (action != BossAction::None) {
                return false;
            }
            active = row.serial;
        }
    }
    return active == frame.boss.serial;
}

using PlayerIndex = std::array<const SnapshotPlayer*, kMaxPlayers>;

bool index_players(const Snapshot& snapshot, PlayerIndex& index) {
    for (const auto& p : snapshot.players) {
        if (p.player_id >= kMaxPlayers || index[p.player_id]) {
            return false;
        }
        index[p.player_id] = &p;
    }
    return true;
}

// The first eight changes are independent scalar components. The remaining
// bits describe small groups that tend to change together.
constexpr std::uint16_t kPoseFlags = bit(8);
constexpr std::uint16_t kMovement = bit(9);
constexpr std::uint16_t kHealth = bit(10);
constexpr std::uint16_t kArmor = bit(11);
constexpr std::uint16_t kHeldWeapon = bit(12);
constexpr std::uint16_t kAllPlayerFields =
    0xffu | kPoseFlags | kMovement | kHealth | kArmor | kHeldWeapon;

using Pose = std::array<float, 8>;
Pose pose_values(const SnapshotPlayer& p) {
    return {p.position.x, p.position.y, p.position.z, p.velocity.x,
            p.velocity.y, p.velocity.z, p.yaw,        p.pitch};
}

// Map each symmetric range to [-32767, 32767]. Bot yaw can span many turns.
enum class Angle { Yaw, Pitch };
constexpr std::uint16_t kInvalidAngle = 0x8000u;

std::uint16_t angle_word(float value, Angle axis) {
    if (!std::isfinite(value) || (axis == Angle::Pitch && std::abs(value) > kPi / 2.0f)) {
        return kInvalidAngle;
    }
    const float unit =
        axis == Angle::Yaw ? std::remainder(value, 2.0f * kPi) / kPi : value / (kPi / 2.0f);
    return static_cast<std::uint16_t>(std::lround(unit * 32767.0f));
}

std::optional<float> read_angle(eng::ByteReader& r, Angle axis) {
    const auto word = r.u16();
    if (!word || *word == kInvalidAngle) {
        return std::nullopt;
    }
    const float unit = static_cast<float>(std::bit_cast<std::int16_t>(*word)) / 32767.0f;
    return unit * (axis == Angle::Yaw ? kPi : kPi / 2.0f);
}

// Compare the actual wire words. In particular the server can keep raw
// snapshots, even though the client keeps only reconstructed ones. A long
// series of sub-step moves can never accumulate error.
using PoseWords = std::array<std::uint32_t, 8>;
bool encode_pose(const SnapshotPlayer& p, bool exact, PoseWords& words) {
    const Pose pose = pose_values(p);
    for (std::size_t i = 0; i < pose.size(); ++i) {
        const float value = pose[i];
        if (!std::isfinite(value) || (i == 7 && std::abs(value) > kPi / 2.0f)) {
            return false;
        }
        if (exact) {
            words[i] = std::bit_cast<std::uint32_t>(value);
        } else if (i < 6) {
            // Signed Q8.8 for metres and metres/second.
            const float bounded = std::clamp(value, -128.0f, 32767.0f / 256.0f);
            words[i] = static_cast<std::uint16_t>(std::lround(bounded * 256.0f));
        } else {
            words[i] = angle_word(value, i == 6 ? Angle::Yaw : Angle::Pitch);
        }
    }
    return true;
}

struct PlayerDelta {
    PoseWords words{};
    std::uint16_t fields = 0;
};

bool compare_player(PlayerDelta& delta, const SnapshotPlayer& p, const SnapshotPlayer* old,
                    bool exact) {
    if (!encode_pose(p, exact, delta.words)) {
        return false;
    }
    if (!old) {
        delta.fields = kAllPlayerFields;
        return true;
    }
    PoseWords previous{};
    if (!encode_pose(*old, exact, previous)) {
        return false;
    }
    for (std::size_t i = 0; i < previous.size(); ++i) {
        if (delta.words[i] != previous[i]) {
            delta.fields |= bit(i);
        }
    }
    if (p.flags != old->flags || p.light_step != old->light_step) {
        delta.fields |= kPoseFlags;
    }
    const auto& a = p.tech;
    const auto& b = old->tech;
    if (a.slide_ticks != b.slide_ticks || a.slide_cooldown != b.slide_cooldown ||
        a.mantle_ticks != b.mantle_ticks || a.jump_held != b.jump_held ||
        a.teleport_cooldown != b.teleport_cooldown ||
        (a.mantle_ticks && a.mantle_target != b.mantle_target)) {
        delta.fields |= kMovement;
    }
    if (p.health != old->health) {
        delta.fields |= kHealth;
    }
    if (p.armor != old->armor) {
        delta.fields |= kArmor;
    }
    if (p.slot != old->slot || p.parts != old->parts)
        delta.fields |= kHeldWeapon;
    return true;
}

void write_player(eng::ByteWriter& w, const SnapshotPlayer& p, const PlayerDelta& delta,
                  bool exact) {
    for (std::size_t i = 0; i < delta.words.size(); ++i) {
        if (delta.fields & bit(i)) {
            if (exact) {
                w.u32(delta.words[i]);
            } else {
                w.u16(static_cast<std::uint16_t>(delta.words[i]));
            }
        }
    }
    if (delta.fields & kPoseFlags) {
        w.u8(static_cast<std::uint8_t>(p.flags | (p.light_step ? kSnapshotLightStep : 0u)));
    }
    if (delta.fields & kMovement) {
        w.u8(p.tech.slide_ticks);
        w.u8(p.tech.slide_cooldown);
        w.u8(p.tech.mantle_ticks);
        // The jump edge uses bit 0. Keep the cooldown in bits 1–5 so
        // neither full frames nor movement deltas need another byte.
        static_assert(kTeleportCooldownTicks < 32);
        const auto packed = 2u * p.tech.teleport_cooldown + (p.tech.jump_held ? 1u : 0u);
        w.u8(static_cast<std::uint8_t>(std::min(packed, 255u)));
        if (p.tech.mantle_ticks > 0) {
            write_position(w, p.tech.mantle_target);
        }
    }
    if (delta.fields & kHealth) {
        w.u8(p.health);
    }
    if (delta.fields & kArmor) {
        w.u8(p.armor);
    }
    if (delta.fields & kHeldWeapon) {
        w.u8(p.slot);
        write_parts(w, p.parts);
    }
}

bool read_player(eng::ByteReader& r, SnapshotPlayer& p, std::uint16_t fields, bool exact) {
    Pose pose = pose_values(p);
    for (std::size_t i = 0; i < pose.size(); ++i) {
        if (!(fields & bit(i))) {
            continue;
        }
        if (exact) {
            const auto value = r.f32();
            if (!value || (i == 7 && std::abs(*value) > kPi / 2.0f)) {
                return false;
            }
            pose[i] = *value;
        } else if (i < 6) {
            const auto word = r.u16();
            if (!word) {
                return false;
            }
            pose[i] = static_cast<float>(std::bit_cast<std::int16_t>(*word)) / 256.0f;
        } else {
            const auto angle = read_angle(r, i == 6 ? Angle::Yaw : Angle::Pitch);
            if (!angle) {
                return false;
            }
            pose[i] = *angle;
        }
    }
    p.position = {pose[0], pose[1], pose[2]};
    p.velocity = {pose[3], pose[4], pose[5]};
    p.yaw = pose[6];
    p.pitch = pose[7];
    if (fields & kPoseFlags) {
        const auto flags = r.u8();
        if (!flags || (*flags & ~(kKnownPlayerFlags | kSnapshotLightStep)) != 0) {
            return false;
        }
        p.flags = *flags & kKnownPlayerFlags;
        p.light_step = (*flags & kSnapshotLightStep) != 0;
    }
    if (fields & kMovement) {
        const auto slide = r.u8();
        const auto cooldown = r.u8();
        const auto mantle = r.u8();
        const auto packed = r.u8();
        if (!slide || *slide > kSlideTicks || !cooldown || *cooldown > kSlideCooldownTicks ||
            !mantle || *mantle > kMantleTicks || !packed ||
            (*packed >> 1) > kTeleportCooldownTicks) {
            return false;
        }
        p.tech = {*slide, *cooldown, *mantle, (*packed & 1u) != 0};
        p.tech.teleport_cooldown = static_cast<std::uint8_t>(*packed >> 1);
        if (*mantle > 0) {
            const auto target = read_position(r);
            if (!target) {
                return false;
            }
            p.tech.mantle_target = *target;
        }
    }
    if (fields & kHealth) {
        const auto health = r.u8();
        if (!health) {
            return false;
        }
        p.health = *health;
    }
    if (fields & kArmor) {
        const auto armor = r.u8();
        if (!armor || *armor > 100) {
            return false;
        }
        p.armor = *armor;
    }
    if (fields & kHeldWeapon) {
        const auto slot = r.u8();
        if (!slot)
            return false;
        const auto parts = read_parts(r, *slot);
        if (!parts)
            return false;
        p.slot = *slot;
        p.parts = *parts;
    }
    return true;
}

// Most sections are present in every full frame. The round section belongs
// to the round and co-op modes, and the zombie section to Zombies alone.
// Deltas replace entire sections so empty lists clear old data.
constexpr std::uint16_t kObjectives = 1u << 0;
constexpr std::uint16_t kPickups = 1u << 1;
constexpr std::uint16_t kInventory = 1u << 2;
constexpr std::uint16_t kStrikes = 1u << 3;
constexpr std::uint16_t kSentries = 1u << 4;
constexpr std::uint16_t kRockets = 1u << 5;
constexpr std::uint16_t kRound = 1u << 6;
constexpr std::uint16_t kBroken = 1u << 7;
constexpr std::uint16_t kZombies = 1u << 8;
constexpr std::uint16_t kEconomy = 1u << 9;
constexpr std::uint16_t kHazards = 1u << 10;
constexpr std::uint16_t kOpenDoors = 1u << 11;
constexpr std::uint16_t kAllSections = kObjectives | kPickups | kInventory | kStrikes | kSentries |
                                       kRockets | kRound | kBroken | kZombies | kEconomy |
                                       kHazards | kOpenDoors;

constexpr bool has_round_section(MatchMode mode) {
    return round_mode(mode) || coop_mode(mode);
}

std::uint16_t changed_sections(const Snapshot& m, const Snapshot& old) {
    std::uint16_t mask = 0;
    if (m.broken != old.broken)
        mask |= kBroken;
    if (m.open_doors != old.open_doors)
        mask |= kOpenDoors;
    if (m.objectives != old.objectives) {
        mask |= kObjectives;
    }
    if (m.pickup_ticks != old.pickup_ticks) {
        mask |= kPickups;
    }
    if (m.streak != old.streak || m.rewards != old.rewards || m.uav_ticks != old.uav_ticks ||
        m.owned != old.owned || m.perk != old.perk || m.active_class != old.active_class) {
        mask |= kInventory;
    }
    if (m.strikes != old.strikes) {
        mask |= kStrikes;
    }
    if (m.sentries != old.sentries) {
        mask |= kSentries;
    }
    if (m.rockets != old.rockets) {
        mask |= kRockets;
    }
    if ((round_mode(m.objectives.mode) && (m.round != old.round || m.money != old.money)) ||
        (coop_mode(m.objectives.mode) && (m.survival != old.survival || m.money != old.money))) {
        mask |= kRound;
    }
    if (m.objectives.mode == MatchMode::Zombies && m.zombies != old.zombies)
        mask |= kZombies;
    if (m.objectives.mode == MatchMode::Zombies && m.economy != old.economy)
        mask |= kEconomy;
    if (m.objectives.mode == MatchMode::Zombies && (m.boss != old.boss || m.acid != old.acid))
        mask |= kHazards;
    return mask;
}

void write_command_body(eng::ByteWriter& w, const InputCommand& c) {
    w.f32(c.yaw);
    w.f32(c.pitch);
    w.u16(c.buttons);
    w.u8(c.weapon_slot);
    w.u8(static_cast<std::uint8_t>(c.purchase));
}

// Reads one command body; validates and normalizes angles.
std::optional<InputCommand> read_command_body(eng::ByteReader& r) {
    InputCommand c;
    const auto yaw = r.f32();
    const auto pitch = r.f32();
    const auto buttons = r.u16();
    const auto weapon_slot = r.u8();
    const auto purchase = r.u8();
    if (!yaw || !pitch || !buttons || *buttons > kButtonMask || !weapon_slot || !purchase ||
        *purchase > static_cast<std::uint8_t>(BuyItem::Lmg)) {
        return std::nullopt;
    }
    if (*yaw < -8.0f || *yaw > 8.0f || *pitch < -kMaxPitch - 0.01f || *pitch > kMaxPitch + 0.01f) {
        return std::nullopt;  // outside any legitimate range
    }
    if (*weapon_slot >= kMaxWeapons) {
        return std::nullopt;  // slot is an index into a fixed-size arsenal
    }
    c.yaw = std::remainder(*yaw, 2.0f * kPi);
    c.pitch = std::clamp(*pitch, -kMaxPitch, kMaxPitch);
    c.buttons = *buttons;
    c.weapon_slot = *weapon_slot;
    c.purchase = static_cast<BuyItem>(*purchase);
    return c;
}

}  // namespace

void write_class(eng::ByteWriter& w, const PlayerClass& choice) {
    w.u8(choice.primary);
    w.u8(choice.secondary);
    w.u8(static_cast<std::uint8_t>(choice.tactical));
    w.u8(static_cast<std::uint8_t>(choice.perk));
    write_parts(w, choice.primary_parts);
    write_parts(w, choice.secondary_parts);
}

std::optional<PlayerClass> read_class(eng::ByteReader& r) {
    const auto primary = r.u8();
    const auto secondary = r.u8();
    const auto tactical = r.u8();
    const auto perk = r.u8();
    if (!primary || !secondary || !tactical || !perk)
        return std::nullopt;
    const auto main_parts = read_parts(r, *primary);
    const auto side_parts = read_parts(r, *secondary);
    if (!main_parts || !side_parts)
        return std::nullopt;
    const PlayerClass choice{
        *primary,    *secondary, static_cast<GrenadeKind>(*tactical), static_cast<Perk>(*perk),
        *main_parts, *side_parts};
    if (!valid_class(choice))
        return std::nullopt;
    return choice;
}

bool valid_room_code(std::string_view code) {
    return code.size() == kRoomCodeLength &&
           code.find_first_not_of(kRoomAlphabet) == std::string_view::npos;
}

bool valid_profile_secret(std::string_view secret) {
    return secret.size() == kProfileSecretLength &&
           secret.find_first_not_of(kHexDigits) == std::string_view::npos;
}

// --- encode -----------------------------------------------------------------

void write(eng::ByteWriter& w, const ClientHello& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ClientHello));
    w.u16(kProtocolVersion);
    w.str(m.name);
    const auto action = m.create_private
                            ? RoomAction::Create
                            : (m.room.empty() ? RoomAction::QuickPlay : RoomAction::Join);
    w.u8(static_cast<std::uint8_t>(action));
    if (!m.room.empty()) {
        w.str(m.room);
    }
    if (m.secret.empty()) {
        w.u8(0);
    } else if (!valid_profile_secret(m.secret)) {
        // Force rejection instead of silently joining as a guest.
        w.u8(0xff);
    } else {
        w.u8(kProfileSecretBytes);
        for (std::size_t i = 0; i < m.secret.size(); i += 2) {
            const auto high = kHexDigits.find(m.secret[i]);
            const auto low = kHexDigits.find(m.secret[i + 1]);
            w.u8(static_cast<std::uint8_t>((high << 4) | low));
        }
    }
    write_class(w, m.player_class);
    w.u8(m.spectator ? 1u : 0u);
    w.u32(m.watch_room);
}

void write(eng::ByteWriter& w, const ClassChoiceMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ClassChoice));
    write_class(w, m.choice);
}

void write_house_rules(eng::ByteWriter& w, const HouseRules& rules) {
    w.u16(rules.time_limit);
    w.u16(rules.score_limit);
    w.f32(rules.gravity_scale);
    w.f32(rules.speed_scale);
    w.f32(rules.jump_scale);
    w.f32(rules.health_scale);
    w.f32(rules.damage_scale);
    w.u8(rules.weapons);
    w.u8(rules.headshots_only);
    w.u8(rules.grenades);
    w.u8(rules.killstreaks);
    w.u8(rules.hardcore);
}

std::optional<HouseRules> read_house_rules(eng::ByteReader& r, MatchMode mode) {
    const auto time = r.u16();
    const auto score = r.u16();
    const auto gravity = r.f32();
    const auto speed = r.f32();
    const auto jump = r.f32();
    const auto health = r.f32();
    const auto damage = r.f32();
    const auto weapons = r.u8();
    const auto heads = r.u8();
    const auto grenades = r.u8();
    const auto streaks = r.u8();
    const auto hardcore = r.u8();
    if (!time || !score || !gravity || !speed || !jump || !health || !damage || !weapons ||
        !heads || *heads > 1 || !grenades || *grenades > 1 || !streaks || *streaks > 1 ||
        !hardcore || *hardcore > 1)
        return std::nullopt;
    HouseRules rules{*time,   *score,   *gravity,    *speed,         *jump,         *health,
                     *damage, *weapons, *heads != 0, *grenades != 0, *streaks != 0, *hardcore != 0};
    if (!valid_rules(rules, mode))
        return std::nullopt;
    return rules;
}

void write(eng::ByteWriter& w, const RoomSettingsMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::RoomSettings));
    write_room_settings_body(w, m);
}

void write(eng::ByteWriter& w, const RoomInfoMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::RoomInfo));
    w.str(m.code);
    w.u8(m.owner ? 1u : 0u);
    write_room_settings_body(w, m.settings);
}

void write(eng::ByteWriter& w, const PartyActionMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PartyAction));
    w.u8(static_cast<std::uint8_t>(m.action));
}

void write(eng::ByteWriter& w, const PartyStateMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PartyState));
    w.u8((m.return_to_lobby ? 1u : 0u) | (m.in_lobby ? 2u : 0u));
    if (m.members.size() > kMaxPlayers) {
        w.u8(0xff);
        return;
    }
    w.u8(static_cast<std::uint8_t>(m.members.size()));
    for (const auto& member : m.members) {
        w.u32(member.peer);
        w.u8(member.ready ? 1u : 0u);
    }
}

void write(eng::ByteWriter& w, const CompetitionActionMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::CompetitionAction));
    w.u8(static_cast<std::uint8_t>(m.action));
    w.u8(m.map);
}

void write(eng::ByteWriter& w, const CompetitionStateMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::CompetitionState));
    w.u16(m.ready);
    w.u8(static_cast<std::uint8_t>(m.stage));
    w.u8(static_cast<std::uint8_t>(m.turn));
    if (m.maps.size() > kMaxSeriesMaps || m.picks.size() > 5) {
        w.u8(0xff);  // Reject overlong lists rather than changing the meaning of their indices.
        return;
    }
    w.u8(static_cast<std::uint8_t>(m.maps.size()));
    for (const auto& map : m.maps) {
        w.str(map);
    }
    w.u16(m.banned);
    w.u8(static_cast<std::uint8_t>(m.picks.size()));
    for (const auto pick : m.picks) {
        w.u8(pick);
    }
    w.u8(m.index);
    w.u8(m.score[0]);
    w.u8(m.score[1]);
    w.u8(m.pauses[0]);
    w.u8(m.pauses[1]);
    w.u8(m.pause_team);
    w.u16(m.pause_ticks);
}

void write(eng::ByteWriter& w, const MapChunkMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::MapChunk));
    w.u32(m.total);
    w.u16(m.offset);
    w.long_str(m.bytes);
}

void write(eng::ByteWriter& w, const ServerWelcome& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ServerWelcome));
    w.u8(m.player_id);
    w.u8(m.tick_rate);
    w.u8(m.snapshot_rate);
    w.u32(m.server_tick);
    w.str(m.map);
    w.u8(static_cast<std::uint8_t>(m.team));
    w.u8(static_cast<std::uint8_t>(m.mode));
    write_house_rules(w, m.rules);
}

void write(eng::ByteWriter& w, const ServerReject& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ServerReject));
    w.u8(static_cast<std::uint8_t>(m.reason));
}

void write(eng::ByteWriter& w, const PlayerJoined& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PlayerJoined));
    w.u8(m.player_id);
    w.str(m.name);
    w.u8(static_cast<std::uint8_t>(m.team));
    w.u8(m.bot ? 1u : 0u);
    w.u32(m.peer);
}

void write(eng::ByteWriter& w, const PlayerLeft& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PlayerLeft));
    w.u8(m.player_id);
}

void write(eng::ByteWriter& w, const InputPacket& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::Input));
    w.u32(m.newest_sequence);
    w.u32(m.client_tick);
    w.u32(m.view_tick);
    w.u8(static_cast<std::uint8_t>(m.commands.size()));
    for (const InputCommand& c : m.commands) {
        write_command_body(w, c);
    }
    w.u32(m.snapshot_ack);
}

void write(eng::ByteWriter& w, const Snapshot& m) {
    write_snapshot(w, m, kNoPlayer, nullptr);
}

void write_snapshot(eng::ByteWriter& w, const Snapshot& m, std::uint8_t recipient,
                    const Snapshot* baseline) {
    w.u8(static_cast<std::uint8_t>(MessageType::Snapshot));
    if (baseline && (!baseline->server_tick || baseline->server_tick >= m.server_tick ||
                     baseline->objectives.mode != m.objectives.mode)) {
        baseline = nullptr;
    }
    PlayerIndex current{};
    PlayerIndex old{};
    if (!index_players(m, current) || (baseline && !index_players(*baseline, old))) {
        return;  // invalid server state, leave an undecodable packet
    }
    std::uint16_t present = 0;
    std::uint16_t changed = 0;
    std::array<PlayerDelta, kMaxPlayers> deltas{};
    for (std::size_t id = 0; id < current.size(); ++id) {
        if (current[id]) {
            present |= bit(id);
            if (!compare_player(deltas[id], *current[id], old[id], id == recipient)) {
                return;
            }
            if (deltas[id].fields) {
                changed |= bit(id);
            }
        }
    }
    w.u32(m.server_tick);
    w.u32(m.last_processed_input);
    w.u32(baseline ? baseline->server_tick : 0);
    w.u8(recipient);
    w.u16(present);
    const auto sections = baseline ? changed_sections(m, *baseline) : kAllSections;
    if (baseline) {
        w.u16(changed);
        w.u16(sections);
    }
    if (sections & kBroken) {
        w.u32(static_cast<std::uint32_t>(m.broken));
        w.u32(static_cast<std::uint32_t>(m.broken >> 32));
    }
    if (sections & kOpenDoors)
        w.u32(m.open_doors);
    for (std::size_t id = 0; id < current.size(); ++id) {
        if (changed & bit(id)) {
            if (old[id]) {
                w.u16(deltas[id].fields);
            }
            write_player(w, *current[id], deltas[id], id == recipient);
        }
    }
    if (sections & kObjectives) {
        write_objectives(w, m.objectives);
    }
    if (sections & kPickups) {
        const auto pickup_count = std::min(m.pickup_ticks.size(), kMaxPickups);
        w.u8(static_cast<std::uint8_t>(pickup_count));
        for (std::size_t i = 0; i < pickup_count; ++i) {
            w.u16(m.pickup_ticks[i]);
        }
    }
    if (sections & kInventory) {
        w.u8(m.streak);
        w.u8(m.rewards);
        w.u16(m.uav_ticks);
        w.u8(m.owned);
        w.u8(static_cast<std::uint8_t>(m.perk));
        write_class(w, m.active_class);
    }
    if (sections & kStrikes) {
        write_deployments(w, m.strikes);
    }
    if (sections & kSentries) {
        write_deployments(w, m.sentries);
    }
    if (sections & kRockets) {
        const auto rocket_count = std::min(m.rockets.size(), kMaxRockets);
        w.u8(static_cast<std::uint8_t>(rocket_count));
        for (std::size_t i = 0; i < rocket_count; ++i) {
            const auto& rocket = m.rockets[i];
            w.u8(rocket.shooter);
            w.u32(rocket.input_sequence);
            write_position(w, rocket.position);
            write_position(w, rocket.velocity);
        }
    }
    if ((sections & kRound) && round_mode(m.objectives.mode)) {
        write_round(w, m);
    } else if ((sections & kRound) && coop_mode(m.objectives.mode)) {
        write_survival(w, m);
    }
    if ((sections & kEconomy) && m.objectives.mode == MatchMode::Zombies) {
        for (auto points : m.economy.points)
            w.u32(points);
        w.u16(m.economy.opened);
        for (auto boards : m.economy.boards)
            w.u8(boards);
        w.u8(m.economy.power ? 1u : 0u);
        w.u8(m.economy.crate);
        w.u8(m.economy.crate_uses);
        std::uint16_t modified = 0;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            if (m.economy.perks[id] || m.economy.upgrades[id])
                modified |= bit(id);
        w.u16(modified);
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (modified & bit(id)) {
                w.u8(m.economy.perks[id]);
                w.u8(m.economy.upgrades[id]);
            }
        }
        // A quiet trap costs just its presence bit, even while the timer changes.
        std::uint8_t running = 0;
        for (std::size_t i = 0; i < kMaxZombieTraps; ++i)
            if (m.economy.traps[i] != ZombieTrapState{})
                running |= static_cast<std::uint8_t>(bit(i));
        w.u8(running);
        for (const auto& trap : m.economy.traps) {
            if (trap == ZombieTrapState{})
                continue;
            w.u16(trap.active_ticks);
            w.u16(trap.cooldown_ticks);
            w.u8(trap.buyer);
        }
        w.u16(m.economy.exfil_ticks);
        w.u8(m.economy.exfil_complete ? 1u : 0u);
        w.u16(m.economy.escaped_mask);
    }
    if ((sections & kHazards) && m.objectives.mode == MatchMode::Zombies)
        write_hazards(w, m);
    if ((sections & kZombies) && m.objectives.mode == MatchMode::Zombies) {
        write_zombies(w, m.zombies,
                      baseline ? std::span<const ZombieView>{baseline->zombies}
                               : std::span<const ZombieView>{});
    }
}

void write(eng::ByteWriter& w, const ObjectiveEventMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ObjectiveEvent));
    w.u8(static_cast<std::uint8_t>(m.kind));
    w.u8(m.index);
    w.u8(m.player);
    w.u8(static_cast<std::uint8_t>(m.team));
}

void write(eng::ByteWriter& w, const FireEventMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::FireEvent));
    w.u8(m.shooter);
    w.u8(m.slot);
    w.u32(m.input_sequence);
    w.f32(m.from.x);
    w.f32(m.from.y);
    w.f32(m.from.z);
    w.u8(static_cast<std::uint8_t>(m.rays.size()));
    for (const FireRay& ray : m.rays) {
        w.f32(ray.to.x);
        w.f32(ray.to.y);
        w.f32(ray.to.z);
        w.u8(ray.hit_player);
    }
    write_parts(w, m.parts);
    w.u8(m.stab ? 1u : 0u);
}

void write(eng::ByteWriter& w, const PlayerDamagedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PlayerDamaged));
    w.u8(m.victim);
    w.u8(m.attacker);
    w.f32(m.health);
    w.f32(m.amount);
    w.u8(static_cast<std::uint8_t>(m.zone));
}

void write(eng::ByteWriter& w, const HitConfirmMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::HitConfirm));
    w.u8(static_cast<std::uint8_t>(m.kind));
    w.u8(m.victim);
}

void write(eng::ByteWriter& w, const PlayerDiedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PlayerDied));
    w.u8(m.victim);
    w.u8(m.killer);
    w.u8(static_cast<std::uint8_t>(m.source));
}

void write(eng::ByteWriter& w, const DeathRecapMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::DeathRecap));
    w.u8(m.killer);
    w.u8(static_cast<std::uint8_t>(m.source));
    w.u8(m.weapon);
    w.f32(m.dealt);
    w.f32(m.received);
    w.f32(m.health);
}

void write(eng::ByteWriter& w, const PlayerRespawnedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PlayerRespawned));
    w.u8(m.player);
    w.f32(m.position.x);
    w.f32(m.position.y);
    w.f32(m.position.z);
}

void write(eng::ByteWriter& w, const ScoreUpdateMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ScoreUpdate));
    w.u8(m.player);
    w.u16(m.kills);
    w.u16(m.deaths);
}

void write(eng::ByteWriter& w, const LeaderboardMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::Leaderboard));
    const auto write_board = [&](std::span<const LeaderboardEntry> rows) {
        const std::size_t count = std::min(rows.size(), kLeaderboardSize);
        w.u8(static_cast<std::uint8_t>(count));
        for (const auto& row : rows.first(count)) {
            w.str(row.name);
            w.u32(row.kills);
            w.u32(row.deaths);
            w.u32(row.matches);
            w.u16(row.best_wave);
            w.u8(static_cast<std::uint8_t>(row.tier));
            w.u16(row.best_round);
        }
    };
    write_board(m.entries);
    write_board(m.rated);
    write_board(m.escapes);
}

namespace {
void write_cosmetics(eng::ByteWriter& w, Cosmetics equipped) {
    w.u8(equipped.skin);
    w.u8(equipped.emblem);
    w.u8(equipped.spray);
}

std::optional<Cosmetics> read_cosmetics(eng::ByteReader& r) {
    const auto skin = r.u8();
    const auto emblem = r.u8();
    const auto spray = r.u8();
    if (!skin || !emblem || !spray)
        return std::nullopt;
    const Cosmetics choice{*skin, *emblem, *spray};
    if (!valid_cosmetics(choice))
        return std::nullopt;
    return choice;
}
}  // namespace

void write(eng::ByteWriter& w, const ProfileProgressMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ProfileProgress));
    w.u8(m.player_id);
    w.u32(m.xp);
    w.u8(m.level_up ? 1u : 0u);
    w.u16(m.best_wave);
    w.u8(static_cast<std::uint8_t>(m.tier));
    w.u8(m.badge);
    write_cosmetics(w, m.equipped);
    w.u16(m.owned);
    w.u16(m.best_round);
}

void write(eng::ByteWriter& w, const EquipCosmeticsMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::EquipCosmetics));
    write_cosmetics(w, m.equipped);
}

void write(eng::ByteWriter& w, const SprayRequestMsg&) {
    w.u8(static_cast<std::uint8_t>(MessageType::SprayRequest));
}

void write(eng::ByteWriter& w, const SprayPlacedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::SprayPlaced));
    w.u8(m.spray);
    write_position(w, m.position);
    write_position(w, m.normal);
}

std::string_view report_reason_name(ReportReason reason) {
    switch (reason) {
        case ReportReason::Cheating:
            return "Cheating";
        case ReportReason::Abuse:
            return "Abuse";
        case ReportReason::OffensiveName:
            return "Offensive name";
        case ReportReason::Other:
            return "Other";
    }
    return "Unknown";
}

void write(eng::ByteWriter& w, const ReportPlayerMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ReportPlayer));
    w.u8(m.player_id);
    w.u8(static_cast<std::uint8_t>(m.reason));
    w.u32(m.peer);
}

void write(eng::ByteWriter& w, const AdminRequestMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::AdminRequest));
    w.u8(static_cast<std::uint8_t>(m.action));
    w.u32(m.target);
    w.u8(static_cast<std::uint8_t>(m.reason));
    w.u16(m.minutes);
}

void write(eng::ByteWriter& w, const AdminPageMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::AdminPage));
    w.u8(static_cast<std::uint8_t>(m.page));
    w.u32(m.index);
    w.u8(m.more ? 1u : 0u);
    w.u8(static_cast<std::uint8_t>(m.items.size()));
    for (const auto& item : m.items) {
        w.u32(item.id);
        w.str(item.title);
        w.long_str(item.detail);
    }
}

void write(eng::ByteWriter& w, const ModerationNoticeMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ModerationNotice));
    w.u8(static_cast<std::uint8_t>(m.kind));
    w.u8(static_cast<std::uint8_t>(m.reason));
}

void write(eng::ByteWriter& w, const LibraryRequestMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::LibraryRequest));
    w.u8(static_cast<std::uint8_t>(m.action));
    w.str(m.map);
    w.u16(m.page);
    w.u8(static_cast<std::uint8_t>(m.reason));
}

void write(eng::ByteWriter& w, const LibraryPageMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::LibraryPage));
    w.u8(static_cast<std::uint8_t>(m.order));
    w.u16(m.page);
    w.u8(m.more ? 1u : 0u);
    w.u8(static_cast<std::uint8_t>(m.items.size()));
    for (const auto& item : m.items) {
        w.str(item.map);
        w.str(item.name);
        w.str(item.author);
        w.u8(static_cast<std::uint8_t>(item.modes.size()));
        for (auto mode : item.modes)
            w.u8(static_cast<std::uint8_t>(mode));
        w.u32(item.plays);
        w.u32(item.votes);
        w.u8(item.featured ? 1u : 0u);
        w.u8(item.voted ? 1u : 0u);
    }
}

void write(eng::ByteWriter& w, const LibraryResultMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::LibraryResult));
    w.u8(static_cast<std::uint8_t>(m.action));
    w.u8(static_cast<std::uint8_t>(m.status));
    w.str(m.map);
}

void write_challenge_state(eng::ByteWriter& w, const ChallengeProgress& state) {
    w.u32(state.day);
    for (const auto count : state.challenges)
        w.u16(count);
    for (const auto count : state.achievements)
        w.u16(count);
    for (const auto day : state.earned)
        w.u32(day);
}

void write(eng::ByteWriter& w, const ChallengeProgressMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ChallengeProgress));
    write_challenge_state(w, m.progress);
    w.u32(static_cast<std::uint32_t>(m.completed));
    w.u32(static_cast<std::uint32_t>(m.completed >> 32));
}

void write(eng::ByteWriter& w, const KillCamMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::KillCam));
    w.u8(m.killer);
    const std::size_t count = std::min(m.samples.size(), kKillCamSamples);
    w.u8(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        w.f32(m.samples[i].position.x);
        w.f32(m.samples[i].position.y);
        w.f32(m.samples[i].position.z);
        w.f32(m.samples[i].yaw);
        w.f32(m.samples[i].pitch);
    }
}

void write(eng::ByteWriter& w, const HighlightMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::Highlight));
    w.u8(m.hero);
    w.u32(m.score);
    w.u16(m.duration_ticks);
    const auto tracks = std::min<std::size_t>(m.tracks.size(), kMaxPlayers);
    w.u8(static_cast<std::uint8_t>(tracks));
    for (std::size_t i = 0; i < tracks; ++i) {
        const auto& track = m.tracks[i];
        w.u8(track.id);
        w.str(track.name.size() <= kMaxNameLength ? std::string_view{track.name}
                                                  : std::string_view{});
        w.u8(static_cast<std::uint8_t>(track.team));
        const auto count = std::min(track.samples.size(), kHighlightMaxSamples);
        w.u8(static_cast<std::uint8_t>(count));
        for (std::size_t j = 0; j < count; ++j) {
            const auto& sample = track.samples[j];
            w.u16(sample.tick);
            write_position(w, sample.position);
            // The same 16-bit angles keep a 16-track clip below 60 KB.
            w.u16(angle_word(sample.yaw, Angle::Yaw));
            w.u16(angle_word(sample.pitch, Angle::Pitch));
            w.u8(sample.flags);
            w.u8(sample.slot);
        }
    }
    const auto events = std::min(m.events.size(), kHighlightMaxEvents);
    w.u8(static_cast<std::uint8_t>(events));
    for (std::size_t i = 0; i < events; ++i) {
        const auto& event = m.events[i];
        w.u16(event.tick);
        w.u8(event.actor);
        w.u8(event.victim);
        w.u8(event.slot);
        write_position(w, event.from);
        write_position(w, event.to);
        w.u8(event.stab ? 1u : 0u);
    }
}

void write(eng::ByteWriter& w, const MatchStateMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::MatchState));
    w.u8(static_cast<std::uint8_t>(m.phase));
    w.u16(m.seconds_remaining);
    w.u16(m.score_a);
    w.u16(m.score_b);
    w.u8(static_cast<std::uint8_t>(m.mode));
}

void write(eng::ByteWriter& w, const MatchSummaryMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::MatchSummary));
    w.u8(m.winner);
    const auto count = std::min<std::size_t>(m.rows.size(), kMaxPlayers);
    w.u8(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& row = m.rows[i];
        w.u8(row.id);
        w.str(row.name);
        w.u8(static_cast<std::uint8_t>(row.team));
        w.u16(row.kills);
        w.u16(row.deaths);
        w.u16(row.assists);
        w.u32(row.damage);
        w.u32(row.shots);
        w.u32(row.hits);
        w.u16(row.objectives);
        w.u32(row.longest_ticks);
    }
    w.u8(m.most_damage);
    w.u8(m.best_accuracy);
    w.u8(m.most_objectives);
    w.u8(m.exfil_complete ? 1u : 0u);
    w.u16(m.escaped_mask);
}

void write(eng::ByteWriter& w, const VoteCastMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::VoteCast));
    w.u8(m.index);
}

void write(eng::ByteWriter& w, const VoteTallyMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::VoteTally));
    const auto count = std::min<std::size_t>(m.choices.size(), 3);
    w.u8(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& choice = m.choices[i];
        w.str(choice.map);
        w.u8(static_cast<std::uint8_t>(choice.mode));
        w.u8(choice.votes);
    }
}

void write(eng::ByteWriter& w, const WeaponStatusMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::WeaponStatus));
    w.u8(m.ammo);
    w.u8(m.reloading ? 1u : 0u);
    w.u8(m.slot);
    w.u8(m.magazine);
    w.u8(m.switching ? 1u : 0u);
    w.u8(m.grenades);
    w.u8(m.cooking ? 1u : 0u);
    w.u32(m.input_sequence);
    w.f32(m.switch_remaining_seconds);
    for (const WeaponSlotStatus& weapon : m.weapons) {
        w.u8(weapon.ammo);
        w.f32(weapon.cooldown_seconds);
        w.f32(weapon.reload_remaining_seconds);
        w.u8(weapon.trigger_was_held ? 1u : 0u);
    }
    w.f32(m.recoil.yaw);
    w.f32(m.recoil.pitch);
    w.u8(m.recoil.shots);
    w.f32(m.recoil.idle);
    w.f32(m.ads_fraction);
    w.u8(static_cast<std::uint8_t>(m.tactical));
    w.u8(m.quickdraw ? 1u : 0u);
    w.u8(m.owned);
    w.u8(m.zombie_perks);
    w.u8(m.upgrades);
    write_class(w, m.active_class);
}

void write(eng::ByteWriter& w, const GrenadeStateMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::GrenadeState));
    // A u8 count, capped the same way the snapshot caps players: one byte
    // says how many follow, and a reader that trusted a bigger number than
    // can exist would be trusting the wire about how much to allocate.
    const std::uint8_t count = static_cast<std::uint8_t>(
        std::min<std::size_t>(m.grenades.size(), GrenadeStateMsg::kMaxLive));
    w.u8(count);
    for (std::uint8_t i = 0; i < count; ++i) {
        const GrenadeStateMsg::Live& g = m.grenades[i];
        w.u8(g.id);
        w.u8(g.thrower);
        write_position(w, g.position);
        w.u8(static_cast<std::uint8_t>(g.kind));
    }
}

void write(eng::ByteWriter& w, const GrenadeExplodedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::GrenadeExploded));
    w.u8(m.id);
    w.u8(m.thrower);
    write_position(w, m.position);
    w.u8(static_cast<std::uint8_t>(m.kind));
    w.u32(m.tick);
}

void write(eng::ByteWriter& w, const RocketExplodedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::RocketExploded));
    w.u8(m.shooter);
    w.u32(m.input_sequence);
    write_position(w, m.position);
    w.u32(m.tick);
}

void write(eng::ByteWriter& w, const FlashedMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::Flashed));
    w.f32(m.intensity);
}

void write(eng::ByteWriter& w, const RtcOfferMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::RtcOffer));
    w.long_str(m.sdp);
}

void write(eng::ByteWriter& w, const RtcAnswerMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::RtcAnswer));
    w.long_str(m.sdp);
}

void write(eng::ByteWriter& w, const RtcCandidateMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::RtcCandidate));
    w.long_str(m.candidate);
    w.str(m.mid);
}

void write(eng::ByteWriter& w, const ChatSendMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ChatSend));
    w.str(m.text);
}

void write(eng::ByteWriter& w, const ChatMessageMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::ChatMessage));
    w.u8(m.sender);
    w.str(m.text);
}

void write(eng::ByteWriter& w, const PingRequestMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::PingRequest));
    w.u8(static_cast<std::uint8_t>(m.callout));
}

void write(eng::ByteWriter& w, const PingMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::Ping));
    w.u8(m.player);
    w.u8(static_cast<std::uint8_t>(m.callout));
    w.u8(static_cast<std::uint8_t>(m.kind));
    write_position(w, m.position);
}

void write(eng::ByteWriter& w, const VoiceFrameMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::VoiceFrame));
    w.u8(m.player_id);
    w.u16(m.sequence);
    // A truncated Opus packet could still decode to different audio. Mark
    // oversized frames invalid instead of shortening them or wrapping u8.
    if (m.opus.size() > kMaxVoiceBytes) {
        w.u8(0);
        return;
    }
    w.u8(static_cast<std::uint8_t>(m.opus.size()));
    for (const auto byte : m.opus)
        w.u8(byte);
}

void write(eng::ByteWriter& w, const VoiceMuteMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::VoiceMute));
    w.u8(m.player_id);
    w.u8(m.muted ? 1u : 0u);
}

void write(eng::ByteWriter& w, const MapChangeMsg& m) {
    w.u8(static_cast<std::uint8_t>(MessageType::MapChange));
    w.str(m.map);
}

// --- decode -----------------------------------------------------------------

std::optional<MessageType> read_message_type(eng::ByteReader& r) {
    const auto value = r.u8();
    if (!value || *value < static_cast<std::uint8_t>(MessageType::ClientHello) ||
        *value > static_cast<std::uint8_t>(kLastMessageType)) {
        return std::nullopt;
    }
    return static_cast<MessageType>(*value);
}

std::optional<ClientHello> read_client_hello(eng::ByteReader& r, RejectReason* error) {
    const auto reject = [error](RejectReason reason) {
        if (error) {
            *error = reason;
        }
        return std::nullopt;
    };
    const auto version = r.u16();
    if (!version || *version != kProtocolVersion) {
        return reject(RejectReason::VersionMismatch);
    }
    const auto name = r.str(kMaxNameLength);
    if (!name) {
        return reject(RejectReason::BadName);
    }
    const auto action = r.u8();
    if (!action || *action > static_cast<std::uint8_t>(RoomAction::Create)) {
        return reject(RejectReason::RoomNotFound);
    }
    ClientHello hello{*name};
    hello.create_private = *action == static_cast<std::uint8_t>(RoomAction::Create);
    if (*action == static_cast<std::uint8_t>(RoomAction::Join)) {
        const auto code = r.str(kRoomCodeLength);
        if (!code || !valid_room_code(*code)) {
            return reject(RejectReason::RoomNotFound);
        }
        hello.room = *code;
    }
    const auto length = r.u8();
    if (!length || (*length != 0 && *length != kProfileSecretBytes)) {
        return reject(RejectReason::BadProfile);
    }
    for (std::size_t i = 0; i < *length; ++i) {
        const auto byte = r.u8();
        if (!byte) {
            return reject(RejectReason::BadProfile);
        }
        hello.secret.push_back(kHexDigits[*byte >> 4]);
        hello.secret.push_back(kHexDigits[*byte & 0xf]);
    }
    const auto choice = read_class(r);
    if (!choice) {
        return reject(RejectReason::BadClass);
    }
    hello.player_class = *choice;
    const auto spectator = r.u8();
    const auto watch_room = r.u32();
    if (!spectator || *spectator > 1 || !watch_room || !r.finished() ||
        (*spectator && hello.create_private) ||
        (*watch_room != 0 && (!*spectator || !hello.room.empty()))) {
        return reject(RejectReason::RoomNotFound);
    }
    hello.spectator = *spectator != 0;
    hello.watch_room = *watch_room;
    return hello;
}

std::optional<ClassChoiceMsg> read_class_choice(eng::ByteReader& r) {
    const auto choice = read_class(r);
    if (!choice || !r.finished()) {
        return std::nullopt;
    }
    return ClassChoiceMsg{*choice};
}

std::optional<RoomSettingsMsg> read_room_settings(eng::ByteReader& r) {
    const auto map = read_room_map(r);
    const auto mode = read_mode(r);
    const auto bots = r.u8();
    const auto skill = r.u8();
    if (!mode)
        return std::nullopt;
    const auto rules = read_house_rules(r, *mode);
    const auto spectators = r.u8();
    const auto ready_up = r.u8();
    const auto best_of = r.u8();
    const auto overtime = r.u8();
    const auto pauses = r.u8();
    if (!map || !rules || !bots || *bots >= kMaxPlayers ||
        (*mode == MatchMode::Zombies && *bots > kMaxZombieBots) || !skill ||
        *skill > static_cast<std::uint8_t>(BotSkill::Deadly) || !spectators || *spectators > 1 ||
        !ready_up || *ready_up > 1 || !best_of ||
        (*best_of != 0 && !valid_series_length(*best_of)) || !overtime || *overtime > 1 ||
        !pauses || *pauses > 1 || !r.finished()) {
        return std::nullopt;
    }
    return RoomSettingsMsg{*map,           *mode,    *bots,          *skill,       *spectators != 0,
                           *ready_up != 0, *best_of, *overtime != 0, *pauses != 0, *rules};
}

std::optional<RoomInfoMsg> read_room_info(eng::ByteReader& r) {
    const auto code = r.str(kRoomCodeLength);
    const auto owner = r.u8();
    if (!code || !valid_room_code(*code) || !owner || *owner > 1) {
        return std::nullopt;
    }
    const auto settings = read_room_settings(r);
    if (!settings) {
        return std::nullopt;
    }
    return RoomInfoMsg{*code, *owner != 0, *settings};
}

std::optional<PartyActionMsg> read_party_action(eng::ByteReader& r) {
    const auto action = r.u8();
    if (!action || *action > static_cast<std::uint8_t>(PartyAction::ReturnToLobby) || !r.finished())
        return std::nullopt;
    return PartyActionMsg{static_cast<PartyAction>(*action)};
}

std::optional<PartyStateMsg> read_party_state(eng::ByteReader& r) {
    const auto mode = r.u8();
    const auto count = r.u8();
    if (!mode || *mode > 2 || !count || *count > kMaxPlayers || (*mode == 1 && *count != 0) ||
        (*mode == 2 && *count == 0))
        return std::nullopt;

    PartyStateMsg state;
    state.return_to_lobby = *mode == 1;
    state.in_lobby = *mode == 2;
    state.members.reserve(*count);
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto peer = r.u32();
        const auto ready = r.u8();
        if (!peer || *peer == 0 || !ready || *ready > 1 ||
            std::any_of(state.members.begin(), state.members.end(),
                        [&](const PartyMember& member) { return member.peer == *peer; }))
            return std::nullopt;
        state.members.push_back({*peer, *ready != 0});
    }
    if (!r.finished())
        return std::nullopt;
    return state;
}

std::optional<CompetitionActionMsg> read_competition_action(eng::ByteReader& r) {
    const auto action = r.u8();
    const auto map = r.u8();
    if (!action || *action > static_cast<std::uint8_t>(CompetitionAction::Resume) || !map ||
        *map >= kMaxSeriesMaps ||
        (*action != static_cast<std::uint8_t>(CompetitionAction::Map) && *map != 0) ||
        !r.finished()) {
        return std::nullopt;
    }
    return CompetitionActionMsg{static_cast<CompetitionAction>(*action), *map};
}

std::optional<CompetitionStateMsg> read_competition_state(eng::ByteReader& r) {
    const auto ready = r.u16();
    const auto stage = r.u8();
    const auto turn = r.u8();
    const auto count = r.u8();
    if (!ready || !stage || *stage > static_cast<std::uint8_t>(SeriesStage::Finished) || !turn ||
        *turn > 1 || !count || *count > kMaxSeriesMaps ||
        ((*stage == static_cast<std::uint8_t>(SeriesStage::Off)) != (*count == 0))) {
        return std::nullopt;
    }
    CompetitionStateMsg m;
    m.ready = *ready;
    m.turn = static_cast<Team>(*turn);
    for (std::uint8_t i = 0; i < *count; ++i) {
        auto map = read_room_map(r);
        if (!map || std::find(m.maps.begin(), m.maps.end(), *map) != m.maps.end()) {
            return std::nullopt;
        }
        m.maps.push_back(std::move(*map));
    }
    const auto banned = r.u16();
    const auto picks = r.u8();
    const auto pool = static_cast<std::uint16_t>((1u << *count) - 1u);
    if (!banned || *banned > pool || (*count != 0 && *banned == pool) || !picks || *picks > 5) {
        return std::nullopt;
    }
    m.banned = *banned;
    // Replay the pick list through the same availability rule the server uses.
    m.stage = SeriesStage::Pick;
    for (std::uint8_t i = 0; i < *picks; ++i) {
        const auto map = r.u8();
        if (!map || !series_map_available(m, *map)) {
            return std::nullopt;
        }
        m.picks.push_back(*map);
    }
    m.stage = static_cast<SeriesStage>(*stage);
    const auto index = r.u8();
    const auto score_a = r.u8();
    const auto score_b = r.u8();
    const auto pauses_a = r.u8();
    const auto pauses_b = r.u8();
    const auto team = r.u8();
    const auto ticks = r.u16();
    if (!index || !score_a || !score_b ||
        !valid_series_progress(m.stage, *picks, *index, *score_a, *score_b) || !pauses_a ||
        *pauses_a > kPausesPerMap || !pauses_b || *pauses_b > kPausesPerMap || !team ||
        (*team > 1 && *team != kNoPlayer) || !ticks || *ticks > kPauseTicks ||
        (*team == kNoPlayer && *ticks != 0) || !r.finished()) {
        return std::nullopt;
    }
    m.index = *index;
    m.score = {*score_a, *score_b};
    m.pauses = {*pauses_a, *pauses_b};
    m.pause_team = *team;
    m.pause_ticks = *ticks;
    return m;
}

std::optional<MapChunkMsg> read_map_chunk(eng::ByteReader& r) {
    const auto total = r.u32();
    const auto offset = r.u16();
    if (!total || *total > kBoxMapBytes || !offset || *offset >= *total ||
        *offset % kMapChunkBytes != 0)
        return std::nullopt;
    const auto size = std::min<std::size_t>(*total - *offset, kMapChunkBytes);
    auto bytes = r.long_str(size);
    if (!bytes || bytes->size() != size || !r.finished())
        return std::nullopt;
    return MapChunkMsg{*total, *offset, std::move(*bytes)};
}

std::vector<MapChunkMsg> map_chunks(std::string_view json) {
    std::vector<MapChunkMsg> chunks;
    if (json.size() > kBoxMapBytes)
        return chunks;
    for (std::size_t offset = 0; offset < json.size(); offset += kMapChunkBytes) {
        chunks.push_back({static_cast<std::uint32_t>(json.size()),
                          static_cast<std::uint16_t>(offset),
                          std::string(json.substr(offset, kMapChunkBytes))});
    }
    return chunks;
}

std::string custom_map_path(std::string_view json) {
    return std::string(kCustomMapPrefix) + eng::sha1_hex(json) + ".json";
}

void MapTransfer::receive(eng::ByteReader& reader) {
    const auto chunk = read_map_chunk(reader);
    if (!chunk || chunk->offset == 0)
        *this = {};
    if (!chunk)
        return;
    if (chunk->offset == 0)
        total_ = chunk->total;
    if (chunk->total != total_ || chunk->offset != bytes_.size()) {
        *this = {};
        return;
    }
    bytes_ += chunk->bytes;
}

std::string MapTransfer::take(std::string_view path) {
    auto bytes = std::exchange(bytes_, {});
    const auto total = std::exchange(total_, 0u);
    if (bytes.empty() || bytes.size() != total || custom_map_path(bytes) != path)
        return {};
    return bytes;
}

std::optional<ServerWelcome> read_server_welcome(eng::ByteReader& r) {
    ServerWelcome m;
    const auto id = r.u8();
    const auto tick_rate = r.u8();
    const auto snapshot_rate = r.u8();
    const auto tick = r.u32();
    const auto map = r.str(64);
    const auto team = r.u8();
    const auto mode = read_mode(r);
    if (!mode)
        return std::nullopt;
    const auto rules = read_house_rules(r, *mode);
    if (!rules || !id || !valid_player_or_none(*id) || !tick_rate || *tick_rate == 0 ||
        !snapshot_rate || *snapshot_rate == 0 || !tick || !map || !team || *team > 1 ||
        !r.finished()) {
        return std::nullopt;
    }
    m.player_id = *id;
    m.tick_rate = *tick_rate;
    m.snapshot_rate = *snapshot_rate;
    m.server_tick = *tick;
    m.map = *map;
    m.team = static_cast<Team>(*team);
    m.mode = *mode;
    m.rules = *rules;
    return m;
}

std::optional<ServerReject> read_server_reject(eng::ByteReader& r) {
    const auto reason = r.u8();
    if (!reason || *reason < static_cast<std::uint8_t>(RejectReason::VersionMismatch) ||
        *reason > static_cast<std::uint8_t>(RejectReason::SpectatorsOff) || !r.finished()) {
        return std::nullopt;
    }
    return ServerReject{static_cast<RejectReason>(*reason)};
}

std::optional<PlayerJoined> read_player_joined(eng::ByteReader& r) {
    const auto id = r.u8();
    const auto name = r.str(kMaxNameLength);
    const auto team = r.u8();
    const auto bot = r.u8();
    const auto peer = r.u32();
    if (!id || *id >= kMaxPlayers || !name || !team || *team > 1 || !bot || *bot > 1 || !peer ||
        ((*bot != 0) != (*peer == 0)) || !r.finished()) {
        return std::nullopt;
    }
    return PlayerJoined{*id, *name, static_cast<Team>(*team), *bot != 0, *peer};
}

std::optional<PlayerLeft> read_player_left(eng::ByteReader& r) {
    const auto id = r.u8();
    if (!id || *id >= kMaxPlayers || !r.finished()) {
        return std::nullopt;
    }
    return PlayerLeft{*id};
}

std::optional<InputPacket> read_input_packet(eng::ByteReader& r) {
    InputPacket m;
    const auto newest = r.u32();
    const auto client_tick = r.u32();
    const auto view_tick = r.u32();
    const auto count = r.u8();
    if (!newest || !client_tick || !view_tick || !count || *count == 0 ||
        *count > kInputRedundancy) {
        return std::nullopt;
    }
    if (*newest + 1 < static_cast<std::uint32_t>(*count)) {
        return std::nullopt;  // sequences would underflow
    }
    m.newest_sequence = *newest;
    m.client_tick = *client_tick;
    m.view_tick = *view_tick;
    for (std::uint8_t i = 0; i < *count; ++i) {
        auto command = read_command_body(r);
        if (!command) {
            return std::nullopt;
        }
        // commands[0] is oldest: newest - (count-1) ... newest.
        command->sequence = *newest - (*count - 1u - i);
        m.commands.push_back(*command);
    }
    const auto ack = r.u32();
    if (!ack || !r.finished()) {
        return std::nullopt;
    }
    m.snapshot_ack = *ack;
    return m;
}

std::optional<Snapshot> read_snapshot(eng::ByteReader& r) {
    return read_snapshot_delta(r, {}, kNoPlayer);
}

std::optional<Snapshot> read_snapshot_delta(eng::ByteReader& r, std::span<const Snapshot> history,
                                            std::uint8_t recipient, const HouseRules& rules,
                                            std::size_t door_count) {
    const auto tick = r.u32();
    const auto last_input = r.u32();
    const auto base_tick = r.u32();
    const auto owner = r.u8();
    const auto present = r.u16();
    if (!tick || !last_input || !base_tick || !owner || !valid_player_or_none(*owner) || !present ||
        (recipient != kNoPlayer && recipient != *owner) ||
        (*owner != kNoPlayer && !(*present & bit(*owner)))) {
        return std::nullopt;
    }

    PlayerIndex old{};
    Snapshot m;
    std::uint16_t changed = *present;
    std::uint16_t sections = kAllSections;
    if (*base_tick) {
        const auto base = std::find_if(history.begin(), history.end(), [&](const Snapshot& s) {
            return s.server_tick == *base_tick;
        });
        const auto players = r.u16();
        const auto mask = r.u16();
        if (*base_tick >= *tick || base == history.end() || !index_players(*base, old) ||
            !players || (*players & ~*present) || !mask || (*mask & ~kAllSections) ||
            ((*mask & kRound) && !has_round_section(base->objectives.mode)) ||
            ((*mask & (kZombies | kEconomy | kHazards)) &&
             base->objectives.mode != MatchMode::Zombies)) {
            return std::nullopt;
        }
        changed = *players;
        sections = *mask;
        m = *base;
        m.players.clear();
    }
    if (sections & kBroken) {
        const auto low = r.u32();
        const auto high = r.u32();
        if (!low || !high)
            return std::nullopt;
        m.broken = *low | (static_cast<std::uint64_t>(*high) << 32);
    }
    if (sections & kOpenDoors) {
        const auto open_doors = r.u32();
        if (!open_doors)
            return std::nullopt;
        m.open_doors = *open_doors;
    }
    if (!valid_door_mask(m.open_doors, door_count))
        return std::nullopt;
    m.server_tick = *tick;
    m.last_processed_input = *last_input;
    m.players.reserve(static_cast<std::size_t>(std::popcount(*present)));
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!(*present & bit(id))) {
            continue;  // hidden and departed players never survive a delta
        }
        auto& p = m.players.emplace_back();
        if (old[id]) {
            p = *old[id];
        }
        p.player_id = id;
        if (!(changed & bit(id))) {
            if (!old[id]) {
                return std::nullopt;  // cannot inherit an absent player
            }
            continue;
        }
        std::uint16_t fields = kAllPlayerFields;
        if (old[id]) {
            const auto mask = r.u16();
            if (!mask || !*mask || (*mask & ~kAllPlayerFields)) {
                return std::nullopt;
            }
            fields = *mask;
        }
        if (!read_player(r, p, fields, id == *owner)) {
            return std::nullopt;
        }
    }
    if (sections & kObjectives) {
        const auto previous_mode = m.objectives.mode;
        m.objectives = {};
        if (!read_objectives(r, m.objectives) ||
            (*base_tick && m.objectives.mode != previous_mode)) {
            return std::nullopt;
        }
    }
    if (sections & kPickups) {
        const auto pickup_count = r.u8();
        if (!pickup_count || *pickup_count > kMaxPickups) {
            return std::nullopt;
        }
        m.pickup_ticks.resize(*pickup_count);
        for (auto& timer : m.pickup_ticks) {
            const auto ticks = r.u16();
            if (!ticks || *ticks > 1800) {
                return std::nullopt;
            }
            timer = *ticks;
        }
    }
    const auto mode = m.objectives.mode;
    if (sections & kInventory) {
        const auto streak = r.u8();
        const auto rewards = r.u8();
        const auto uav = r.u16();
        const auto owned = r.u8();
        const auto perk = r.u8();
        const auto active_class = read_class(r);
        if (!streak || !rewards || *rewards > 7 || !uav || *uav > 600 || !owned || !perk ||
            !active_class) {
            return std::nullopt;
        }
        m.streak = *streak;
        m.rewards = *rewards;
        m.uav_ticks = *uav;
        m.owned = *owned;
        m.perk = static_cast<Perk>(*perk);
        m.active_class = *active_class;
    }
    if (sections & kStrikes) {
        m.strikes.clear();
        if (!read_deployments(r, m.strikes)) {
            return std::nullopt;
        }
    }
    if (sections & kSentries) {
        m.sentries.clear();
        if (!read_deployments(r, m.sentries)) {
            return std::nullopt;
        }
    }
    if (sections & kRockets) {
        m.rockets.clear();
        if (!read_rockets(r, m.rockets)) {
            return std::nullopt;
        }
    }
    if (sections & kRound) {
        if ((round_mode(mode) && !read_round(r, m, rules)) ||
            (coop_mode(mode) && !read_survival(r, m))) {
            return std::nullopt;
        }
    }
    if ((sections & kEconomy) && mode == MatchMode::Zombies) {
        for (auto& points : m.economy.points) {
            const auto value = r.u32();
            if (!value || *value > kMaxZombiePoints)
                return std::nullopt;
            points = *value;
        }
        const auto opened = r.u16();
        if (!opened)
            return std::nullopt;
        m.economy.opened = *opened;
        for (auto& boards : m.economy.boards) {
            const auto count = r.u8();
            if (!count || *count > kWindowBoards)
                return std::nullopt;
            boards = *count;
        }
        const auto power = r.u8();
        const auto crate = r.u8();
        const auto uses = r.u8();
        const auto modified = r.u16();
        if (!power || *power > 1 || !crate || *crate >= 16 || !uses || *uses >= kCrateUses ||
            !modified || (*modified && !*power))
            return std::nullopt;
        m.economy.power = *power != 0;
        m.economy.crate = *crate;
        m.economy.crate_uses = *uses;
        m.economy.perks.fill(0);
        m.economy.upgrades.fill(0);
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!(*modified & bit(id)))
                continue;
            const auto perks = r.u8();
            const auto upgrades = r.u8();
            if (!perks || !upgrades || (!*perks && !*upgrades) ||
                !valid_zombie_loadout(*perks, *upgrades, rules.weapons))
                return std::nullopt;
            m.economy.perks[id] = *perks;
            m.economy.upgrades[id] = *upgrades;
        }
        const auto running = r.u8();
        if (!running || *running >= bit(kMaxZombieTraps) || (*running && !*power))
            return std::nullopt;
        m.economy.traps.fill({});
        for (std::size_t i = 0; i < kMaxZombieTraps; ++i) {
            if (!(*running & bit(i)))
                continue;
            const auto active = r.u16();
            const auto cooldown = r.u16();
            const auto buyer = r.u8();
            if (!active || *active > kZombieTrapActiveTicks || !cooldown ||
                *cooldown > kZombieTrapCooldownTicks || (*active != 0) == (*cooldown != 0) ||
                !buyer || !valid_player_or_none(*buyer) || (*cooldown && *buyer != kNoPlayer))
                return std::nullopt;
            m.economy.traps[i] = {*active, *cooldown, *buyer};
        }
        const auto countdown = r.u16();
        const auto complete = r.u8();
        const auto escaped = r.u16();
        if (!countdown || *countdown > kZombieExfilTicks || !complete || *complete > 1 ||
            (*countdown && *complete) || !escaped || (*escaped && !*complete) ||
            std::popcount(*escaped) > kMaxZombiePlayers)
            return std::nullopt;
        m.economy.exfil_ticks = *countdown;
        m.economy.exfil_complete = *complete != 0;
        m.economy.escaped_mask = *escaped;
    }
    if ((sections & kHazards) && mode == MatchMode::Zombies && !read_hazards(r, m))
        return std::nullopt;
    if ((sections & kZombies) && mode == MatchMode::Zombies) {
        // The baseline's rows are the only ones a delta row can move.
        const auto previous = std::move(m.zombies);
        if (!read_zombies(r, m.zombies, previous))
            return std::nullopt;
    } else if (mode != MatchMode::Zombies) {
        m.zombies.clear();
    }
    // Health depends on Hull, including when only the economy changed.
    if (!valid_player_state(m, *owner, rules))
        return std::nullopt;
    // An unchanged economy can also be inherited across a round delta.
    if (mode == MatchMode::Zombies && (m.economy.exfil_ticks || m.economy.exfil_complete) &&
        m.survival.wave < kZombieExfilRound)
        return std::nullopt;
    if (mode == MatchMode::Zombies && !valid_boss(m))
        return std::nullopt;
    if ((coop_mode(mode) && !valid_survival_masks(m, *present, *owner)) || !r.finished()) {
        return std::nullopt;
    }
    return m;
}

std::optional<ObjectiveEventMsg> read_objective_event(eng::ByteReader& r) {
    const auto kind = r.u8();
    const auto index = r.u8();
    const auto player = r.u8();
    const auto team = r.u8();
    if (!kind || *kind > static_cast<std::uint8_t>(ObjectiveKind::Demoted) || !index || !player ||
        !valid_player_or_none(*player) || !team || *team > 1 || !r.finished()) {
        return std::nullopt;
    }
    const auto event = static_cast<ObjectiveKind>(*kind);
    if (event == ObjectiveKind::Promoted || event == ObjectiveKind::Demoted) {
        if (*index >= kMaxWeapons || *player == kNoPlayer ||
            (event == ObjectiveKind::Promoted && *index == 0) ||
            (event == ObjectiveKind::Demoted && *index == kMaxWeapons - 1)) {
            return std::nullopt;
        }
    } else if (event == ObjectiveKind::HillChanged) {
        if (*index >= kMaxHills || *player != kNoPlayer) {
            return std::nullopt;
        }
    } else if (event == ObjectiveKind::Confirmed || event == ObjectiveKind::Denied) {
        if (*index > 1 || *player == kNoPlayer ||
            (*index == *team) != (event == ObjectiveKind::Denied)) {
            return std::nullopt;
        }
    } else if (*index >= (event == ObjectiveKind::PointCaptured ? 3 : 2)) {
        return std::nullopt;
    }
    return ObjectiveEventMsg{event, *index, *player, static_cast<Team>(*team)};
}

std::optional<FireEventMsg> read_fire_event(eng::ByteReader& r) {
    FireEventMsg m;
    const auto shooter = r.u8();
    const auto slot = r.u8();
    const auto sequence = r.u32();
    const auto fx = r.f32();
    const auto fy = r.f32();
    const auto fz = r.f32();
    const auto count = r.u8();
    if (!shooter || *shooter >= kMaxPlayers || !slot || *slot >= kMaxWeapons || !sequence || !fx ||
        !fy || !fz || !count || *count == 0 || *count > kMaxPellets) {
        return std::nullopt;
    }
    m.shooter = *shooter;
    m.slot = *slot;
    m.input_sequence = *sequence;
    m.from = {*fx, *fy, *fz};
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto tx = r.f32();
        const auto ty = r.f32();
        const auto tz = r.f32();
        const auto hit = r.u8();
        if (!tx || !ty || !tz || !hit || (!valid_player_or_none(*hit) && *hit != kZombieTarget)) {
            return std::nullopt;
        }
        m.rays.push_back(FireRay{{*tx, *ty, *tz}, *hit});
    }
    if (m.slot == kRocketSlot && (m.rays.size() != 1 || m.rays[0].hit_player != kNoPlayer ||
                                  !valid_rocket_velocity(m.rays[0].to - m.from))) {
        return std::nullopt;
    }
    const auto parts = read_parts(r, m.slot);
    const auto stab = r.u8();
    if (!parts || !stab || *stab > 1 || (*stab && m.slot != kKnifeSlot) || !r.finished()) {
        return std::nullopt;
    }
    m.parts = *parts;
    m.stab = *stab != 0;
    return m;
}

std::optional<PlayerDamagedMsg> read_player_damaged(eng::ByteReader& r) {
    return read_player_damaged_for_rules(r, {});
}

std::optional<PlayerDamagedMsg> read_player_damaged_for_rules(eng::ByteReader& r,
                                                              const HouseRules& rules) {
    const auto victim = r.u8();
    const auto attacker = r.u8();
    const auto health = r.f32();
    const auto amount = r.f32();
    const auto zone = r.u8();
    if (!victim || *victim >= kMaxPlayers || !attacker || !valid_player_or_none(*attacker) ||
        !health || *health < 0.0f ||
        *health > std::max(kInfectedHealth * rules.health_scale,
                           100.0f * rules.health_scale + kZombieHullBonus) ||
        !amount || *amount < 0.0f || *amount > 1000.0f || !zone ||
        *zone > static_cast<std::uint8_t>(HitZone::Leg) || !r.finished()) {
        return std::nullopt;
    }
    return PlayerDamagedMsg{*victim, *attacker, *health, *amount, static_cast<HitZone>(*zone)};
}

std::optional<HitConfirmMsg> read_hit_confirm(eng::ByteReader& r) {
    const auto kind = r.u8();
    const auto victim = r.u8();
    if (!kind || *kind > static_cast<std::uint8_t>(HitKind::Kill) || !victim ||
        (*victim >= kMaxPlayers && *victim != kZombieTarget) || !r.finished()) {
        return std::nullopt;
    }
    return HitConfirmMsg{static_cast<HitKind>(*kind), *victim};
}

std::optional<PlayerDiedMsg> read_player_died(eng::ByteReader& r) {
    const auto victim = r.u8();
    const auto killer = r.u8();
    const auto source = r.u8();
    if (!victim || *victim >= kMaxPlayers || !killer || !source ||
        !valid_killer(*killer, *source) || !r.finished()) {
        return std::nullopt;
    }
    return PlayerDiedMsg{*victim, *killer, static_cast<KillSource>(*source)};
}

std::optional<DeathRecapMsg> read_death_recap(eng::ByteReader& r) {
    const auto killer = r.u8();
    const auto source = r.u8();
    const auto weapon = r.u8();
    const auto dealt = r.f32();
    const auto received = r.f32();
    const auto health = r.f32();
    // An infected player at the highest legal health scale has the most HP.
    constexpr float max_health = kInfectedHealth * 1.5f;
    if (!killer || !source || !valid_killer(*killer, *source) || !weapon ||
        *weapon >= kMaxWeapons ||
        (*source != static_cast<std::uint8_t>(KillSource::Weapon) && *weapon != 0) || !dealt ||
        *dealt < 0.0f || *dealt > kMaxRecapDamage || !received || *received < 0.0f ||
        *received > kMaxRecapDamage || !health || *health < 0.0f || *health > max_health ||
        (*killer == kNoPlayer && (*dealt != 0.0f || *health != 0.0f)) || !r.finished()) {
        return std::nullopt;
    }
    return DeathRecapMsg{*killer, static_cast<KillSource>(*source), *weapon, *dealt, *received,
                         *health};
}

std::optional<PlayerRespawnedMsg> read_player_respawned(eng::ByteReader& r) {
    const auto player = r.u8();
    const auto x = r.f32();
    const auto y = r.f32();
    const auto z = r.f32();
    if (!player || *player >= kMaxPlayers || !x || !y || !z || !r.finished()) {
        return std::nullopt;
    }
    return PlayerRespawnedMsg{*player, {*x, *y, *z}};
}

std::optional<ScoreUpdateMsg> read_score_update(eng::ByteReader& r) {
    const auto player = r.u8();
    const auto kills = r.u16();
    const auto deaths = r.u16();
    if (!player || *player >= kMaxPlayers || !kills || !deaths || !r.finished()) {
        return std::nullopt;
    }
    return ScoreUpdateMsg{*player, *kills, *deaths};
}

std::optional<LeaderboardMsg> read_leaderboard(eng::ByteReader& r) {
    const auto read_board = [&](std::vector<LeaderboardEntry>& rows, bool rated) {
        const auto count = r.u8();
        if (!count || *count > kLeaderboardSize)
            return false;
        rows.reserve(*count);
        for (std::uint8_t i = 0; i < *count; ++i) {
            const auto name = r.str(kMaxNameLength);
            const auto kills = r.u32();
            const auto deaths = r.u32();
            const auto matches = r.u32();
            const auto best_wave = r.u16();
            const auto tier = read_tier(r);
            const auto best_round = r.u16();
            if (!name || name->empty() || !kills || !deaths || !matches || !best_wave ||
                *best_wave > kMaxSurvivalWave || !tier || (rated && *tier == RankTier::Unranked) ||
                !best_round || *best_round > kMaxZombieRound)
                return false;
            rows.push_back({*name, *kills, *deaths, *matches, *best_wave, *tier, *best_round});
        }
        return true;
    };
    LeaderboardMsg message;
    if (!read_board(message.entries, false) || !read_board(message.rated, true) ||
        !read_board(message.escapes, false) || !r.finished()) {
        return std::nullopt;
    }
    std::uint16_t earliest = kZombieExfilRound;
    for (const auto& row : message.escapes) {
        if (row.best_round < earliest)
            return std::nullopt;
        earliest = row.best_round;
    }
    return message;
}

std::optional<ProfileProgressMsg> read_profile_progress(eng::ByteReader& r) {
    const auto id = r.u8();
    const auto xp = r.u32();
    const auto level_up = r.u8();
    const auto best_wave = r.u16();
    const auto tier = read_tier(r);
    const auto badge = r.u8();
    const auto equipped = read_cosmetics(r);
    const auto owned = r.u16();
    const auto best_round = r.u16();
    if (!equipped || !owned || !owns_cosmetics(*owned, *equipped) || !id || *id >= kMaxPlayers ||
        !xp || !level_up || *level_up > 1 || !best_wave || *best_wave > kMaxSurvivalWave || !tier ||
        !badge || *badge > kMaxChallengeBadge || !best_round || *best_round > kMaxZombieRound ||
        !r.finished()) {
        return std::nullopt;
    }
    return ProfileProgressMsg{*id,    *xp,       *level_up != 0, *best_wave, *tier,
                              *badge, *equipped, *owned,         *best_round};
}

std::optional<EquipCosmeticsMsg> read_equip_cosmetics(eng::ByteReader& r) {
    const auto equipped = read_cosmetics(r);
    if (!equipped || !r.finished())
        return std::nullopt;
    return EquipCosmeticsMsg{*equipped};
}

std::optional<SprayRequestMsg> read_spray_request(eng::ByteReader& r) {
    if (!r.finished())
        return std::nullopt;
    return SprayRequestMsg{};
}

std::optional<SprayPlacedMsg> read_spray_placed(eng::ByteReader& r) {
    const auto spray = r.u8();
    const auto position = read_position(r);
    const auto normal = read_position(r);
    if (!spray || *spray == 0 || *spray > kCosmeticCount || !position || !normal ||
        std::abs(glm::dot(*normal, *normal) - 1.0f) > 0.001f || std::abs(normal->y) > 0.5f ||
        !r.finished())
        return std::nullopt;
    return SprayPlacedMsg{*spray, *position, *normal};
}

namespace {

std::optional<ReportReason> read_report_reason(eng::ByteReader& r) {
    const auto value = r.u8();
    if (!value || *value > static_cast<std::uint8_t>(ReportReason::Other))
        return std::nullopt;
    return static_cast<ReportReason>(*value);
}

bool printable_text(std::string_view text) {
    return std::ranges::none_of(text, [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7f;
    });
}

// The same length prefix as long_str, but this field may be empty.
std::optional<std::string> read_admin_detail(eng::ByteReader& r) {
    const auto length = r.u16();
    if (!length || *length > 600 || *length > r.remaining())
        return std::nullopt;
    std::string text(*length, ' ');
    for (char& c : text) {
        const auto byte = r.u8();
        if (!byte)
            return std::nullopt;
        c = static_cast<char>(*byte);
    }
    return text;
}
}  // namespace

std::optional<ReportPlayerMsg> read_report_player(eng::ByteReader& r) {
    const auto id = r.u8();
    const auto reason = read_report_reason(r);
    const auto peer = r.u32();
    if (!id || *id >= kMaxPlayers || !reason || !peer || *peer == 0 || !r.finished())
        return std::nullopt;
    return ReportPlayerMsg{*id, *reason, *peer};
}

std::optional<AdminRequestMsg> read_admin_request(eng::ByteReader& r) {
    const auto value = r.u8();
    const auto target = r.u32();
    const auto reason = read_report_reason(r);
    const auto minutes = r.u16();
    if (!value || *value > static_cast<std::uint8_t>(RemoteAction::Resolve) || !target || !reason ||
        !minutes || !r.finished())
        return std::nullopt;
    const auto action = static_cast<RemoteAction>(*value);
    const bool ban = action == RemoteAction::Ban || action == RemoteAction::BanProfile;
    const bool explained = ban || action == RemoteAction::Warn || action == RemoteAction::Kick;
    if ((!explained && *reason != ReportReason::Other) ||
        (ban ? (*minutes == 0 || *minutes > 10080) : *minutes != 0) ||
        (action <= RemoteAction::Maps && *target > kLastAdminPage) ||
        ((action == RemoteAction::Resolve || action == RemoteAction::Unban) && *target == 0))
        return std::nullopt;
    return AdminRequestMsg{action, *target, *reason, *minutes};
}

std::optional<AdminPageMsg> read_admin_page(eng::ByteReader& r) {
    const auto value = r.u8();
    const auto index = r.u32();
    const auto more = r.u8();
    const auto count = r.u8();
    if (!value || *value > static_cast<std::uint8_t>(RemoteAction::Maps) || !index ||
        *index > kLastAdminPage || !more || *more > 1 || !count || *count > kAdminPageSize ||
        (*more && (*index == kLastAdminPage || *count == 0)))
        return std::nullopt;
    AdminPageMsg result{static_cast<RemoteAction>(*value), *index, *more != 0, {}};
    for (std::size_t i = 0; i < *count; ++i) {
        const auto id = r.u32();
        auto title = r.str(64);
        auto detail = read_admin_detail(r);
        if (!id ||
            ((*id == 0) &&
             (result.page == RemoteAction::Reports || result.page == RemoteAction::Bans)) ||
            !title || !printable_text(*title) || !detail || !printable_text(*detail) ||
            std::ranges::any_of(result.items,
                                [&](const AdminItem& item) { return item.id == *id; }))
            return std::nullopt;
        result.items.push_back({*id, std::move(*title), std::move(*detail)});
    }
    if (!r.finished())
        return std::nullopt;
    return result;
}

std::optional<ModerationNoticeMsg> read_moderation_notice(eng::ByteReader& r) {
    const auto value = r.u8();
    const auto reason = read_report_reason(r);
    if (!value || *value > static_cast<std::uint8_t>(ModerationKind::SlowDown) || !reason ||
        !r.finished())
        return std::nullopt;
    const auto kind = static_cast<ModerationKind>(*value);
    if ((kind < ModerationKind::Reported || kind > ModerationKind::Banned) &&
        *reason != ReportReason::Other)
        return std::nullopt;
    return ModerationNoticeMsg{kind, *reason};
}

namespace {
constexpr std::uint16_t kLastLibraryPage = 31;

std::optional<LibraryAction> read_library_action(eng::ByteReader& r) {
    const auto value = r.u8();
    if (!value || *value > static_cast<std::uint8_t>(LibraryAction::Unfeature))
        return std::nullopt;
    return static_cast<LibraryAction>(*value);
}

std::optional<std::string> read_library_path(eng::ByteReader& r, bool listing) {
    if (listing) {
        // Listings have a zero-length string. ByteReader::str requires a nonempty value.
        if (r.u8() != 0)
            return std::nullopt;
        return std::string{};
    }
    constexpr auto length = kCustomMapPrefix.size() + 40 + 5;
    auto path = r.str(length);
    if (!path || path->size() != length || !path->starts_with(kCustomMapPrefix) ||
        !path->ends_with(".json") ||
        std::string_view(*path).substr(kCustomMapPrefix.size(), 40).find_first_not_of(kHexDigits) !=
            std::string_view::npos)
        return std::nullopt;
    return path;
}

std::optional<std::string> read_library_label(eng::ByteReader& r) {
    auto label = r.str(kBoxNameBytes);
    if (!label || label->find_first_not_of(' ') == std::string::npos || !printable_text(*label))
        return std::nullopt;
    return label;
}
}  // namespace

std::optional<LibraryRequestMsg> read_library_request(eng::ByteReader& r) {
    const auto action = read_library_action(r);
    if (!action)
        return std::nullopt;
    const bool listing = *action <= LibraryAction::Popular;
    auto path = read_library_path(r, listing);
    const auto page = r.u16();
    const auto reason = read_report_reason(r);
    if (!path || !page || (listing ? *page > kLastLibraryPage : *page != 0) || !reason ||
        (*action != LibraryAction::Report && *reason != ReportReason::Other) || !r.finished())
        return std::nullopt;
    return LibraryRequestMsg{*action, std::move(*path), *page, *reason};
}

std::optional<LibraryPageMsg> read_library_page(eng::ByteReader& r) {
    const auto order = read_library_action(r);
    const auto page = r.u16();
    const auto more = r.u8();
    const auto count = r.u8();
    if (!order || *order > LibraryAction::Popular || !page || *page > kLastLibraryPage || !more ||
        *more > 1 || !count || *count > kLibraryPageSize ||
        (*more && (*page == kLastLibraryPage || *count != kLibraryPageSize)))
        return std::nullopt;
    LibraryPageMsg result{*order, *page, *more != 0, {}};
    for (std::size_t i = 0; i < *count; ++i) {
        auto path = read_library_path(r, false);
        auto name = read_library_label(r);
        auto author = read_library_label(r);
        const auto modes = r.u8();
        if (!path || !name || !author || !modes || *modes == 0 ||
            *modes > static_cast<unsigned>(kLastMatchMode) + 1 ||
            std::ranges::any_of(result.items, [&](const auto& item) { return item.map == *path; }))
            return std::nullopt;
        auto& entry = result.items.emplace_back();
        entry.map = std::move(*path);
        entry.name = std::move(*name);
        entry.author = std::move(*author);
        for (std::size_t j = 0; j < *modes; ++j) {
            const auto mode = read_mode(r);
            if (!mode || std::ranges::find(entry.modes, *mode) != entry.modes.end())
                return std::nullopt;
            entry.modes.push_back(*mode);
        }
        const auto plays = r.u32();
        const auto votes = r.u32();
        const auto featured = r.u8();
        const auto voted = r.u8();
        if (!plays || !votes || !featured || *featured > 1 || !voted || *voted > 1 ||
            (*voted && !*votes))
            return std::nullopt;
        entry.plays = *plays;
        entry.votes = *votes;
        entry.featured = *featured != 0;
        entry.voted = *voted != 0;
    }
    if (!r.finished())
        return std::nullopt;
    return result;
}

std::optional<LibraryResultMsg> read_library_result(eng::ByteReader& r) {
    const auto action = read_library_action(r);
    const auto value = r.u8();
    if (!action || !value || *value > static_cast<std::uint8_t>(LibraryStatus::StorageError))
        return std::nullopt;
    const auto status = static_cast<LibraryStatus>(*value);
    const bool listing = *action <= LibraryAction::Popular;
    auto path = read_library_path(r, listing);
    if (!path || (listing && status == LibraryStatus::Ok) || !r.finished())
        return std::nullopt;
    return LibraryResultMsg{*action, status, std::move(*path)};
}

std::optional<ChallengeProgress> read_challenge_state(eng::ByteReader& r,
                                                      std::size_t achievements) {
    if (achievements > kAchievementCount)
        return std::nullopt;
    ChallengeProgress state;
    state.day = r.u32().value_or(0);
    for (auto& count : state.challenges)
        count = r.u16().value_or(0);
    // Older stats files have shorter parallel arrays. Only the on-disk
    // version selects that layout. Network messages always carry every slot.
    for (std::size_t i = 0; i < achievements; ++i)
        state.achievements[i] = r.u16().value_or(0);
    for (std::size_t i = 0; i < achievements; ++i)
        state.earned[i] = r.u32().value_or(0);
    // A single short read poisons the reader for the entire block.
    if (!r.ok() || !valid_challenges(state))
        return std::nullopt;
    return state;
}

std::optional<ChallengeProgressMsg> read_challenge_progress(eng::ByteReader& r) {
    const auto state = read_challenge_state(r);
    const auto low = r.u32();
    const auto high = r.u32();
    if (!state || state->day == 0 || !low || !high || !r.finished())
        return std::nullopt;
    const auto completed = (static_cast<std::uint64_t>(*high) << 32) | *low;
    if ((completed & ~completed_challenges(*state)) != 0)
        return std::nullopt;
    const auto achievements = completed >> kChallengeCount;
    for (std::size_t i = 0; i < state->earned.size(); ++i) {
        if ((achievements & (std::uint64_t{1} << i)) && state->earned[i] != state->day)
            return std::nullopt;
    }
    return ChallengeProgressMsg{*state, completed};
}

std::optional<KillCamMsg> read_kill_cam(eng::ByteReader& r) {
    const auto killer = r.u8();
    const auto count = r.u8();
    if (!killer || (*killer >= kMaxPlayers && *killer != kNoPlayer) || !count ||
        *count > kKillCamSamples) {
        return std::nullopt;
    }
    KillCamMsg message;
    message.killer = *killer;
    message.samples.reserve(*count);
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto x = r.f32();
        const auto y = r.f32();
        const auto z = r.f32();
        const auto yaw = r.f32();
        const auto pitch = r.f32();
        // f32() already rejects non-finite values, which matters here because
        // these drive a camera transform: a NaN would not crash, it would
        // silently produce a black screen nobody could explain.
        if (!x || !y || !z || !yaw || !pitch) {
            return std::nullopt;
        }
        message.samples.push_back({{*x, *y, *z}, *yaw, *pitch});
    }
    if (!r.finished()) {
        return std::nullopt;
    }
    return message;
}

std::optional<HighlightMsg> read_highlight(eng::ByteReader& r) {
    const auto hero = r.u8();
    const auto score = r.u32();
    const auto duration = r.u16();
    const auto tracks = r.u8();
    if (!hero || *hero >= kMaxPlayers || !score || *score == 0 || !duration || *duration == 0 ||
        *duration > kHighlightMaxTicks || !tracks || *tracks == 0 || *tracks > kMaxPlayers) {
        return std::nullopt;
    }
    HighlightMsg m;
    m.hero = *hero;
    m.score = *score;
    m.duration_ticks = *duration;
    m.tracks.reserve(*tracks);
    std::array<bool, kMaxPlayers> seen{};
    for (std::uint8_t i = 0; i < *tracks; ++i) {
        const auto id = r.u8();
        const auto name = r.str(kMaxNameLength);
        const auto team = r.u8();
        const auto count = r.u8();
        if (!id || *id >= kMaxPlayers || seen[*id] || !name || !team || *team > 1 || !count ||
            *count == 0 || *count > kHighlightMaxSamples) {
            return std::nullopt;
        }
        seen[*id] = true;
        auto& track = m.tracks.emplace_back();
        track.id = *id;
        track.name = *name;
        track.team = static_cast<Team>(*team);
        track.samples.reserve(*count);
        for (std::uint8_t j = 0; j < *count; ++j) {
            const auto tick = r.u16();
            const auto position = read_position(r);
            const auto yaw = read_angle(r, Angle::Yaw);
            const auto pitch = read_angle(r, Angle::Pitch);
            const auto flags = r.u8();
            const auto slot = r.u8();
            if (!tick || *tick > *duration || (j && *tick <= track.samples.back().tick) ||
                !position || !yaw || !pitch || !flags || (*flags & ~kKnownPlayerFlags) != 0 ||
                !slot || *slot >= kMaxWeapons) {
                return std::nullopt;
            }
            track.samples.push_back({*tick, *position, *yaw, *pitch, *flags, *slot});
        }
    }
    const auto events = r.u8();
    if (!seen[*hero] || !events || *events > kHighlightMaxEvents) {
        return std::nullopt;
    }
    m.events.reserve(*events);
    for (std::uint8_t i = 0; i < *events; ++i) {
        const auto tick = r.u16();
        const auto actor = r.u8();
        const auto victim = r.u8();
        const auto slot = r.u8();
        const auto from = read_position(r);
        const auto to = read_position(r);
        const auto stab = r.u8();
        if (!tick || *tick > *duration || (i && *tick < m.events.back().tick) || !actor ||
            *actor >= kMaxPlayers || !seen[*actor] || !victim || *victim == *actor ||
            (*victim != kNoPlayer && (*victim >= kMaxPlayers || !seen[*victim])) || !slot ||
            *slot >= kMaxWeapons || !from || !to || !stab || *stab > 1 ||
            (*stab && (*slot != kKnifeSlot || *victim != kNoPlayer))) {
            return std::nullopt;
        }
        m.events.push_back({*tick, *actor, *victim, *slot, *from, *to, *stab != 0});
    }
    if (!r.finished())
        return std::nullopt;
    return m;
}

std::optional<MatchStateMsg> read_match_state(eng::ByteReader& r) {
    const auto phase = r.u8();
    const auto seconds = r.u16();
    const auto score_a = r.u16();
    const auto score_b = r.u16();
    const auto mode = read_mode(r);
    if (!phase || *phase > static_cast<std::uint8_t>(MatchPhase::Ended) || !seconds || !score_a ||
        !score_b || !mode || (*mode == MatchMode::Survival && *score_a > kMaxSurvivalWave) ||
        (*mode == MatchMode::Zombies && *score_a > kMaxZombieRound) || !r.finished()) {
        return std::nullopt;
    }
    const auto state = static_cast<MatchPhase>(*phase);
    if (*mode == MatchMode::Infected &&
        (*score_a + *score_b > kMaxPlayers ||
         (state == MatchPhase::Playing && *seconds > kInfectionTicks / 60))) {
        return std::nullopt;
    }
    if (*mode == MatchMode::Oitc &&
        (*score_a || *score_b || (state == MatchPhase::Playing && *seconds))) {
        return std::nullopt;
    }
    return MatchStateMsg{state, *seconds, *score_a, *score_b, *mode};
}

std::optional<MatchSummaryMsg> read_match_summary(eng::ByteReader& r) {
    const auto winner = r.u8();
    const auto count = r.u8();
    if (!winner || !valid_player_or_none(*winner) || !count || *count > kMaxPlayers) {
        return std::nullopt;
    }
    MatchSummaryMsg m;
    m.winner = *winner;
    std::array<bool, kMaxPlayers> seen{};
    std::array<bool, kMaxPlayers> qualified{};
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto id = r.u8();
        const auto name = r.str(kMaxNameLength);
        const auto team = r.u8();
        const auto kills = r.u16();
        const auto deaths = r.u16();
        const auto assists = r.u16();
        const auto damage = r.u32();
        const auto shots = r.u32();
        const auto hits = r.u32();
        const auto objectives = r.u16();
        const auto longest = r.u32();
        if (!id || *id >= kMaxPlayers || seen[*id] || !name || !team || *team > 1 || !kills ||
            !deaths || !assists || !damage || !shots || !hits || *hits > *shots || !objectives ||
            !longest) {
            return std::nullopt;
        }
        seen[*id] = true;
        qualified[*id] = *shots >= 20;
        m.rows.push_back({*id, *name, static_cast<Team>(*team), *kills, *deaths, *assists, *damage,
                          *shots, *hits, *objectives, *longest});
    }

    // In team modes the winning side may have no one left connected.
    const auto present = [&](std::uint8_t id) {
        return id == kNoPlayer || (id < kMaxPlayers && seen[id]);
    };
    const auto damage_id = r.u8();
    const auto accuracy_id = r.u8();
    const auto objective_id = r.u8();
    const auto complete = r.u8();
    const auto escaped = r.u16();
    if (!complete || *complete > 1 || !escaped || (*escaped && !*complete))
        return std::nullopt;
    m.exfil_complete = *complete != 0;
    if (m.exfil_complete) {
        std::uint16_t eligible = 0;
        for (const auto& row : m.rows)
            if (row.team == Team::A)
                eligible |= bit(row.id);
        if (*winner != static_cast<std::uint8_t>(*escaped ? Team::A : Team::B) ||
            (*escaped & ~eligible) || std::popcount(*escaped) > kMaxZombiePlayers)
            return std::nullopt;
        m.escaped_mask = *escaped;
    }
    if ((*winner > 1 && !present(*winner)) || !damage_id || !present(*damage_id) || !accuracy_id ||
        !present(*accuracy_id) || (*accuracy_id != kNoPlayer && !qualified[*accuracy_id]) ||
        !objective_id || !present(*objective_id) || !r.finished()) {
        return std::nullopt;
    }
    m.most_damage = *damage_id;
    m.best_accuracy = *accuracy_id;
    m.most_objectives = *objective_id;
    return m;
}

std::optional<VoteCastMsg> read_vote_cast(eng::ByteReader& r) {
    const auto index = r.u8();
    if (!index || *index >= 3 || !r.finished()) {
        return std::nullopt;
    }
    return VoteCastMsg{*index};
}

std::optional<VoteTallyMsg> read_vote_tally(eng::ByteReader& r) {
    const auto count = r.u8();
    if (!count || *count == 0 || *count > 3) {
        return std::nullopt;
    }
    VoteTallyMsg m;
    int total = 0;
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto map = r.str(64);
        const auto mode = read_mode(r);
        const auto votes = r.u8();
        if (!map || !mode || !votes || total + *votes > kMaxPlayers) {
            return std::nullopt;
        }
        for (const auto& previous : m.choices) {
            if (previous.map == *map && previous.mode == *mode) {
                return std::nullopt;
            }
        }
        total += *votes;
        m.choices.push_back({*map, *mode, *votes});
    }
    if (!r.finished()) {
        return std::nullopt;
    }
    return m;
}

std::optional<WeaponStatusMsg> read_weapon_status(eng::ByteReader& r) {
    return read_weapon_status_for_rules(r, {});
}

std::optional<WeaponStatusMsg> read_weapon_status_for_rules(eng::ByteReader& r,
                                                            const HouseRules& rules) {
    const auto ammo = r.u8();
    const auto reloading = r.u8();
    const auto slot = r.u8();
    const auto magazine = r.u8();
    const auto switching = r.u8();
    if (!ammo.has_value() || !reloading || *reloading > 1 || !slot || *slot >= kMaxWeapons ||
        !magazine.has_value() || !switching || *switching > 1) {
        return std::nullopt;
    }
    // r.finished() moved to the end when M55 appended two fields: checking it
    // here declared the message over while two bytes of it were still unread,
    // so every WeaponStatus failed to decode.
    const auto grenades = r.u8();
    const auto cooking = r.u8();
    if (!grenades || *grenades > 1 || !cooking || *cooking > 1) {
        return std::nullopt;
    }
    WeaponStatusMsg m{*ammo,           *reloading == 1, *slot,        *magazine,
                      *switching == 1, *grenades,       *cooking == 1};
    // The timers feed the client's own copy of the weapon tick, which a
    // hostile value would wedge rather than crash: a NaN cooldown is never
    // <= 0, so that gun would simply never fire again. f32() already refuses
    // non-finite values; the range check refuses the rest. A minute is far
    // past any real reload, raise or shot interval.
    constexpr float kMaxTimerSeconds = 60.0f;
    const auto valid_timer = [](const std::optional<float>& t) {
        return t && *t >= 0.0f && *t <= kMaxTimerSeconds;
    };
    const auto sequence = r.u32();
    const auto switch_remaining = r.f32();
    if (!sequence || !valid_timer(switch_remaining)) {
        return std::nullopt;
    }
    m.input_sequence = *sequence;
    m.switch_remaining_seconds = *switch_remaining;
    for (WeaponSlotStatus& weapon : m.weapons) {
        const auto slot_ammo = r.u8();
        const auto cooldown = r.f32();
        const auto reload = r.f32();
        const auto trigger = r.u8();
        if (!slot_ammo || !valid_timer(cooldown) || !valid_timer(reload) || !trigger ||
            *trigger > 1) {
            return std::nullopt;
        }
        weapon = {*slot_ammo, *cooldown, *reload, *trigger == 1};
    }
    const auto yaw = r.f32();
    const auto pitch = r.f32();
    const auto shots = r.u8();
    const auto idle = r.f32();
    const auto ads = r.f32();
    const auto tactical = read_grenade_kind(r);
    const auto quickdraw = r.u8();
    const auto owned = r.u8();
    const auto zombie_perks = r.u8();
    const auto upgrades = r.u8();
    const auto active_class = read_class(r);
    if (!active_class || !tactical || !yaw || std::abs(*yaw) > 1.0f || !pitch ||
        std::abs(*pitch) > 1.0f || !shots || *shots > 32 || !valid_timer(idle) || !ads ||
        *ads < 0.0f || *ads > 1.0f || !quickdraw || *quickdraw > 1 || !owned ||
        !valid_ownership(*owned, std::nullopt, rules) ||
        (!rules.grenades && (*grenades || *cooking || *tactical != GrenadeKind::Frag)) ||
        !owns_weapon(*owned, *slot) || !zombie_perks || !upgrades ||
        !valid_zombie_loadout(*zombie_perks, *upgrades, *owned) || !r.finished()) {
        return std::nullopt;
    }
    // Without a restricted list only Gun Game can omit the knife.
    if (rules.weapons == 0xff && !owns_weapon(*owned, kKnifeSlot) &&
        (*quickdraw || *grenades || *cooking || *tactical != GrenadeKind::Frag)) {
        return std::nullopt;
    }
    m.recoil = {*yaw, *pitch, *shots, *idle};
    m.ads_fraction = *ads;
    m.tactical = *tactical;
    m.quickdraw = *quickdraw == 1;
    m.owned = *owned;
    m.zombie_perks = *zombie_perks;
    m.upgrades = *upgrades;
    m.active_class = *active_class;
    return m;
}

std::optional<GrenadeStateMsg> read_grenade_state(eng::ByteReader& r) {
    const auto count = r.u8();
    if (!count || *count > GrenadeStateMsg::kMaxLive) {
        return std::nullopt;
    }
    GrenadeStateMsg m;
    m.grenades.reserve(*count);
    for (std::uint8_t i = 0; i < *count; ++i) {
        const auto id = r.u8();
        const auto thrower = r.u8();
        const auto position = read_position(r);
        const auto kind = read_grenade_kind(r);
        if (!id || !thrower || !valid_player_or_none(*thrower) || !position || !kind) {
            return std::nullopt;
        }
        m.grenades.push_back({*id, *thrower, *position, *kind});
    }
    if (!r.finished()) {
        return std::nullopt;
    }
    return m;
}

std::optional<GrenadeExplodedMsg> read_grenade_exploded(eng::ByteReader& r) {
    const auto id = r.u8();
    const auto thrower = r.u8();
    const auto position = read_position(r);
    const auto kind = read_grenade_kind(r);
    const auto tick = r.u32();
    if (!id || !thrower || !valid_player_or_none(*thrower) || !position || !kind || !tick ||
        !r.finished()) {
        return std::nullopt;
    }
    return GrenadeExplodedMsg{*id, *thrower, *position, *kind, *tick};
}

std::optional<RocketExplodedMsg> read_rocket_exploded(eng::ByteReader& r) {
    const auto shooter = r.u8();
    const auto sequence = r.u32();
    const auto position = read_position(r);
    const auto tick = r.u32();
    if (!shooter || *shooter >= kMaxPlayers || !sequence || !position || !tick || !r.finished()) {
        return std::nullopt;
    }
    return RocketExplodedMsg{*shooter, *sequence, *position, *tick};
}

std::optional<FlashedMsg> read_flashed(eng::ByteReader& r) {
    const auto intensity = r.f32();
    if (!intensity || *intensity < 0.0f || *intensity > 1.0f || !r.finished())
        return std::nullopt;
    return FlashedMsg{*intensity};
}

std::optional<RtcOfferMsg> read_rtc_offer(eng::ByteReader& r) {
    const auto sdp = r.long_str(kMaxSdpLength);
    if (!sdp || !r.finished()) {
        return std::nullopt;
    }
    return RtcOfferMsg{*sdp};
}

std::optional<RtcAnswerMsg> read_rtc_answer(eng::ByteReader& r) {
    const auto sdp = r.long_str(kMaxSdpLength);
    if (!sdp || !r.finished()) {
        return std::nullopt;
    }
    return RtcAnswerMsg{*sdp};
}

std::string sanitize_chat(std::string_view text) {
    std::string out;
    bool truncated = false;
    out.reserve(std::min(text.size(), kMaxChatLength));
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        // Drop C0 controls and DEL. Anything >= 0x80 is a UTF-8 continuation
        // or lead byte and is kept, so accented names and emoji survive; what
        // cannot survive is a newline forging a second chat line, a carriage
        // return overwriting one, a tab derailing alignment, or an ESC
        // rewriting the terminal of whoever is tailing the server log.
        if (byte < 0x20 || byte == 0x7F) {
            continue;
        }
        if (out.size() >= kMaxChatLength) {
            truncated = true;
            break;
        }
        out.push_back(c);
    }
    // Never end mid-character -- but ONLY when the cap actually cut something.
    // The first version of this trimmed trailing continuation bytes
    // unconditionally, which ate the last character of every accented word:
    // "cafe\u0301" ends in a legitimate continuation byte, and nothing was
    // truncated at all. Caught by a test, not by reading it.
    if (truncated && !out.empty()) {
        std::size_t lead = out.size();
        while (lead > 0 && (static_cast<unsigned char>(out[lead - 1]) & 0xC0) == 0x80) {
            --lead;
        }
        if (lead > 0) {
            const auto first = static_cast<unsigned char>(out[lead - 1]);
            std::size_t expected = 1;
            if ((first & 0xE0) == 0xC0) {
                expected = 2;
            } else if ((first & 0xF0) == 0xE0) {
                expected = 3;
            } else if ((first & 0xF8) == 0xF0) {
                expected = 4;
            }
            // Drop the sequence only if the cap left it incomplete.
            if (out.size() - (lead - 1) < expected) {
                out.resize(lead - 1);
            }
        }
    }

    // Trim surrounding spaces so "   " is not a message.
    const std::size_t first = out.find_first_not_of(' ');
    if (first == std::string::npos) {
        return {};
    }
    const std::size_t last = out.find_last_not_of(' ');
    return out.substr(first, last - first + 1);
}

std::optional<MapChangeMsg> read_map_change(eng::ByteReader& r) {
    // Same 64-byte cap as ServerWelcome's map: this is the same kind of value
    // arriving by a different route, and the client hands it to the asset
    // loader either way.
    const auto map = r.str(64);
    if (!map || !r.finished()) {
        return std::nullopt;
    }
    return MapChangeMsg{*map};
}

std::optional<ChatSendMsg> read_chat_send(eng::ByteReader& r) {
    const auto text = r.str(kMaxChatLength);
    if (!text || !r.finished()) {
        return std::nullopt;
    }
    return ChatSendMsg{*text};
}

std::optional<ChatMessageMsg> read_chat_message(eng::ByteReader& r) {
    const auto sender = r.u8();
    const auto text = r.str(kMaxChatLength);
    if (!sender || (*sender >= kMaxPlayers && *sender != kNoPlayer) || !text || !r.finished()) {
        return std::nullopt;
    }
    return ChatMessageMsg{*sender, *text};
}

std::optional<PingRequestMsg> read_ping_request(eng::ByteReader& r) {
    const auto callout = read_callout(r);
    if (!callout || !r.finished()) {
        return std::nullopt;
    }
    return PingRequestMsg{*callout};
}

std::optional<PingMsg> read_ping(eng::ByteReader& r) {
    const auto player = r.u8();
    const auto callout = read_callout(r);
    const auto kind = r.u8();
    const auto position = read_position(r);
    if (!player || *player >= kMaxPlayers || !callout || !kind ||
        *kind > static_cast<std::uint8_t>(PingKind::Objective) || !position || !r.finished()) {
        return std::nullopt;
    }
    return PingMsg{*player, *callout, static_cast<PingKind>(*kind), *position};
}

std::optional<VoiceFrameMsg> read_voice_frame(eng::ByteReader& r) {
    const auto id = r.u8();
    const auto sequence = r.u16();
    const auto length = r.u8();
    if (!id || (*id != kNoPlayer && *id >= kMaxPlayers) || !sequence || !length || *length == 0 ||
        *length > kMaxVoiceBytes || r.remaining() != *length) {
        return std::nullopt;
    }
    VoiceFrameMsg frame{*id, *sequence, {}};
    frame.opus.reserve(*length);
    for (std::size_t i = 0; i < *length; ++i) {
        const auto byte = r.u8();
        if (!byte)
            return std::nullopt;
        frame.opus.push_back(*byte);
    }
    return frame;
}

std::optional<VoiceMuteMsg> read_voice_mute(eng::ByteReader& r) {
    const auto id = r.u8();
    const auto muted = r.u8();
    if (!id || *id >= kMaxPlayers || !muted || *muted > 1 || !r.finished()) {
        return std::nullopt;
    }
    return VoiceMuteMsg{*id, *muted != 0};
}

std::optional<RtcCandidateMsg> read_rtc_candidate(eng::ByteReader& r) {
    const auto candidate = r.long_str(kMaxCandidateLength);
    const auto mid = r.str(kMaxMidLength);
    if (!candidate || !mid || !r.finished()) {
        return std::nullopt;
    }
    return RtcCandidateMsg{*candidate, *mid};
}

}  // namespace game
