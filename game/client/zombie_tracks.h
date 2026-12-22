#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/zombie_audio.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

// Zombies (M126): the client's copy of the horde. Each snapshot carries the
// recipient's nearest zombies by serial. This keeps a short track per serial
// and draws each one where it was at the render tick, the same interpolation
// delay remote players use, which is the tick the server rewinds a shot to.
// Free of SDL and GL so the tests can drive it.
namespace game {

struct ZombiePose {
    std::uint16_t serial = 0;
    ZombieKind kind = ZombieKind::Walker;
    ZombieState state = ZombieState::Chasing;
    bool flash = false;
    glm::vec3 feet{0.0f};
    glm::vec3 velocity{0.0f};  // estimated from the track, for animation
    float yaw = 0.0f;
    BossAction action = BossAction::None;
    // Render ticks since the zombie entered `state`, for rises and swings.
    double state_age = 0.0;
    double flash_age = 0.0;  // ticks since the last hit first appeared
};

class ZombieTracks {
public:
    // Keep a little more than the interpolation delay of history.
    static constexpr std::uint32_t kKeepTicks = 30;

    void push(std::uint32_t tick, std::span<const ZombieView> zombies,
              const ZombieBossView& boss = {}) {
        if (tick <= latest_ && !tracks_.empty())
            return;
        latest_ = tick;
        for (const auto& view : zombies) {
            auto& track = tracks_[view.serial];
            const bool entered =
                track.samples.empty() || track.samples.back().view.state != view.state;
            const auto action = boss.serial == view.serial ? boss.action : BossAction::None;
            const auto* previous = track.samples.empty() ? nullptr : &track.samples.back().view;
            if (auto event = zombie_sound(previous, view, action, track.last_seen, tick)) {
                // A hit in a second packet in this frame must not replace
                // the cue for a wind-up still in progress.
                if (!track.pending || view.state != ZombieState::WindUp || entered)
                    track.pending = event;
            }
            // Keep the start time on each sample. A later transition can have
            // arrived while the render tick is still showing the wind-up.
            const auto state_tick = entered ? tick : track.samples.back().state_tick;
            const auto flash_tick =
                !view.flash || track.samples.empty() || !track.samples.back().view.flash
                    ? tick
                    : track.samples.back().flash_tick;
            track.samples.push_back({tick, state_tick, view, action, flash_tick});
            track.last_seen = tick;
            while (track.samples.size() > 2 && track.samples[1].tick + kKeepTicks < tick)
                track.samples.pop_front();
        }
        // A zombie that left the snapshot (killed, or out of range) keeps its
        // track just long enough for the render tick to pass its last sample.
        std::erase_if(tracks_, [tick](const auto& entry) {
            return entry.second.last_seen + kKeepTicks < tick;
        });
    }

    std::vector<ZombiePose> sample(double tick) const {
        std::vector<ZombiePose> poses;
        poses.reserve(tracks_.size());
        for (const auto& [serial, track] : tracks_) {
            const auto& samples = track.samples;
            // Hold the latest pose across a delayed packet. A *newer*
            // snapshot that omits the serial confirms it has disappeared.
            if (samples.empty() ||
                (track.last_seen < latest_ && static_cast<double>(track.last_seen) < tick - 1.0))
                continue;  // gone before the render tick reached it
            // The newest sample at or before the render tick, and the next.
            std::size_t later = 0;
            while (later < samples.size() && static_cast<double>(samples[later].tick) <= tick)
                ++later;
            if (later == 0)
                continue;  // not yet visible at the render tick
            const auto& a = samples[later - 1];
            const auto& b = later < samples.size() ? samples[later] : a;
            const double span = static_cast<double>(b.tick) - static_cast<double>(a.tick);
            const float t =
                span > 0.0 ? static_cast<float>((tick - static_cast<double>(a.tick)) / span) : 0.0f;
            ZombiePose pose;
            pose.serial = serial;
            pose.kind = a.view.kind;
            pose.action = a.action;
            pose.state = a.view.state;
            pose.flash = a.view.flash;
            if (pose.flash)
                pose.flash_age = tick - static_cast<double>(a.flash_tick);
            const auto from = zombie_feet(a.view);
            const auto to = zombie_feet(b.view);
            pose.feet = from + (to - from) * std::clamp(t, 0.0f, 1.0f);
            if (span > 0.0)
                pose.velocity = (to - from) / static_cast<float>(span * kTickSeconds);
            const float yaw_a = zombie_yaw(a.view);
            float turn = zombie_yaw(b.view) - yaw_a;
            turn = std::remainder(turn, 2.0f * std::numbers::pi_v<float>);
            pose.yaw = yaw_a + turn * std::clamp(t, 0.0f, 1.0f);
            pose.state_age = tick - static_cast<double>(a.state_tick);
            poses.push_back(pose);
        }
        return poses;
    }

    // One pending event per serial. The mixer ranks these by distance
    // together with voices still playing from previous frames.
    std::vector<ZombieSound> take_sounds() {
        std::vector<ZombieSound> sounds;
        for (auto& [id, track] : tracks_) {
            if (track.pending) {
                sounds.push_back(*track.pending);
                track.pending.reset();
            }
        }
        return sounds;
    }

    void clear() {
        tracks_.clear();
        latest_ = 0;
    }

