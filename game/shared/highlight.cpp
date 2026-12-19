#include "game/shared/highlight.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace game {
namespace {
constexpr std::uint32_t kHistoryTicks = 10 * 60;

template <class Queue>
void trim(Queue& entries, std::uint32_t now) {
    while (!entries.empty() && now - entries.front().tick >= kHistoryTicks)
        entries.pop_front();
}
}  // namespace

void HighlightRecorder::sample(std::uint32_t tick, std::uint8_t id, const std::string& name,
                               Team team, HighlightSample pose) {
    auto& player = players_[id];
    player.name = name;
    player.team = team;
    auto& poses = player.poses;
    trim(poses, tick);
    // Kill ticks can fall between snapshot ticks. Replace the most recent
    // sample in this bucket so the winning frame is present exactly once.
    if (!poses.empty() && tick / kSnapshotDivisor == poses.back().tick / kSnapshotDivisor)
        poses.pop_back();
    poses.push_back({tick, pose});
}

void HighlightRecorder::fire(std::uint32_t tick, const FireEventMsg& shot) {
    if (shot.shooter >= kMaxPlayers || shot.rays.empty())
        return;
    // One event per attack. Prefer a pellet that connected.
    const auto hit = std::find_if(shot.rays.begin(), shot.rays.end(),
                                  [](const FireRay& ray) { return ray.hit_player != kNoPlayer; });
    const auto& ray = hit == shot.rays.end() ? shot.rays.front() : *hit;
    events_.push_back(
        {tick, {0, shot.shooter, kNoPlayer, shot.slot, shot.from, ray.to, shot.stab}});
}

void HighlightRecorder::objective(std::uint32_t tick, std::uint8_t id) {
    if (id < kMaxPlayers)
        credits_.push_back({tick, {id, false, false}});
}

void HighlightRecorder::kill(std::uint32_t tick, std::uint8_t actor, std::uint8_t victim,
                             bool headshot) {
    if (actor >= kMaxPlayers || victim >= kMaxPlayers || actor == victim)
        return;
    events_.push_back({tick, {0, actor, victim, 0, {}, {}}});
    credits_.push_back({tick, {actor, true, headshot}});
    std::uint32_t score = 0;
    std::optional<std::uint32_t> previous;
    for (const auto& event : credits_) {
        if (event.value.actor != actor || tick - event.tick >= kHighlightMaxTicks)
            continue;
        if (!event.value.kill) {
            score += 150;
            continue;
        }
        score += 100;
        if (event.value.headshot)
            score += 25;
        if (previous && event.tick - *previous <= 180)
            score += 50;
        previous = event.tick;
    }
    if (score > best_score_) {
        best_score_ = score;
        candidate_ = actor;
    }
}

void HighlightRecorder::finish_tick(std::uint32_t tick) {
    trim(events_, tick);
    trim(credits_, tick);
    if (!candidate_)
        return;
    HighlightMsg clip;
    clip.hero = *candidate_;
    clip.score = best_score_;
    candidate_.reset();
    // Cap relative times at eight seconds even when a match starts many
    // server ticks into the process, or the winning kill happens at spawn.
    std::uint32_t duration = 1;
    for (const auto& player : players_) {
        if (!player.poses.empty())
            duration = std::max(duration, tick - player.poses.front().tick);
    }
    duration = std::min<std::uint32_t>(duration, kHighlightMaxTicks);
    clip.duration_ticks = static_cast<std::uint16_t>(duration);
    std::array<bool, kMaxPlayers> present{};
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& player = players_[id];
        HighlightTrack track{id, player.name, player.team, {}};
        for (const auto& pose : player.poses) {
            const auto age = tick - pose.tick;
            if (age >= kHighlightMaxTicks || age > duration)
                continue;
            auto sample = pose.value;
            sample.tick = static_cast<std::uint16_t>(duration - age);
            track.samples.push_back(sample);
        }
        if (track.samples.empty())
            continue;
        if (track.samples.size() > kHighlightMaxSamples)
            track.samples.erase(track.samples.begin());
        present[id] = true;
        clip.tracks.push_back(std::move(track));
    }
    if (!present[clip.hero]) {
        best_score_ = best_ ? best_->score : 0;
        return;
    }
    // Preserve the finish when several automatic weapons saturate the cap.
    for (auto it = events_.rbegin();
         it != events_.rend() && clip.events.size() < kHighlightMaxEvents; ++it) {
        const auto age = tick - it->tick;
        if (age >= kHighlightMaxTicks || age > duration)
            break;
        auto event = it->value;
        if (!present[event.actor] || (event.victim != kNoPlayer && !present[event.victim]))
            continue;
        event.tick = static_cast<std::uint16_t>(duration - age);
        clip.events.push_back(event);
    }
    std::reverse(clip.events.begin(), clip.events.end());
    best_ = std::move(clip);
}

void HighlightRecorder::forget(std::uint8_t id) {
    players_[id] = {};
    std::erase_if(credits_, [id](const auto& credit) { return credit.value.actor == id; });
    std::erase_if(events_, [id](const auto& event) {
        return event.value.actor == id || event.value.victim == id;
    });
}

void HighlightRecorder::clear() {
    players_ = {};
    events_.clear();
    credits_.clear();
    best_.reset();
    best_score_ = 0;
    candidate_.reset();
}
}  // namespace game
