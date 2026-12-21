#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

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
    // Render ticks since the zombie entered `state`, for rises and swings.
    double state_age = 0.0;
};

class ZombieTracks {
public:
    // Keep a little more than the interpolation delay of history.
    static constexpr std::uint32_t kKeepTicks = 30;
    // Swings heard per frame, at most; the rest are drowned out anyway.
    static constexpr std::size_t kMaxWindups = 8;

    void push(std::uint32_t tick, std::span<const ZombieView> zombies) {
        if (tick <= latest_ && !tracks_.empty())
            return;
        latest_ = tick;
        for (const auto& view : zombies) {
            auto& track = tracks_[view.serial];
            const bool entered =
                track.samples.empty() || track.samples.back().view.state != view.state;
            if (entered && view.state == ZombieState::WindUp && windups_.size() < kMaxWindups)
                windups_.push_back(zombie_feet(view));
            // Keep the start time on each sample. A later transition can have
            // arrived while the render tick is still showing the wind-up.
            const auto state_tick = entered ? tick : track.samples.back().state_tick;
            track.samples.push_back({tick, state_tick, view});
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
            pose.state = a.view.state;
            pose.flash = a.view.flash;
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

    // Positions of zombies that began a swing since the last call.
    std::vector<glm::vec3> take_windups() { return std::exchange(windups_, {}); }

    void clear() {
        tracks_.clear();
        windups_.clear();
        latest_ = 0;
    }

    std::size_t size() const { return tracks_.size(); }

private:
    struct Sample {
        std::uint32_t tick = 0;
        std::uint32_t state_tick = 0;
        ZombieView view;
    };
    struct Track {
        std::deque<Sample> samples;
        std::uint32_t last_seen = 0;
    };
    std::map<std::uint16_t, Track> tracks_;
    std::vector<glm::vec3> windups_;
    std::uint32_t latest_ = 0;
};

// The same pose from the server's own record, for replays, which re-run the
// server rather than read snapshots. Speed stands in for the velocity.
inline ZombiePose zombie_pose(const Zombie& zombie) {
    ZombiePose pose;
    pose.serial = zombie.serial;
    pose.kind = zombie.kind;
    pose.state = zombie.state;
    pose.flash = zombie.flash > 0;
    pose.feet = zombie_body(zombie);
    pose.yaw = zombie.yaw;
    if (zombie.state == ZombieState::Chasing)
        pose.velocity = glm::vec3{std::sin(zombie.yaw), 0.0f, -std::cos(zombie.yaw)} * zombie.speed;
    if (zombie.state == ZombieState::WindUp)
        pose.state_age = static_cast<double>(kZombieWindUpTicks - zombie.state_ticks);
    else if (zombie.state == ZombieState::Recover)
        pose.state_age = static_cast<double>(kZombieRecoverTicks - zombie.state_ticks);
    else if (zombie.state == ZombieState::Tear)
        pose.state_age = static_cast<double>(kZombieTearTicks - zombie.state_ticks);
    return pose;
}

// Hunched, grey-green, and briefly pale when hit.
inline glm::vec3 zombie_tint(const ZombiePose& pose) {
    return pose.flash ? glm::vec3{0.95f, 0.55f, 0.5f} : glm::vec3{0.36f, 0.47f, 0.31f};
}

// Forward lean in radians: a hunch, rearing back through the wind-up and
// lunging as the swing lands.
inline float zombie_lean(const ZombiePose& pose) {
    constexpr float kHunch = 0.22f;
    if (pose.state == ZombieState::Climb)
        return kHunch + 0.13f;
    if (pose.state == ZombieState::Tear) {
        const float cycle = static_cast<float>(pose.state_age) / kZombieTearTicks;
        return kHunch + 0.18f * std::cos(2.0f * std::numbers::pi_v<float> * cycle);
    }
    if (pose.state == ZombieState::WindUp) {
        const float progress =
            std::clamp(static_cast<float>(pose.state_age) / kZombieWindUpTicks, 0.0f, 1.0f);
        return kHunch - 0.5f * progress;
    }
    if (pose.state == ZombieState::Recover) {
        const float progress =
            std::clamp(static_cast<float>(pose.state_age) / kZombieRecoverTicks, 0.0f, 1.0f);
        return kHunch + 0.45f * (1.0f - progress);
    }
    return kHunch;
}

}  // namespace game
