#include "game/server/match_replay.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "engine/core/sha1.h"
#include "game/shared/lift_motion.h"

namespace game {
MatchReplay::MatchReplay(const MapGeometry& map, const Replay& replay)
    : map_(map), replay_(replay) {
    restart();
}

void MatchReplay::restart() {
    next_ = 0;
    pair_ = eng::make_loopback();
    game_ = std::make_unique<ServerGame>(map_, replay_.arsenal, replay_.warmup, replay_.rules);
    auto& g = *game_;
    g.replaying_ = true;
    g.replay_first_tick_ = replay_.restarted;
    g.tick_ = replay_.start_tick;
    sync_lifts(g.world_, g.markers_.traversal, g.tick_);
    if (valid_door_mask(replay_.open_doors, g.markers_.traversal.doors.size()))
        g.set_open_doors(replay_.open_doors);
    g.overtime_ = replay_.overtime;
    g.next_spawn_ = replay_.next_spawn;
    g.zombie_start_round_ = replay_.zombie_round;
    g.zombie_crowd_ = replay_.zombie_crowd;
    g.set_bot_config(replay_.bots);
    if (g.mode() == MatchMode::Zombies)
        g.allow_zombie_teammates();  // Reapply recorded add_bot events.
    for (const auto& seat : replay_.players) {
        auto& p = g.players_[seat.id].emplace(ServerGame::Player{});
        p.is_bot = seat.bot;
        p.peer = seat.peer;
        p.name = seat.name;
        p.team = seat.team;
        p.selected = seat.selected;
        if (!seat.alias.empty())
            p.profile = eng::sha1_hex(seat.alias);
        p.weapon_sequence = p.last_processed_input = seat.sequence;
        p.state.position = seat.spawn;
        p.controller = std::make_unique<eng::CharacterController>(g.world_, seat.spawn);
        g.set_spawn_loadout(p, seat.id);
        if (g.mode() == MatchMode::Zombies)
            g.economy_.points[seat.id] = kZombieStartPoints;
        if (g.mode() == MatchMode::Search && !replay_.warmup)
            g.prepare_search_player(p, false);
    }
    messages_.clear();
    pair_.client->poll(messages_);  // consume the local connection notification
    messages_.clear();
    pump();
}

void MatchReplay::pump() {
    while (next_ < replay_.events.size() && replay_.events[next_].tick == tick()) {
        const auto& input = replay_.events[next_++];
        if (input.control == ReplayControl::BreakCover) {
            // The full simulation normally did this on the triggering shot.
            // Reapplying the recorded boundary is idempotent.
            const auto id = static_cast<std::size_t>(input.event.peer - 1);
            auto& g = *game_;
            const auto previous = g.broken();
            if (id < g.markers_.breakables.size() &&
                g.cover_.damage(id, g.markers_.breakables[id].kind, 100.0f))
                g.sync_cover(previous);
        } else if (input.control == ReplayControl::RestoreCover) {
            game_->restore_cover();
        } else if (input.control == ReplayControl::OpenDoor ||
                   input.control == ReplayControl::CloseDoor) {
            // The normal Use command already ran. Record absolute transitions
            // so applying the post-tick event cannot toggle the door twice.
            const auto index = input.event.peer;
            if (index < kMaxDoors && index < game_->markers_.traversal.doors.size()) {
                const auto bit = std::uint32_t{1} << index;
                game_->set_open_doors(input.control == ReplayControl::OpenDoor
                                          ? open_doors() | bit
                                          : open_doors() & ~bit);
            }
        } else if (input.control == ReplayControl::Resume) {
            game_->resume_match();
        } else if (input.control != ReplayControl::None) {
            game_->begin_pause(input.control == ReplayControl::PauseA ? Team::A : Team::B);
        } else if (input.add_bot == "-") {
            const auto id = static_cast<std::uint8_t>(input.event.peer);
            if (id < kMaxPlayers && game_->players_[id] && game_->players_[id]->is_bot)
                game_->drop_player(id, *pair_.server);
        } else if (!input.add_bot.empty()) {
            game_->add_bot(input.add_bot);
        } else {
            game_->replay_sides_ = input.team_a;
            game_->handle_event(input.event, *pair_.server);
            game_->replay_sides_.reset();
        }
    }
}

void MatchReplay::step() {
    messages_.clear();
    if (finished())
        return;
    game_->tick(*pair_.server);
    pump();
    pair_.client->poll(messages_);
}

ReplayActor MatchReplay::actor(std::uint8_t id) const {
    if (id >= kMaxPlayers || !game_->players_[id])
        return {};
    const auto& p = *game_->players_[id];
    return {true,         p.alive,  p.team,    p.state, p.view_yaw,
            p.view_pitch, p.health, p.loadout, p.stats, p.active_class};
}

std::array<std::string, kMaxPlayers> MatchReplay::names() const {
    std::array<std::string, kMaxPlayers> out;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (game_->players_[i])
            out[i] = game_->players_[i]->name;
    return out;
}
}  // namespace game
