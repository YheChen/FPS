#include "game/server/spectator_stream.h"
#include "game/shared/challenges.h"

#include <cstdint>
#include <utility>

#include "engine/net/byte_buffer.h"
#include "game/server/server_game.h"

namespace game {
namespace {
template <typename T>
std::vector<std::uint8_t> encode_observer(const T& message) {
    eng::ByteWriter w;
    write(w, message);
    return {w.data().begin(), w.data().end()};
}
}  // namespace

void ServerGame::observe(const std::vector<std::uint8_t>& data) {
    // Bound bursts independently of the number of players or spectators.
    if (watchable_ && observer_events_.size() < 256)
        observer_events_.push_back(data);
}

void SpectatorStream::tick(const std::set<std::uint32_t>& spectators, ServerGame& game,
                           eng::IServerTransport& net) {
    game.watchable_ = true;
    const auto now = ++elapsed_;  // The broadcast delay keeps running through pauses.
    if (!game.observer_events_.empty() || !game.observer_snapshot_.empty()) {
        auto& batch = queue_.emplace_back(Batch{now, std::exchange(game.observer_events_, {}), {}});
        if (!game.observer_snapshot_.empty()) {
            auto& frame = batch.frame.emplace();
            frame.tick = game.current_tick();
            if (competition_)
                frame.competition = encode_observer(*competition_);
            frame.map = game.map_name();
            frame.mode = game.mode();
            frame.snapshot = std::exchange(game.observer_snapshot_, {});
            frame.grenades = std::exchange(game.observer_grenades_, {});
            frame.match = encode_observer(game.match_state());
            if (game.phase_ == MatchPhase::Ended)
                frame.summary = encode_observer(game.summary_);
            for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
                if (const auto& p = game.players_[id]) {
                    frame.names[id] =
                        encode_observer(PlayerJoined{id, p->name, p->team, p->is_bot});
                    if (game.stats_ && !p->profile.empty()) {
                        if (const auto* row = game.stats_->find_profile(p->profile))
                            frame.profiles[id] = encode_observer(ProfileProgressMsg{
                                id, row->xp, false, row->best_wave, rank_tier(row->rating),
                                challenge_badge(row->challenges)});
                    }
                    frame.scores[id] =
                        encode_observer(ScoreUpdateMsg{id, p->stats.kills, p->stats.deaths});
                }
            }
        }
    }

    const auto present = [&](std::uint32_t peer, const Frame& frame, const Frame* previous) {
        const auto reliable = [&](const Packet& bytes) {
            if (!bytes.empty())
                net.send(peer, bytes, eng::NetChannel::Reliable, true);
        };
        if (previous && previous->map != frame.map)
            reliable(encode_observer(MapChangeMsg{frame.map}));
        if (!previous || previous->competition != frame.competition)
            reliable(frame.competition);
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!previous || previous->names[id] != frame.names[id]) {
                if (previous && !previous->names[id].empty())
                    reliable(encode_observer(PlayerLeft{id}));
                reliable(frame.names[id]);
                reliable(frame.scores[id]);
            } else if (previous->scores[id] != frame.scores[id]) {
                reliable(frame.scores[id]);
            }
            if (!previous || previous->profiles[id] != frame.profiles[id] ||
                previous->names[id] != frame.names[id])
                reliable(frame.profiles[id]);
        }
        if (!previous || previous->match != frame.match)
            reliable(frame.match);
        if (!previous || previous->summary != frame.summary)
            reliable(frame.summary);
        if (!frame.grenades.empty())
            net.send(peer, frame.grenades, eng::NetChannel::Sequenced, false);
        net.send(peer, frame.snapshot, eng::NetChannel::Sequenced, false);
    };

    for (auto peer : spectators) {
        if (!welcomed_.insert(peer).second)
            continue;
        // Before the first delayed frame, load just the geometry. The
        // simulation clock, scores and even names must remain behind.
        ServerWelcome welcome;
        welcome.player_id = kNoPlayer;
        // A rotation can change the mode while viewers are still on the old map.
        welcome.mode = displayed_ ? displayed_->mode : game.mode();
        welcome.rules = game.rules();
        welcome.map = displayed_ ? displayed_->map : game.map_name();
        welcome.server_tick = displayed_ && displayed_->tick ? displayed_->tick - 1 : 0;
        net.send(peer, encode_observer(welcome), eng::NetChannel::Reliable, true);
        if (displayed_)
            present(peer, *displayed_, nullptr);
    }
    while (!queue_.empty() && now - queue_.front().tick >= kDelay) {
        auto& ready = queue_.front();
        for (auto peer : spectators) {
            for (const auto& packet : ready.events)
                net.send(peer, packet, eng::NetChannel::Reliable, true);
            if (ready.frame)
                present(peer, *ready.frame, displayed_ ? &*displayed_ : nullptr);
        }
        if (ready.frame)
            displayed_ = std::move(ready.frame);
        queue_.pop_front();
    }
}
}  // namespace game
