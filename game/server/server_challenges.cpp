#include "game/server/server_game.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <limits>

#include "engine/net/byte_buffer.h"
#include "game/shared/challenges.h"
#include "game/shared/profile.h"
#include "game/shared/weapon.h"

namespace game {

std::uint32_t ServerGame::utc_day() {
    using namespace std::chrono;
    const std::int64_t day = floor<days>(system_clock::now()).time_since_epoch().count();
    return day > 0 && day <= kLastChallengeDay ? static_cast<std::uint32_t>(day) : 0;
}

void ServerGame::set_stats(StatsStore* store) {
    // Practice matches can never earn career progress, ratings or challenges,
    // even if a caller accidentally supplies a public store.
    stats_ = rules_ == HouseRules{} ? store : nullptr;
    challenge_day_ = stats_ ? utc_day() : 0;
}

void ServerGame::send_challenges(std::uint8_t id, eng::IServerTransport& net,
                                 std::uint64_t completed) const {
    if (!stats_ || !challenge_day_ || !players_[id] || players_[id]->profile.empty())
        return;
    const auto& player = *players_[id];
    const auto* row = stats_->find_profile(player.profile);
    auto progress = row ? row->challenges : ChallengeProgress{};
    // Show a fresh rotation even before a new profile has any stats.
    rotate_challenges(progress, challenge_day_);
    eng::ByteWriter writer;
    write(writer, ChallengeProgressMsg{progress, completed});
    net.send(player.peer, writer.data(), eng::NetChannel::Reliable, true);
}

void ServerGame::refresh_challenges(std::uint32_t day, eng::IServerTransport& net) {
    if (!stats_ || !day || day > kLastChallengeDay || day == challenge_day_)
        return;
    challenge_day_ = day;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        send_challenges(id, net);
}

bool ServerGame::counts_for_challenges(std::uint8_t id) const {
    // The router only installs a stats store in public rooms.
    if (!stats_ || replaying_ || !challenge_day_ || phase_ == MatchPhase::Warmup ||
        id >= kMaxPlayers || !players_[id] || players_[id]->profile.empty() ||
        players_[id]->observing || players_[id]->is_bot)
        return false;
    return std::count_if(players_.begin(), players_.end(), [](const auto& player) {
               return player && !player->is_bot && !player->observing;
           }) >= 2;
}

void ServerGame::challenge_event(std::uint8_t id, eng::IServerTransport& net,
                                 std::initializer_list<Credit> credits) {
    if (!counts_for_challenges(id))
        return;
    const auto& player = *players_[id];
    const auto* row = stats_->find_profile(player.profile);
    auto progress = row ? row->challenges : ChallengeProgress{};
    if (progress.day > challenge_day_)
        return;  // A backward clock correction cannot reopen an old payout.
    rotate_challenges(progress, challenge_day_);
    const auto before = progress;
    const auto level = profile_level(row ? row->xp : 0u);
    ChallengeReward reward;
    for (const auto credit : credits) {
        if (!credit.amount)
            continue;
        const auto delta = credit_challenges(progress, credit.metric, credit.amount);
        reward.xp += delta.xp;
        reward.completed |= delta.completed;
    }
    if (progress == before)
        return;
    stats_->apply_challenges(player.name, player.profile, progress, reward.xp);
    const auto* updated = stats_->find_profile(player.profile);
    if (!updated || updated->challenges != progress)
        return;
    send_challenges(id, net, reward.completed);
    if (reward.completed) {
        eng::ByteWriter writer;
        write(writer, ProfileProgressMsg{id, updated->xp, profile_level(updated->xp) > level,
                                         updated->best_wave, rank_tier(updated->rating),
                                         challenge_badge(progress)});
        broadcast_reliable({writer.data().begin(), writer.data().end()}, net);
    }
}

void ServerGame::challenge_kill(std::uint8_t id, KillSource source, std::uint8_t weapon,
                                bool headshot, eng::IServerTransport& net) {
    if (!counts_for_challenges(id))
        return;
    auto& killer = *players_[id];
    killer.human_kill = true;
    bool triple = false;
    if (killer.alive) {
        if (killer.human_streak < std::numeric_limits<std::uint16_t>::max())
            ++killer.human_streak;
        triple = killer.recent_kills[0] && tick_ - killer.recent_kills[0] <= 5 * 60;
        killer.recent_kills = {killer.recent_kills[1], tick_};
    }
    // One progress packet per kill, even if the same shot finishes several goals.
    constexpr std::array slots{Metric::RifleKill,  Metric::SmgKill,   Metric::ShotgunKill,
                               Metric::SniperKill, Metric::KnifeKill, Metric::PistolKill,
                               Metric::LmgKill,    Metric::RocketKill};
    static_assert(slots.size() == kMaxWeapons);
    Credit cause{Metric::Kill, 0};
    if (source == KillSource::Weapon && weapon < slots.size())
        cause = {slots[weapon]};
    else if (source == KillSource::Rocket)
        cause = {Metric::RocketKill};
    else if (source == KillSource::Grenade)
        cause = {Metric::GrenadeKill};
    challenge_event(id, net,
                    {{Metric::Kill},
                     cause,
                     {Metric::HeadshotKill, static_cast<std::uint16_t>(headshot)},
                     {Metric::Streak, killer.human_streak},
                     {Metric::TripleKill, static_cast<std::uint16_t>(triple)}});
}
}  // namespace game
