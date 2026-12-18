#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// Launch and impact events are reliable and ordered with each other. A
// snapshot travels independently and may arrive on either side of them.
class RocketViews {
public:
    std::span<const RocketView> active() const { return live_; }

    void launch(const FireEventMsg& fire) {
        if (fire.slot != kRocketSlot || fire.rays.empty() || live_.size() >= kMaxRockets)
            return;
        // The snapshot may already show this rocket partway downrange.
        if (std::any_of(live_.begin(), live_.end(), [&](const auto& rocket) {
                return rocket.shooter == fire.shooter &&
                       rocket.input_sequence == fire.input_sequence;
            }))
            return;
        if (live_.empty())
            elapsed_ = 0.0f;
        live_.push_back(
            {fire.shooter, fire.input_sequence, fire.from, fire.rays.front().to - fire.from});
    }

    void snapshot(std::vector<RocketView> rockets, std::uint32_t tick) {
        // Never resurrect a projectile when an impact overtook a snapshot.
        std::erase_if(impacts_, [tick](const auto& blast) { return tick > blast.tick; });
        std::erase_if(rockets, [&](const auto& rocket) {
            return std::any_of(impacts_.begin(), impacts_.end(),
                               [&](const auto& blast) { return matches(rocket, blast); });
        });
        live_ = std::move(rockets);
        elapsed_ = 0.0f;
    }

    void explode(const RocketExplodedMsg& blast) {
        std::erase_if(live_, [&](const auto& rocket) { return matches(rocket, blast); });
        if (impacts_.size() == kMaxRockets)
            impacts_.erase(impacts_.begin());
        impacts_.push_back(blast);
    }

    // Fill the space between samples of a confirmed launch for up to one
    // snapshot interval. Only the server resolves contact and splash.
    void advance(float seconds) {
        const float dt = std::min(seconds, kSnapshotDivisor * kTickSeconds - elapsed_);
        elapsed_ += dt;
        for (auto& rocket : live_)
            rocket.position += rocket.velocity * dt;
    }

private:
    static bool matches(const RocketView& rocket, const RocketExplodedMsg& blast) {
        return rocket.shooter == blast.shooter && rocket.input_sequence == blast.input_sequence;
    }

    std::vector<RocketView> live_;
    std::vector<RocketExplodedMsg> impacts_;
    float elapsed_ = 0.0f;
};

// Local +Z follows the flight direction. The crossed fins and hot exhaust
// keep a rocket readable from the firer's view as well as side-on.
template <class Cube>
void submit_rocket(const RocketView& rocket, glm::vec3 eye, float seconds, Cube cube) {
    if (glm::distance(eye, rocket.position) < 0.8f)
        return;  // keep the launch plume behind the first-person muzzle
    const auto forward = glm::normalize(rocket.velocity);
    const auto up = std::abs(forward.y) > 0.99f ? glm::vec3{1, 0, 0} : glm::vec3{0, 1, 0};
    const auto right = glm::normalize(glm::cross(up, forward));
    const glm::mat4 basis{glm::vec4{right, 0}, glm::vec4{glm::cross(forward, right), 0},
                          glm::vec4{forward, 0}, glm::vec4{rocket.position, 1}};
    const auto part = [&](float z, glm::vec3 size, glm::vec3 tint) {
        cube(glm::scale(glm::translate(basis, {0, 0, z}), size), tint);
    };
    constexpr glm::vec3 steel{0.15f, 0.17f, 0.18f};
    part(0, {0.11f, 0.11f, 0.38f}, steel);
    part(0.15f, {0.12f, 0.12f, 0.06f}, {1.0f, 0.30f, 0.03f});
    part(-0.14f, {0.24f, 0.035f, 0.12f}, steel);
    part(-0.14f, {0.035f, 0.24f, 0.12f}, steel);
    const float plume = 0.37f + 0.09f * std::sin(seconds * 59.0f);
    part(-0.19f - 0.5f * plume, {0.085f, 0.085f, plume}, {5.0f, 1.3f, 0.14f});
}

}  // namespace game
