#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace game {

// Keep one immutable sequence until results close. Only the presentation
// cursor rewinds. No network message, vote or award is replayed.
class HighlightTimeline {
public:
    bool active() const { return stage_ == Stage::Intro || stage_ == Stage::Replay; }
    bool replaying() const { return stage_ == Stage::Replay; }
    bool can_replay() const { return clip_.has_value() && stage_ == Stage::Results; }
    const HighlightMsg& clip() const { return *clip_; }
    float tick() const { return tick_; }
    float last_kill() const { return last_kill_; }
    std::uint16_t eliminations() const { return eliminations_; }

    std::span<const HighlightEvent> events() const {
        if (!active())
            return {};
        return std::span{clip_->events}.subspan(first_event_, next_event_ - first_event_);
    }

    // Defer the transition so the renderer sees both edges and clears the
    // previous view's particles and animations before starting a second pass.
    void request_replay() {
        if (can_replay())
            stage_ = Stage::Queued;
    }

    void advance(std::optional<HighlightMsg> incoming, bool results, std::uint16_t seconds_left,
                 float dt, bool skip) {
        if (!results || seconds_left == 0) {
            clip_.reset();
            stage_ = Stage::Results;
            return;
        }
        if (incoming) {
            clip_ = std::move(incoming);
            stage_ = Stage::Intro;
            rewind();
        } else if (stage_ == Stage::Queued) {
            stage_ = Stage::Replay;
            rewind();
            // The finger that pressed Replay is also a tap-to-skip.
            skip = false;
        } else if (active()) {
            tick_ += dt / kTickSeconds;
        } else {
            return;
        }
        // The automatic presentation always reserves ten seconds to vote.
        // A player can spend that time on a replay, until the server restarts.
        if (skip || (stage_ == Stage::Intro && seconds_left <= 10) ||
            tick_ > clip_->duration_ticks + 0.45f / kTickSeconds) {
            stage_ = Stage::Results;
            return;
        }
        first_event_ = next_event_;
        while (next_event_ < clip_->events.size() && clip_->events[next_event_].tick <= tick_) {
            const auto& event = clip_->events[next_event_++];
            if (event.victim != kNoPlayer && event.actor == clip_->hero) {
                ++eliminations_;
                last_kill_ = static_cast<float>(event.tick);
            }
        }
    }

private:
    void rewind() {
        tick_ = 0;
        eliminations_ = 0;
        last_kill_ = -60.0f;
        next_event_ = 0;
        // A hero who joined mid-window has no view before this tick.
        for (const auto& track : clip_->tracks) {
            if (track.id == clip_->hero && track.samples.front().tick > kSnapshotDivisor)
                tick_ = static_cast<float>(track.samples.front().tick);
        }
        while (next_event_ < clip_->events.size() && clip_->events[next_event_].tick < tick_)
            ++next_event_;
    }

    enum class Stage { Intro, Results, Queued, Replay };
    Stage stage_ = Stage::Results;
    std::optional<HighlightMsg> clip_;
    float tick_ = 0;
    std::size_t first_event_ = 0;
    std::size_t next_event_ = 0;
    std::uint16_t eliminations_ = 0;
    float last_kill_ = -60.0f;
};

}  // namespace game
