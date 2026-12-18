#include "game/shared/objectives.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace game {
namespace {

constexpr float kTouch = 1.35f;

struct Occupancy {
    std::array<std::uint16_t, 2> counts{};
    std::uint8_t actor = kNoPlayer;

    bool contested() const { return counts[0] > 0 && counts[1] > 0; }
    std::uint8_t holder() const {
        if (actor == kNoPlayer || contested())
            return kNoPlayer;
        return counts[0] > 0 ? 0 : 1;
    }
};

Occupancy occupants(const Contestants& players, const PointState& zone) {
    Occupancy result;
    for (std::uint8_t id = 0; id < players.size(); ++id) {
        const auto& p = players[id];
        if (p.alive && in_zone(p.position, zone)) {
            ++result.counts[static_cast<std::size_t>(p.team)];
            if (result.actor == kNoPlayer)
                result.actor = id;
        }
    }
    return result;
}

}  // namespace

bool in_zone(glm::vec3 position, const PointState& zone) {
    return glm::distance(position, zone.position) <= kPointRadius;
}

void equip_rung(Loadout& loadout, const Arsenal& arsenal, std::uint8_t rung) {
    const auto slot = kGunLadder[rung];
    loadout.owned = static_cast<std::uint8_t>(1u << slot);
    loadout.quickdraw = false;
    reset_loadout(loadout, arsenal);
    loadout.slot = slot;
}

bool gun_game_kill(std::uint8_t& killer_rung, std::uint8_t& victim_rung, std::uint8_t weapon) {
    // A rocket can hit a second target after the shooter has moved on.
    if (weapon != kGunLadder[killer_rung])
        return false;
    if (weapon == kKnifeSlot) {
        if (victim_rung > 0)
            --victim_rung;
        return true;
    }
    ++killer_rung;
    return false;
}

std::string_view match_mode_name(MatchMode mode) {
    switch (mode) {
        case MatchMode::Ffa:
            return "ffa";
        case MatchMode::Tdm:
            return "tdm";
        case MatchMode::Ctf:
            return "ctf";
        case MatchMode::Domination:
            return "domination";
        case MatchMode::Search:
            return "search";
        case MatchMode::GunGame:
            return "gungame";
        case MatchMode::KillConfirmed:
            return "killconfirmed";
        case MatchMode::Hardpoint:
            return "hardpoint";
        case MatchMode::Survival:
            return "survival";
        case MatchMode::Infected:
            return "infected";
        case MatchMode::Oitc:
            return "oitc";
        case MatchMode::Duel:
            return "duel";
        case MatchMode::Zombies:
            return "zombies";
    }
    return "unknown";
}

std::optional<MatchMode> match_mode_from_name(std::string_view name) {
    if (name == "survival")
        return MatchMode::Survival;
    if (name == "search" || name == "snd")
        return MatchMode::Search;
    if (name == "ffa")
        return MatchMode::Ffa;
    if (name == "tdm")
        return MatchMode::Tdm;
    if (name == "ctf")
        return MatchMode::Ctf;
    if (name == "domination" || name == "dom")
        return MatchMode::Domination;
    if (name == "gungame")
        return MatchMode::GunGame;
    if (name == "killconfirmed" || name == "kc")
        return MatchMode::KillConfirmed;
    if (name == "hardpoint" || name == "hp")
        return MatchMode::Hardpoint;
    if (name == "infected")
        return MatchMode::Infected;
    if (name == "oitc")
        return MatchMode::Oitc;
    if (name == "duel" || name == "1v1")
        return MatchMode::Duel;
    if (name == "zombies")
        return MatchMode::Zombies;
    return std::nullopt;
}

void Objectives::reset(MatchMode mode, const ObjectiveLayout& markers) {
    *this = {};
    layout = markers;
    state.mode = mode;
    for (std::size_t i = 0; i < state.flags.size(); ++i)
        state.flags[i].position = layout.bases[i];
    for (std::size_t i = 0; i < state.points.size(); ++i)
        state.points[i].position = layout.points[i];
    if (mode == MatchMode::Hardpoint && !layout.hills.empty()) {
        state.hill.position = layout.hills.front();
        state.hill_ticks = kHillTicks;
    }
}

bool Objectives::won() const {
    const auto best = std::max(scores[0], scores[1]);
    return (state.mode == MatchMode::Ctf && best >= 3) ||
           (state.mode == MatchMode::Domination && best >= 200) ||
           (state.mode == MatchMode::KillConfirmed && best >= kConfirmGoal) ||
           (state.mode == MatchMode::Hardpoint && best >= kHardpointGoal);
}

void Objectives::drop_tag(Team victim, glm::vec3 position) {
    if (state.tags.size() == kMaxTags)
        state.tags.erase(state.tags.begin());
    state.tags.push_back({victim, position, kTagLifetimeTicks});
}

std::optional<ObjectiveEventMsg> Objectives::drop(std::uint8_t id, glm::vec3 position) {
    for (std::uint8_t i = 0; i < state.flags.size(); ++i) {
        auto& flag = state.flags[i];
        if (flag.status == FlagStatus::Carried && flag.carrier == id) {
            flag = {FlagStatus::Dropped, kNoPlayer, position, kFlagReturnTicks};
            return ObjectiveEventMsg{ObjectiveKind::Dropped, i, id,
                                     other_team(static_cast<Team>(i))};
        }
    }
    return std::nullopt;
}

