#include "game/server/server_game.h"

#include <cstdint>

#include "engine/core/log.h"

namespace game {

void ServerGame::set_competition(const RoomSettingsMsg& settings) {
    series_ = settings.best_of != 0;
    ready_up_ = settings.ready_up;
    overtime_ = settings.overtime && mode() == MatchMode::Search;
    allow_pauses_ = settings.pauses;
    hold_warmup_ = series_ || ready_up_;
    hold_intermission_ = false;
}

void ServerGame::pause_match(Team team, bool immediate) {
    if (!allow_pauses_ || phase_ != MatchPhase::Playing || pause_ticks_)
        return;
    if (pause_team_ != kNoPlayer) {
        if (immediate)
            begin_pause(static_cast<Team>(pause_team_));
        return;
    }
    if (!immediate && mode() == MatchMode::Search && round_.phase != RoundPhase::Result) {
        pause_team_ = static_cast<std::uint8_t>(team);
        return;
    }
    begin_pause(team);
}

void ServerGame::begin_pause(Team team) {
    pause_team_ = static_cast<std::uint8_t>(team);
    pause_ticks_ = kPauseTicks;
    if (recording_)
        record_event(
            {tick_, {}, {}, team == Team::A ? ReplayControl::PauseA : ReplayControl::PauseB});
    // Do not release a queued shot or a held direction on behalf of a player
    // at resume. Sequence numbers still advance only for consumed input.
    for (auto& player : players_) {
        if (!player)
            continue;
        player->pending.clear();
        player->last_command.buttons = 0;
        player->snapshots = {};
    }
    eng::log::info("Match paused for team {} at tick {}", pause_team_, tick_);
}

void ServerGame::resume_match() {
    if (pause_team_ == kNoPlayer)
        return;
    if (recording_ && pause_ticks_)
        record_event({tick_, {}, {}, ReplayControl::Resume});
    pause_team_ = kNoPlayer;
    pause_ticks_ = 0;
    for (auto& player : players_) {
        if (player)
            player->snapshots = {};
    }
}

void ServerGame::paused_step(eng::IServerTransport& net) {
    ++paused_elapsed_;
    if (!replaying_ && pause_ticks_ == kPauseTicks) {
        // The client discards shot prediction when a timeout starts. Give
        // it an exact magazine, reload and recoil state for resuming.
        for (const auto& player : players_)
            if (player && !player->is_bot)
                send_weapon_status(*player, net);
    }
    if (!replaying_ && pause_ticks_ % kSnapshotDivisor == 0)
        send_snapshots(net);
    if (--pause_ticks_ == 0)
        resume_match();
    // Inputs, combat, ability deadlines, smoke, lag history and map timers
    // all use tick_. The replay also needs these elapsed broadcast frames.
    if (recording_ || replaying_)
        finish_replay_tick();
}

}  // namespace game
