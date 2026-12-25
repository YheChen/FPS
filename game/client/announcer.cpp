#include "game/client/announcer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>

#include "game/shared/player_movement.h"

namespace game {
namespace {

constexpr auto kAnnouncements = std::to_array<AnnouncementInfo>({
    {"match_start", MusicCue::MatchStart, 5},
    {"round_start", MusicCue::None, 3},
    {"round_won", MusicCue::RoundWon, 5},
    {"round_lost", MusicCue::RoundLost, 5},
    {"bomb_planted", MusicCue::None, 6},
    {"bomb_defused", MusicCue::None, 6},
    {"our_flag_taken", MusicCue::None, 3},
    {"enemy_flag_taken", MusicCue::None, 3},
    {"our_flag_dropped", MusicCue::None, 2},
    {"enemy_flag_dropped", MusicCue::None, 2},
    {"our_flag_returned", MusicCue::None, 2},
    {"enemy_flag_returned", MusicCue::None, 2},
    {"our_flag_captured", MusicCue::None, 4},
    {"enemy_flag_captured", MusicCue::None, 4},
    {"our_point_captured", MusicCue::None, 3},
    {"enemy_point_captured", MusicCue::None, 3},
    {"hill_moved", MusicCue::None, 3},
    {"last_minute", MusicCue::LastMinute, 4},
    {"victory", MusicCue::Victory, 7},
    {"defeat", MusicCue::Defeat, 7},
    {"draw", MusicCue::None, 7},
});
static_assert(kAnnouncements.size() == static_cast<std::size_t>(Announcement::Count));

constexpr float kSpacing = 0.8f;
constexpr float kRepeatDelay = 3.0f;
constexpr float kShelfLife = 2.5f;

}  // namespace

AnnouncementInfo announcement_info(Announcement cue) {
    const auto index = static_cast<std::size_t>(cue);
    return index < kAnnouncements.size() ? kAnnouncements[index] : AnnouncementInfo{};
}

void Announcer::set_voice_available(Announcement cue, bool available) {
    const auto index = static_cast<std::size_t>(cue);
    if (index >= kCount)
        return;
    missing_[index] = !available;
    if (!available && kAnnouncements[index].music == MusicCue::None)
        slots_[index].expiry = 0;
}

void Announcer::reset() {
    const auto missing = missing_;
    *this = {};
    missing_ = missing;
}

void Announcer::observe(MatchMode mode, MatchPhase phase, std::uint16_t seconds,
                        const RoundView& round, Team team, std::uint8_t id,
                        const MatchSummaryMsg* summary) {
    if (mode != mode_ || id != id_)
        reset();
    mode_ = mode;
    team_ = team;
    id_ = id;

    if (phase_ != phase) {
        slots_ = {};
        gap_ = 0;
        warned_ = false;
        // The reliable summary can follow the end notification by a poll.
        // A viewer joining the scoreboard has no personal result to announce.
        await_result_ = phase_ == MatchPhase::Playing && phase == MatchPhase::Ended;
        if (phase == MatchPhase::Playing)
            enqueue(Announcement::MatchStart);
    } else if (phase == MatchPhase::Playing) {
        if (round_mode(mode)) {
            observe_round(round);
        } else if (!coop_mode(mode) && !warned_ && seconds_ > 60 && seconds <= 60 && seconds > 0) {
            // Co-op reports the shopping break. Zero also means an untimed mode.
            warned_ = true;
            enqueue(Announcement::LastMinute);
        }
    }
    if (await_result_ && summary) {
        await_result_ = false;
        result(*summary);
    }
    round_ = round;
    phase_ = phase;
    seconds_ = seconds;
}

void Announcer::observe_round(const RoundView& round) {
    using enum Announcement;
    const bool new_round = round.number != round_.number;
    if (new_round) {
        slots_ = {};
        warned_ = false;
    }
    const bool changed = new_round || round.phase != round_.phase;
    if (changed && round.phase == RoundPhase::Live)
        enqueue(RoundStart);
    if (mode_ == MatchMode::Search && changed && round.phase == RoundPhase::Planted) {
        slots_ = {};
        enqueue(BombPlanted);
    }
    if (changed && round.phase == RoundPhase::Result) {
        slots_ = {};
        if (mode_ == MatchMode::Search && round.reason == RoundReason::Defused)
            enqueue(BombDefused);
        // A duel timeout is a tie. Search awards a timeout to the defenders.
        if (round.reason == RoundReason::Draw ||
            (mode_ == MatchMode::Duel && round.reason == RoundReason::Timeout))
            enqueue(Draw);
        else if (id_ != kNoPlayer && round.reason != RoundReason::None)
            enqueue(round.winner == team_ ? RoundWon : RoundLost);
    }
    constexpr auto minute = static_cast<std::uint16_t>(60 * kTickRate);
    if (!changed && !warned_ && round.phase == RoundPhase::Live && round_.ticks > minute &&
        round.ticks <= minute && round.ticks > 0) {
        warned_ = true;
        enqueue(LastMinute);
    }
}

void Announcer::result(const MatchSummaryMsg& summary) {
    if (summary.winner == kNoPlayer) {
        enqueue(Announcement::Draw);
        return;
    }
    if (id_ == kNoPlayer)
        return;
    // In Zombies a teammate can escape while we miss the extraction zone.
    const auto side = free_for_all(mode_) ? id_ : static_cast<std::uint8_t>(team_);
    const bool won = mode_ == MatchMode::Zombies && summary.exfil_complete
                         ? zombie_escaped(summary.escaped_mask, id_)
                         : summary.winner == side;
    enqueue(won ? Announcement::Victory : Announcement::Defeat);
}

void Announcer::objective(const ObjectiveEventMsg& event) {
    using enum Announcement;
    if (phase_ != MatchPhase::Playing)
        return;
    if (mode_ == MatchMode::Hardpoint && event.kind == ObjectiveKind::HillChanged)
        enqueue(HillMoved);
    if (id_ == kNoPlayer)
        return;
    if (mode_ == MatchMode::Domination && event.kind == ObjectiveKind::PointCaptured)
        enqueue(event.team == team_ ? OurPointCaptured : EnemyPointCaptured);
    if (mode_ != MatchMode::Ctf || event.index > 1)
        return;

    // An automatic return has no player. Classify by the flag's index, not
    // the team that touched it. Supersede old news about this flag only.
    const bool ours = event.index == static_cast<std::uint8_t>(team_);
    const auto taken = ours ? OurFlagTaken : EnemyFlagTaken;
    const auto dropped = ours ? OurFlagDropped : EnemyFlagDropped;
    const auto returned = ours ? OurFlagReturned : EnemyFlagReturned;
    Announcement cue;
    switch (event.kind) {
        case ObjectiveKind::Taken:
            cue = taken;
            break;
        case ObjectiveKind::Dropped:
            cue = dropped;
            break;
        case ObjectiveKind::Returned:
            cue = returned;
            break;
        case ObjectiveKind::Captured:
            cue = ours ? OurFlagCaptured : EnemyFlagCaptured;
            break;
        default:
            return;
    }
    for (const auto old : {taken, dropped, returned})
        slots_[static_cast<std::size_t>(old)].expiry = 0;
    enqueue(cue);
}

void Announcer::enqueue(Announcement cue) {
    const auto index = static_cast<std::size_t>(cue);
    if (missing_[index] && kAnnouncements[index].music == MusicCue::None)
        return;
    auto& slot = slots_[index];
    if (slot.cooldown <= 0 && slot.expiry <= 0)
        slot.expiry = kShelfLife;
}

void Announcer::advance(float dt) {
    if (!(dt > 0))
        return;
    gap_ = std::max(0.0f, gap_ - dt);
    for (auto& slot : slots_) {
        slot.expiry = std::max(0.0f, slot.expiry - dt);
        slot.cooldown = std::max(0.0f, slot.cooldown - dt);
    }
}

std::optional<Announcement> Announcer::next() {
    if (gap_ > 0)
        return std::nullopt;
    std::size_t best = kCount;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].expiry <= 0)
            continue;
        if (best == kCount || kAnnouncements[i].priority > kAnnouncements[best].priority ||
            (kAnnouncements[i].priority == kAnnouncements[best].priority &&
             slots_[i].expiry < slots_[best].expiry))
            best = i;
    }
    if (best == kCount)
        return std::nullopt;
    slots_[best] = {0, kRepeatDelay};
    gap_ = kSpacing;
    return static_cast<Announcement>(best);
}

}  // namespace game
