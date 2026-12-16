#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/protocol.h"

namespace game {

struct ObjectiveLayout {
    std::array<glm::vec3, 2> bases;
    std::array<glm::vec3, 3> points;
};

// Feet coordinates, in the same space as the spawn nodes in gen_arena.py.
ObjectiveLayout objective_layout(std::string_view map);
std::optional<MatchMode> match_mode_from_name(std::string_view name);

struct Contestant {
    Team team = Team::A;
    glm::vec3 position{0.0f};
    bool alive = false;
};
using Contestants = std::array<Contestant, kMaxPlayers>;

// The server advances this once, after everyone's movement and combat.
// All ties use slot order except that a friendly return wins a simultaneous touch.
struct Objectives {
    ObjectiveLayout layout{};
    ObjectiveState state{};
    std::array<std::uint16_t, 2> scores{};
    std::array<int, 3> held_ticks{};

    void reset(MatchMode mode, std::string_view map);
    std::optional<ObjectiveEventMsg> drop(std::uint8_t id, glm::vec3 position);
    std::vector<ObjectiveEventMsg> advance(const Contestants& players);
    bool won() const;
};

}  // namespace game
