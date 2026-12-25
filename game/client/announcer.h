#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "game/shared/protocol.h"

namespace game {

// A flag is named for its owner, a point is named for the team that took it.
enum class Announcement : std::uint8_t {
    MatchStart,
    RoundStart,
    RoundWon,
    RoundLost,
    BombPlanted,
    BombDefused,
    OurFlagTaken,
    EnemyFlagTaken,
    OurFlagDropped,
    EnemyFlagDropped,
    OurFlagReturned,
    EnemyFlagReturned,
    OurFlagCaptured,
    EnemyFlagCaptured,
    OurPointCaptured,
    EnemyPointCaptured,
    HillMoved,
    LastMinute,
    Victory,
    Defeat,
    Draw,
    Count
};

enum class MusicCue : std::uint8_t {
    None,
    MatchStart,
    LastMinute,
    RoundWon,
    RoundLost,
    Victory,
    Defeat,
    Draw
};

struct AnnouncementInfo {
    std::string_view key;
    MusicCue music;
    int priority;
};

AnnouncementInfo announcement_info(Announcement cue);

// Observe the reliable state and latest snapshot together, then submit the
// objective events from this poll. A spectator has no team (id = kNoPlayer).
// Repeated snapshots and a paused clock do not repeat a call.
class Announcer {
public:
    // A missing recording can still trigger music. Availability is an asset
    // property and survives a session reset.
    void set_voice_available(Announcement cue, bool available);
    void reset();
    void observe(MatchMode mode, MatchPhase phase, std::uint16_t seconds, const RoundView& round,
                 Team team, std::uint8_t id, const MatchSummaryMsg* summary = nullptr);
    void objective(const ObjectiveEventMsg& event);

    // Advance once per frame, even while a line plays. Ask for the next
    // announcement only when the playback channel is free.
    void advance(float dt);
    std::optional<Announcement> next();

private:
    void enqueue(Announcement cue);
    void observe_round(const RoundView& round);
    void result(const MatchSummaryMsg& summary);

    MatchMode mode_ = MatchMode::Tdm;
    std::optional<MatchPhase> phase_;
    std::uint16_t seconds_ = 0;
    RoundView round_;
    Team team_ = Team::A;
    std::uint8_t id_ = kNoPlayer;
    bool warned_ = false;
    bool await_result_ = false;

    // At most one pending call per event. Both age and priority matter
    // when the channel is busy and several objective events arrive at once.
    static constexpr auto kCount = static_cast<std::size_t>(Announcement::Count);
    struct Slot {
        float expiry = 0;
        float cooldown = 0;
    };
    std::array<Slot, kCount> slots_{};
    std::array<bool, kCount> missing_{};
    float gap_ = 0;
};

}  // namespace game
