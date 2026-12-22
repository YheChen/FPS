#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/audio/nearest_sounds.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/rng.h"
#include "game/shared/zombies.h"

namespace game {

struct ZombieSound {
    const char* file;
    glm::vec3 position;
    float volume;
    float pitch;
    float range;
};

inline const char* zombie_warning(ZombieKind kind, BossAction action) {
    switch (kind) {
        case ZombieKind::Runner:
            return "zombie_runner.wav";
        case ZombieKind::Brute:
            return "zombie_brute.wav";
        case ZombieKind::Bloater:
            return "zombie_bloater.wav";
        case ZombieKind::Spitter:
            return "zombie_spitter.wav";
        case ZombieKind::Boss:
            return action == BossAction::Slam ? "zombie_slam.wav" : "zombie_charge.wav";
        case ZombieKind::Walker:
            return "zombie_swing.wav";
    }
    return "zombie_swing.wav";
}

// Resolve edges on snapshots. A render frame can see several updates or
// repeat one. Warnings sound immediately so interpolation never costs a dodge.
inline std::optional<ZombieSound> zombie_sound(const ZombieView* previous, const ZombieView& view,
                                               BossAction action, std::uint32_t last_tick,
                                               std::uint32_t tick) {
    const bool entered = !previous || previous->state != view.state;
    const auto mouth = zombie_feet(view) + glm::vec3{0, 0.84f * zombie_height(view.kind), 0};
    const float pitch = 0.94f + 0.12f * hash_float01(hash_combine(view.serial, tick));
    if (view.state == ZombieState::Dying) {
        if (entered)
            return ZombieSound{"zombie_fall.wav", mouth, 0.46f, pitch, 24.0f};
        return std::nullopt;
    }
    if (entered && view.state == ZombieState::WindUp)
        return ZombieSound{zombie_warning(view.kind, action), mouth, 0.86f, 1.0f,
                           view.kind == ZombieKind::Boss ? 60.0f : 30.0f};
    if (entered && previous && previous->state == ZombieState::WindUp &&
        (view.state == ZombieState::Recover || view.state == ZombieState::Charging))
        return ZombieSound{"zombie_swipe.wav", mouth, 0.58f, pitch, 20.0f};
    if (view.flash && (!previous || !previous->flash))
        return ZombieSound{"zombie_hurt.wav", mouth, 0.42f, pitch, 18.0f};
    if (entered && (view.state == ZombieState::Rising || view.state == ZombieState::Climb))
        return ZombieSound{"zombie_rise.wav", mouth, 0.36f, pitch, 22.0f};

    // Stagger calls over four seconds. Check for a crossed boundary so
    // losing a packet or recording at a different frame rate is harmless.
    constexpr std::uint32_t period = 4 * 60;
    const auto phase = hash_u32(view.serial) % period;
    if (view.state == ZombieState::Chasing && !entered &&
        (last_tick + phase) / period != (tick + phase) / period)
        return ZombieSound{"zombie_groan.wav", mouth, 0.28f, pitch, 20.0f};
    return std::nullopt;
}

// Avoid decoding and connecting dozens of simultaneous clips just to
// discard most of them. The mixer also checks tails from earlier frames.
inline void nearest_zombie_sounds(std::vector<ZombieSound>& events, glm::vec3 listener) {
    eng::NearestSounds<std::size_t> nearest;
    for (std::size_t i = 0; i < events.size(); ++i)
        nearest.consider(i, events[i].position - listener, events[i].range);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < events.size(); ++i)
        if (nearest.contains(i))
            events[kept++] = events[i];
    events.resize(kept);
}

// Replays expose the pool directly. The previous sample in each slot is
// enough to detect the same edges as the network snapshot tracks.
class ReplayZombieAudio {
public:
    std::vector<ZombieSound> sample(std::span<const std::optional<Zombie>> horde,
                                    std::uint32_t tick) {
        std::vector<ZombieSound> events;
        if (tick == last_tick_)
            return events;
        for (std::size_t i = 0; i < std::min(horde.size(), previous_.size()); ++i) {
            auto& before = previous_[i];
            if (!horde[i]) {
                before.reset();
                continue;
            }
            const auto view = zombie_view(*horde[i]);
            const auto* prior = before && before->serial == view.serial ? &*before : nullptr;
            if (last_tick_ && tick > last_tick_) {
                if (auto event = zombie_sound(prior, view, horde[i]->boss_action, last_tick_, tick))
                    events.push_back(*event);
            }
            before = view;
        }
        last_tick_ = tick;
        return events;
    }

private:
    std::array<std::optional<ZombieView>, kMaxZombies> previous_{};
    std::uint32_t last_tick_ = 0;
};

// A zombie can tear several planks without changing state. Use actual
// board losses, including those beyond the snapshot's 48 visible bodies.
class ZombieAmbience {
public:
    const char* update(std::uint16_t round, bool cleared, const ZombieEconomy& economy,
                       std::span<const ZombieWindow> windows, std::vector<ZombieSound>& events,
                       std::span<const ZombieTrap> traps = {}) {
        const char* stinger = nullptr;
        if (round != 0 && round == round_) {
            if (!cleared_ && cleared)
                stinger = "zombie_clear.wav";
            for (std::size_t i = 0; i < std::min(windows.size(), boards_.size()); ++i) {
                if (economy.boards[i] < boards_[i])
                    events.push_back({"zombie_board.wav", windows[i].position + glm::vec3{0, 1, 0},
                                      0.55f, 0.95f + 0.02f * economy.boards[i], 28.0f});
            }
        } else if (round && !cleared && (round_ || round == 1)) {
            stinger = "zombie_round.wav";
        }
        // One arc per half-second damage interval, even if some snapshots
        // were lost. Repeated frames and paused replays stay silent.
        for (std::size_t i = 0; i < std::min(traps.size(), traps_.size()); ++i) {
            const auto& trap = economy.traps[i];
            const auto& previous = traps_[i];
            if (trap.active_ticks &&
                (trap.active_ticks + 29) / 30 != (previous.active_ticks + 29) / 30)
                events.push_back({"zombie_trap.wav", traps[i].center, 0.52f, 1.0f, 24.0f});
            if (economy.power && previous.cooldown_ticks && !trap.cooldown_ticks &&
                !trap.active_ticks)
                events.push_back({"zombie_ready.wav", traps[i].lever, 0.39f, 1.0f, 14.0f});
        }
        if (economy.exfil_ticks && !called_)
            stinger = "zombie_beacon.wav";
        called_ = economy.exfil_ticks != 0;
        traps_ = economy.traps;
        boards_ = economy.boards;
        round_ = round;
        cleared_ = cleared;
        return stinger;
    }

private:
    decltype(ZombieEconomy::traps) traps_{};
    bool called_ = false;
    decltype(ZombieEconomy::boards) boards_{};
    std::uint16_t round_ = 0;
    bool cleared_ = false;
};

}  // namespace game
