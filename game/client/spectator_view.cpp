#include "game/client/spectator_view.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

#include <glm/glm.hpp>

#include "game/client/scoreboard.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace game {

std::uint8_t SpectatorView::update(const std::map<std::uint8_t, NetPlayer>& players,
                                   double render_tick, const eng::PhysicsWorld& world,
                                   const eng::InputState& input, double dt, bool controls_enabled,
                                   bool mouse_captured, eng::Camera& camera,
                                   const MoveConfig& movement) {
    using eng::Key;
    const auto available = [&](std::uint8_t id) {
        const auto it = players.find(id);
        return it != players.end() && it->second.seen_in_snapshot && !it->second.history.empty();
    };
    // Start on a living player if possible. Keep a deliberate selection
    // through death and respawn, but replace a slot that actually left.
    if (!available(selected_)) {
        selected_ = kNoPlayer;
        for (const auto& [id, player] : players) {
            if (!available(id))
                continue;
            if (selected_ == kNoPlayer || player.alive)
                selected_ = id;
            if (player.alive)
                break;
        }
    }
    const bool was_free = free_;
    if (controls_enabled) {
        if (input.was_pressed(Key::F))
            free_ = !free_;
        if (input.was_pressed(Key::V)) {
            third_ = !third_;
            free_ = false;
        }
        const int direction = input.was_pressed(Key::E) - input.was_pressed(Key::Q);
        if (direction && selected_ != kNoPlayer) {
            do {
                selected_ =
                    static_cast<std::uint8_t>((selected_ + kMaxPlayers + direction) % kMaxPlayers);
            } while (!available(selected_));
            free_ = false;
        }
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (PlayerShortcut{id}.pressed(input) && available(id)) {
                selected_ = id;
                free_ = false;
                break;
            }
        }
    }

    first_person_ = false;
    if ((!free_ || !was_free) && selected_ != kNoPlayer) {
        const auto pose = players.at(selected_).history.sample(render_tick);
        const float height =
            (pose->flags & kFlagCrouching) ? movement.crouch_eye_height : movement.eye_height;
        camera.position = pose->position + glm::vec3{0, height, 0};
        camera.yaw = pose->yaw;
        camera.pitch = pose->pitch;
        const bool alive = (pose->flags & kFlagAlive) != 0;
        if (alive && !third_ && !free_) {
            first_person_ = true;
            return selected_;
        }

        // Like the theater camera, retract the boom at walls. Start free
        // flight back here as well so it never opens inside the player's head.
        const glm::vec3 boom{-std::sin(pose->yaw) * 4, 1.3f, std::cos(pose->yaw) * 4};
        const auto direction = glm::normalize(boom);
        const auto hit = world.raycast(camera.position, direction, glm::length(boom));
        camera.position += hit ? direction * std::max(0.0f, hit->distance - 0.18f) : boom;
        camera.pitch = -0.22f;
    }
    if (free_) {
        if (!was_free)
            fly_.camera = camera;
        if (controls_enabled)
            fly_.update(input, static_cast<float>(std::min(dt, 0.1)), mouse_captured);
        camera = fly_.camera;
    }
    return kNoPlayer;
}

}  // namespace game
