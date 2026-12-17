#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <initializer_list>
#include <numbers>

#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"

namespace game {

// Draw the touch targets in the same light and depth passes as pickups.
// The server owns positions, lifetimes and control. Only the spin is local.
template <class Cube>
void submit_objectives(const NetClient& net, float seconds, Cube cube) {
    const auto& state = net.objectives();
    if (net.match_phase() != MatchPhase::Playing || state.mode != net.match_mode())
        return;
    constexpr glm::vec3 up{0, 1, 0};
    if (state.mode == MatchMode::KillConfirmed) {
        for (const auto& tag : state.tags) {
            const float angle = seconds * 2.0f + static_cast<float>(tag.ticks) * 0.01f;
            const auto anchor = tag.position + up * (0.76f + 0.08f * std::sin(angle));
            auto frame = glm::rotate(glm::translate(glm::mat4{1.0f}, anchor), angle, up);
            frame = glm::rotate(frame, -0.32f, {0, 0, 1});
            cube(glm::scale(frame, {0.34f, 0.50f, 0.055f}), ui::team_tint(tag.team));
            // Metal eyelet and two stamped lines, visible on either face.
            cube(glm::scale(glm::translate(frame, {0, 0.225f, 0}), {0.10f, 0.10f, 0.07f}),
                 glm::vec3{0.85f});
            for (const float y : {-0.10f, -0.02f})
                cube(glm::scale(glm::translate(frame, {0, y, 0}), {0.22f, 0.028f, 0.07f}),
                     glm::vec3{0.05f});
        }
    } else if (state.mode == MatchMode::Hardpoint) {
        const auto& hill = state.hill;
        const auto color = hill.contested            ? glm::vec3{1.0f, 0.72f, 0.08f}
                           : hill.owner == kNoPlayer ? glm::vec3{0.95f}
                                                     : ui::team_tint(static_cast<Team>(hill.owner));
        const auto center = glm::translate(glm::mat4{1.0f}, hill.position);
        constexpr int segments = 32;
        constexpr float step = 2.0f * std::numbers::pi_v<float> / segments;
        for (int i = 0; i < segments; ++i) {
            const auto frame = glm::rotate(center, static_cast<float>(i) * step, up);
            const auto edge = glm::translate(frame, {0, 0.035f, kPointRadius});
            cube(glm::scale(edge, {0.8f * kPointRadius * step, 0.06f, 0.12f}), color);
        }
    }
}

}  // namespace game