std::vector<ObjectiveEventMsg> Objectives::advance(const Contestants& players) {
    std::vector<ObjectiveEventMsg> events;
    if (state.mode == MatchMode::Ctf) {
        for (std::uint8_t i = 0; i < state.flags.size(); ++i) {
            auto& flag = state.flags[i];
            const Team team = static_cast<Team>(i);
            if (flag.status == FlagStatus::Carried) {
                const auto& carrier = players[flag.carrier];
                if (carrier.alive) {
                    flag.position = carrier.position;
                } else {
                    events.push_back(*drop(flag.carrier, carrier.position));
                }
                continue;
            }
            if (flag.status == FlagStatus::Dropped) {
                std::uint8_t friendly = kNoPlayer;
                for (std::uint8_t id = 0; id < players.size(); ++id) {
                    const auto& p = players[id];
                    if (p.alive && p.team == team &&
                        glm::distance(p.position, flag.position) <= kTouch) {
                        friendly = id;
                        break;
                    }
                }
                if (--flag.return_ticks == 0 || friendly != kNoPlayer ||
                    flag.position.y < layout.kill_height) {
                    flag = {FlagStatus::Home, kNoPlayer, layout.bases[i]};
                    events.push_back({ObjectiveKind::Returned, i, friendly, team});
                    continue;
                }
            }
            for (std::uint8_t id = 0; id < players.size(); ++id) {
                const auto& p = players[id];
                if (p.alive && p.team != team &&
                    glm::distance(p.position, flag.position) <= kTouch) {
                    flag = {FlagStatus::Carried, id, p.position};
                    events.push_back({ObjectiveKind::Taken, i, id, p.team});
                    break;
                }
            }
        }
        // Decide captures only after BOTH bases have resolved touches.
        for (std::uint8_t i = 0; i < state.flags.size(); ++i) {
            auto& flag = state.flags[i];
            const auto home = 1u - i;
            if (flag.status == FlagStatus::Carried &&
                state.flags[home].status == FlagStatus::Home &&
                glm::distance(flag.position, layout.bases[home]) <= kTouch) {
                ++scores[home];
                events.push_back(
                    {ObjectiveKind::Captured, i, flag.carrier, static_cast<Team>(home)});
                flag = {FlagStatus::Home, kNoPlayer, layout.bases[i]};
            }
        }
    } else if (state.mode == MatchMode::Domination) {
        for (std::uint8_t i = 0; i < state.points.size(); ++i) {
            auto& point = state.points[i];
            if (point.owner != kNoPlayer && ++held_ticks[i] == 60) {
                held_ticks[i] = 0;
                if (scores[point.owner] < 200) {
                    ++scores[point.owner];
                }
            }
            const auto zone = occupants(players, point);
            point.contested = zone.contested();
            if (point.contested)
                continue;
            const auto side = zone.holder();
            if (side == kNoPlayer || side == point.owner) {
                point.progress = 0;
                point.capturing = kNoPlayer;
                continue;
            }
            if (side != point.capturing)
                point.progress = 0;
            point.capturing = side;
            point.progress += zone.counts[side];
            if (point.progress >= kPointCaptureTicks) {
                point.owner = side;
                point.progress = 0;
                point.capturing = kNoPlayer;
                held_ticks[i] = 0;
                events.push_back(
                    {ObjectiveKind::PointCaptured, i, zone.actor, static_cast<Team>(side)});
            }
        }
    } else if (state.mode == MatchMode::KillConfirmed) {
        // Oldest tag first, then slot order. Even two teams on match point
        // collecting in the same tick produce exactly one winner.
        for (auto& tag : state.tags) {
            if (won())
                break;
            --tag.ticks;
            for (std::uint8_t id = 0; id < players.size(); ++id) {
                const auto& p = players[id];
                if (!p.alive || glm::distance(p.position, tag.position) > kTouch)
                    continue;
                const bool confirm = p.team != tag.team;
                if (confirm)
                    ++scores[static_cast<std::size_t>(p.team)];
                events.push_back({confirm ? ObjectiveKind::Confirmed : ObjectiveKind::Denied,
                                  static_cast<std::uint8_t>(tag.team), id, p.team});
                tag.ticks = 0;
                break;
            }
        }
        std::erase_if(state.tags, [](const KillTag& tag) { return tag.ticks == 0; });
    } else if (state.mode == MatchMode::Hardpoint && !layout.hills.empty()) {
        const auto zone = occupants(players, state.hill);
        state.hill.contested = zone.contested();
        const auto side = zone.holder();
        state.hill.owner = side;
        // Fractional seconds belong to the team. Neither a contest nor a
        // change of control can let an opponent cash in the previous ticks.
        if (side != kNoPlayer && ++held_ticks[side] == 60) {
            held_ticks[side] = 0;
            ++scores[side];
        }
        if (--state.hill_ticks == kHillWarningTicks) {
            state.next_hill = layout.hills[(state.hill_index + 1u) % layout.hills.size()];
        } else if (state.hill_ticks == 0) {
            state.hill_index =
                static_cast<std::uint8_t>((state.hill_index + 1u) % layout.hills.size());
            state.hill = PointState{state.next_hill};
            state.next_hill = {};
            state.hill_ticks = kHillTicks;
            events.push_back({ObjectiveKind::HillChanged, state.hill_index});
        }
    }
    return events;
}
}  // namespace game
