#include "game/shared/objectives.h"

#include <algorithm>

namespace game {

ObjectiveLayout objective_layout(std::string_view map) {
    if (map.ends_with("arena02.glb")) {
        return {{{{-20, 1.5f, 0}, {20, 1.5f, 0}}}, {{{-16, 1.5f, -6}, {0, 0, 5}, {16, 1.5f, 6}}}};
    }
    return {{{{-18, 0, 0}, {18, 0, 0}}}, {{{-12, 0, -10}, {0, 1.5f, 0}, {12, 0, 10}}}};
}

std::optional<MatchMode> match_mode_from_name(std::string_view name) {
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
    return std::nullopt;
}

void Objectives::reset(MatchMode mode, std::string_view map) {
    *this = {};
    layout = objective_layout(map);
    state.mode = mode;
    for (std::size_t i = 0; i < state.flags.size(); ++i)
        state.flags[i].position = layout.bases[i];
    for (std::size_t i = 0; i < state.points.size(); ++i)
        state.points[i].position = layout.points[i];
}

bool Objectives::won() const {
    const auto best = std::max(scores[0], scores[1]);
    return (state.mode == MatchMode::Ctf && best >= 3) ||
           (state.mode == MatchMode::Domination && best >= 200);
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
        constexpr float touch = 1.35f;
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
                        glm::distance(p.position, flag.position) <= touch) {
                        friendly = id;
                        break;
                    }
                }
                if (--flag.return_ticks == 0 || friendly != kNoPlayer || flag.position.y < -20.0f) {
                    flag = {FlagStatus::Home, kNoPlayer, layout.bases[i]};
                    events.push_back({ObjectiveKind::Returned, i, friendly, team});
                    continue;
                }
            }
            for (std::uint8_t id = 0; id < players.size(); ++id) {
                const auto& p = players[id];
                if (p.alive && p.team != team &&
                    glm::distance(p.position, flag.position) <= touch) {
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
                glm::distance(flag.position, layout.bases[home]) <= touch) {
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
            std::array<std::uint16_t, 2> counts{};
            std::uint8_t actor = kNoPlayer;
            for (std::uint8_t id = 0; id < players.size(); ++id) {
                const auto& p = players[id];
                if (p.alive && glm::distance(p.position, point.position) <= 3.0f) {
                    ++counts[static_cast<std::size_t>(p.team)];
                    if (actor == kNoPlayer)
                        actor = id;
                }
            }
            point.contested = counts[0] > 0 && counts[1] > 0;
            if (point.contested)
                continue;
            const std::uint8_t side = counts[0] > 0 ? 0 : 1;
            if (actor == kNoPlayer || side == point.owner) {
                point.progress = 0;
                point.capturing = kNoPlayer;
                continue;
            }
            if (side != point.capturing)
                point.progress = 0;
            point.capturing = side;
            point.progress += counts[side];
            if (point.progress >= kPointCaptureTicks) {
                point.owner = side;
                point.progress = 0;
                point.capturing = kNoPlayer;
                held_ticks[i] = 0;
                events.push_back({ObjectiveKind::PointCaptured, i, actor, static_cast<Team>(side)});
            }
        }
    }
    return events;
}
}  // namespace game
