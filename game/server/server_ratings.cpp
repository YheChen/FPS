#include "game/server/server_game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "engine/net/byte_buffer.h"

namespace game {

SkillRating ServerGame::skill_of(std::string_view profile) const {
    if (stats_ && !profile.empty())
        if (const auto* record = stats_->find_profile(profile))
            return record->rating;
    return {};
}

Team ServerGame::split_teams(eng::IServerTransport& net, std::uint8_t joining,
                             std::string_view profile) {
    // A player changing sides may leave a teammate's visibility set
    // immediately. Update the scoreboard even without a new snapshot row.
    const auto move_side = [&](std::uint8_t id, Team side) {
        auto& p = *players_[id];
        if (p.team == side)
            return;
        p.team = side;
        eng::ByteWriter writer;
        write(writer, PlayerJoined{id, p.name, p.team, p.is_bot, p.peer});
        for (const auto& peer : players_)
            if (peer && !peer->is_bot)
                net.send(peer->peer, writer.data(), eng::NetChannel::Reliable, true);
    };
    if (replay_sides_) {
        const auto side = [&](std::uint8_t id) {
            return (*replay_sides_ & (1u << id)) ? Team::A : Team::B;
        };
        if (phase_ == MatchPhase::Warmup)
            for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
                if (players_[id])
                    move_side(id, side(id));
        return joining == kNoPlayer ? Team::A : side(joining);
    }
    std::array<int, 2> count{}, humans{};
    std::array<double, 2> sum{};
    const auto add = [&](Team side, double mean) {
        const auto i = static_cast<std::size_t>(side);
        ++count[i];
        ++humans[i];
        sum[i] += mean;
    };
    const auto average = [&](std::size_t i) {
        return humans[i] == 0 ? SkillRating{}.mean : sum[i] / humans[i];
    };
    // Lock existing sides after warmup. Prefer an even headcount, then
    // minimize the gap between human averages with the new player included.
    if (joining != kNoPlayer && phase_ != MatchPhase::Warmup) {
        for (const auto& player : players_) {
            if (!player)
                continue;
            if (player->is_bot)
                ++count[static_cast<std::size_t>(player->team)];
            else
                add(player->team, skill_of(player->profile).mean);
        }
        if (count[0] != count[1])
            return count[0] < count[1] ? Team::A : Team::B;
        if (humans[0] != humans[1])
            return humans[0] < humans[1] ? Team::A : Team::B;
        const double mean = skill_of(profile).mean;
        const auto gap = [&](std::size_t i) {
            return std::abs((sum[i] + mean) / (humans[i] + 1) - average(1 - i));
        };
        return gap(0) <= gap(1) ? Team::A : Team::B;
    }

    std::vector<SkillRating> roster;
    std::vector<std::uint8_t> slots;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (id == joining || (players_[id] && !players_[id]->is_bot)) {
            roster.push_back(id == joining ? skill_of(profile) : skill_of(players_[id]->profile));
            slots.push_back(id);
        }
    }
    const auto mask = balanced_split(roster);
    Team incoming = Team::A;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const Team side = slots.size() == 1 || (mask & (1u << i)) ? Team::A : Team::B;
        add(side, roster[i].mean);
        if (slots[i] == joining)
            incoming = side;
        else
            move_side(slots[i], side);
    }
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        auto& player = players_[id];
        if (player && player->is_bot) {
            const bool first =
                count[0] == count[1] ? average(0) <= average(1) : count[0] < count[1];
            move_side(id, first ? Team::A : Team::B);
            ++count[static_cast<std::size_t>(player->team)];
        }
    }
    return incoming;
}

void ServerGame::track_entrants() {
    if (!stats_ || phase_ != MatchPhase::Playing || mode() == MatchMode::Survival ||
        party_mode(mode()))
        return;
    const auto humans = std::count_if(players_.begin(), players_.end(),
                                      [](const auto& p) { return p && !p->is_bot; });
    if (humans < 4)
        return;
    // Keep at most one opponent per seat. A replacement can't turn a
    // previously settled loss into a second result for the same profile.
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& p = players_[id];
        if (!p || p->is_bot || (entrants_[id] && entrants_[id]->id == id))
            continue;
        entrants_[id] = Entrant{p->name, p->profile, skill_of(p->profile), p->team, id};
    }
}

void ServerGame::rate_entrant(const Entrant& entrant, bool left) {
    if (!stats_ || entrant.profile.empty() || forfeits_.contains(entrant.profile) ||
        forfeits_.size() >= kMaxStatsRecords)
        return;
    const auto placement = [&](std::uint8_t id) -> int {
        if (id == kNoPlayer || !players_[id])
            return -1;
        if (mode() == MatchMode::GunGame)
            return gun_winner_ == id ? static_cast<int>(kMaxWeapons) + 1
                                     : objectives_.state.rungs[id];
        return players_[id]->stats.kills;
    };
    std::vector<SkillRating> own, other;
    std::vector<double> results;
    const bool solo = free_for_all(mode());
    for (const auto& entry : entrants_) {
        if (!entry)
            continue;
        if (solo) {
            if (&*entry == &entrant)
                continue;
            const auto ours = placement(entrant.id);
            const auto theirs = placement(entry->id);
            results.push_back(left || ours < theirs ? 0.0 : ours == theirs ? 0.5 : 1.0);
            other.push_back(entry->skill);
        } else {
            (entry->team == entrant.team ? own : other).push_back(entry->skill);
        }
    }
    const double result = left                                                         ? 0.0
                          : summary_.winner == kNoPlayer                               ? 0.5
                          : summary_.winner == static_cast<std::uint8_t>(entrant.team) ? 1.0
                                                                                       : 0.0;
    const auto next = solo ? rate_ffa(entrant.skill, other, results)
                           : rate_team(entrant.skill, own, other, result);
    stats_->record_rating(entrant.name, entrant.profile, next);
}

void ServerGame::forfeit(std::uint8_t id) {
    auto& entry = entrants_[id];
    if (!entry || entry->id == kNoPlayer)
        return;
    rate_entrant(*entry, true);
    entry->id = kNoPlayer;
    if (!entry->profile.empty() && forfeits_.size() < kMaxStatsRecords) {
        forfeits_.insert(entry->profile);
        save_stats();
    }
}

void ServerGame::forfeit_absentees() {
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (held_[id].saved)
            forfeit(id);
}
}  // namespace game
