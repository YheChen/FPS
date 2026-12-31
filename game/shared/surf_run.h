#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "game/shared/map_markers.h"

namespace game {

struct PlayerState;

enum class SurfAction { None, Retry, Restart };

struct SurfRun {
    std::uint32_t elapsed_ticks = 0;
    std::size_t next_gate = 0;
    // Cumulative arrival ticks for [0, next_gate), including the finish.
    std::array<std::uint32_t, kMaxSurfGates> splits{};
    bool assisted = false;
    bool finished = false;
};

float surf_speed(const PlayerState& player);

// Call once per movement tick, with both poses from the same simulation.
// A returned position asks the caller to reset movement there, outside
// the gate sweep. A course without gates is untimed practice.
std::optional<glm::vec3> advance_surf_run(SurfRun& run, const MapMarkers& map,
                                          const glm::vec3& spawn, const PlayerState& before,
                                          const PlayerState& after,
                                          SurfAction action = SurfAction::None,
                                          bool paused = false);

}  // namespace game