    std::size_t size() const { return tracks_.size(); }

private:
    struct Sample {
        std::uint32_t tick = 0;
        std::uint32_t state_tick = 0;
        ZombieView view;
        BossAction action = BossAction::None;
        std::uint32_t flash_tick = 0;
    };
    struct Track {
        std::deque<Sample> samples;
        std::optional<ZombieSound> pending;
        std::uint32_t last_seen = 0;
    };
    std::map<std::uint16_t, Track> tracks_;
    std::uint32_t latest_ = 0;
};

inline std::uint16_t windup_duration(const ZombiePose& pose) {
    if (pose.kind == ZombieKind::Boss)
        return pose.action == BossAction::Slam ? kBossSlamWindUpTicks : kBossChargeWindUpTicks;
    return zombie_windup_ticks(pose.kind);
}

// The same pose from the server's own record, for replays, which re-run the
// server rather than read snapshots. Speed stands in for the velocity.
inline ZombiePose zombie_pose(const Zombie& zombie) {
    ZombiePose pose;
    pose.serial = zombie.serial;
    pose.kind = zombie.kind;
    pose.action = zombie.boss_action;
    pose.state = zombie.state;
    pose.flash = zombie.flash > 0;
    if (pose.flash)
        pose.flash_age = static_cast<double>(kZombieFlashTicks - zombie.flash);
    pose.feet = zombie_body(zombie);
    pose.yaw = zombie.yaw;
    if (zombie.state == ZombieState::Chasing || zombie.state == ZombieState::Charging) {
        const float speed = zombie.state == ZombieState::Charging ? kBossChargeSpeed : zombie.speed;
        pose.velocity = glm::vec3{std::sin(zombie.yaw), 0.0f, -std::cos(zombie.yaw)} * speed;
    }
    if (zombie.state == ZombieState::WindUp)
        pose.state_age = static_cast<double>(windup_duration(pose) - zombie.state_ticks);
    else if (zombie.state == ZombieState::Recover)
        pose.state_age = static_cast<double>(zombie_recovery_ticks(pose.kind) - zombie.state_ticks);
    else if (zombie.state == ZombieState::Tear)
        pose.state_age = static_cast<double>(kZombieTearTicks - zombie.state_ticks);
    else if (zombie.state == ZombieState::Climb)
        pose.state_age = static_cast<double>(kZombieClimbTicks - zombie.state_ticks);
    else if (zombie.state == ZombieState::Dying)
        pose.state_age = static_cast<double>(kZombieDyingTicks - zombie.state_ticks);
    else if (zombie.state == ZombieState::Rising)
        pose.state_age = static_cast<double>(kZombieRiseTicks - zombie.state_ticks);
    return pose;
}

// Keep the model and the local hit prediction on the server's dimensions.
inline glm::vec3 zombie_scale(ZombieKind kind) {
    const float width = zombie_radius(kind) / kZombieRadius;
    return {width, zombie_height(kind) / kZombieHeight, width};
}

inline glm::vec3 zombie_tint(const ZombiePose& pose) {
    if (pose.flash)
        return {1.6f, 0.76f, 0.61f};
    glm::vec3 tint{0.36f, 0.47f, 0.31f};
    switch (pose.kind) {
        case ZombieKind::Walker:
            break;
        case ZombieKind::Runner:
            tint = {1.0f, 0.18f, 0.09f};
            break;
        case ZombieKind::Brute:
            tint = {0.16f, 0.44f, 0.92f};
            break;
        case ZombieKind::Bloater:
            tint = {1.0f, 0.55f, 0.055f};
            break;
        case ZombieKind::Spitter:
            tint = {0.43f, 0.98f, 0.07f};
            break;
        case ZombieKind::Boss:
            tint = pose.action == BossAction::Open ? glm::vec3{0.2f, 1.0f, 0.95f}
                                                   : glm::vec3{0.82f, 0.09f, 0.85f};
            break;
    }
    if (pose.state == ZombieState::WindUp) {
        const float age = static_cast<float>(pose.state_age);
        tint *= 1.65f + 0.55f * std::cos(age * 0.45f);
    }
    return tint;
}

// Forward lean in radians: a hunch, rearing back through the wind-up and
// lunging as the swing lands.
inline float zombie_lean(const ZombiePose& pose) {
    constexpr float kHunch = 0.22f;
    if (pose.state == ZombieState::Charging)
        return 0.42f;
    if (pose.state == ZombieState::Climb)
        return kHunch + 0.13f;
    if (pose.state == ZombieState::Tear) {
        const float cycle = static_cast<float>(pose.state_age) / kZombieTearTicks;
        return kHunch + 0.18f * std::cos(2.0f * std::numbers::pi_v<float> * cycle);
    }
    if (pose.state == ZombieState::WindUp) {
        const float progress =
            std::clamp(static_cast<float>(pose.state_age) / windup_duration(pose), 0.0f, 1.0f);
        return kHunch - 0.5f * progress;
    }
    if (pose.state == ZombieState::Recover) {
        const float progress = std::clamp(
            static_cast<float>(pose.state_age) / zombie_recovery_ticks(pose.kind), 0.0f, 1.0f);
        return kHunch + 0.45f * (1.0f - progress);
    }
    return kHunch;
}

}  // namespace game
