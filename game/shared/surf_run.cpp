#include "game/shared/surf_run.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

#include <glm/glm.hpp>

#include "game/shared/player_movement.h"

namespace game {
namespace {

// A landing counts at the feet. Only sweep an already grounded step:
// crossing the ring in the air and touching down beyond it is a miss.
bool reached_gate(const PlayerState& before, const PlayerState& after, const glm::vec3& gate) {
    if (!after.on_ground)
        return false;
    if (on_surf_gate(after.position, gate))
        return true;
    if (!before.on_ground)
        return false;

    // Clip to the vertical extent of the ring first, then find the
    // horizontal point nearest its centre on that part of the segment.
    const auto from = before.position - gate;
    const auto step = after.position - before.position;
    float lo = 0.0f;
    float hi = 1.0f;
    if (step.y == 0.0f) {
        if (std::abs(from.y) > kSurfGateHalfHeight)
            return false;
    } else {
        const float a = (-kSurfGateHalfHeight - from.y) / step.y;
        const float b = (kSurfGateHalfHeight - from.y) / step.y;
        lo = std::max(lo, std::min(a, b));
        hi = std::min(hi, std::max(a, b));
        if (lo > hi)
            return false;
    }
    const glm::vec2 offset{from.x, from.z};
    const glm::vec2 delta{step.x, step.z};
    const float length_sq = glm::dot(delta, delta);
    const float t =
        length_sq == 0.0f ? lo : std::clamp(-glm::dot(offset, delta) / length_sq, lo, hi);
    const auto nearest = offset + t * delta;
    return glm::dot(nearest, nearest) <= kSurfGateRadius * kSurfGateRadius;
}

}  // namespace

float surf_speed(const PlayerState& player) {
    return glm::length(glm::vec2{player.velocity.x, player.velocity.z});
}

std::optional<glm::vec3> advance_surf_run(SurfRun& run, const MapMarkers& map,
                                          const glm::vec3& spawn, const PlayerState& before,
                                          const PlayerState& after, SurfAction action,
                                          bool paused) {
    if (paused)
        return std::nullopt;
    if (action == SurfAction::Restart) {
        run = {};
        return spawn;
    }

    const auto& gates = map.surf_gates;
    const bool fell = after.position.y < map.objectives.kill_height;
    const bool retry = action == SurfAction::Retry;
    // A changed layout can invalidate the checkpoint. An oversized
    // layout cannot fit the split history and is practice only.
    if (gates.empty() || gates.size() > run.splits.size()) {
        run = {};
        if (retry || fell)
            return spawn;
        return std::nullopt;
    }

    if (run.finished ? run.next_gate != gates.size() : run.next_gate >= gates.size()) {
        run = {};
        return spawn;
    }

    // A fall beyond the finish must leave the recorded time alone.
    // An explicit retry reopens just the last stage for practice.
    constexpr glm::vec3 lift{0.0f, 0.1f, 0.0f};
    if (run.finished) {
        if (retry) {
            run.finished = false;
            run.splits[--run.next_gate] = 0;
        } else if (fell) {
            return gates.back() + lift;
        } else {
            return std::nullopt;
        }
    }
    if (retry || fell) {
        run.assisted = true;
        run.elapsed_ticks = run.next_gate == 0 ? 0 : run.splits[run.next_gate - 1];
        return run.next_gate == 0 ? spawn : gates[run.next_gate - 1] + lift;
    }

    // Let the rider look around and settle onto the start deck. Once
    // underway, waiting at a gate costs the same time as moving.
    if (run.elapsed_ticks == 0 && before.position.x == after.position.x &&
        before.position.z == after.position.z && after.velocity.y <= 0.0f)
        return std::nullopt;
    if (run.elapsed_ticks < std::numeric_limits<std::uint32_t>::max())
        ++run.elapsed_ticks;
    if (reached_gate(before, after, gates[run.next_gate])) {
        run.splits[run.next_gate++] = run.elapsed_ticks;
        run.finished = run.next_gate == gates.size();
    }
    return std::nullopt;
}

}  // namespace game
