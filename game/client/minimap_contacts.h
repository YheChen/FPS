#pragma once

#include <array>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "engine/rendering/camera.h"
#include "game/shared/grenade.h"
#include "game/shared/protocol.h"

namespace game {

// Share the head anchor and line of sight test with nameplates. Receiving
// a pose through audio or the server's visibility grace is never evidence.
struct MinimapSight {
    const eng::PhysicsWorld& world;
    const eng::Camera& camera;
    std::span<const SmokeCloud> smoke;
    std::uint32_t tick;
    glm::mat4 projection = camera.view_projection();

    bool visible(glm::vec3 head) const;
    bool show_player(glm::vec3 head, bool teammate, bool uav) const {
        return teammate || uav || visible(head);
    }
};

inline glm::vec3 nameplate_head(glm::vec3 feet, bool crouching) {
    return feet + glm::vec3{0, crouching ? 1.05f : 1.65f, 0};
}

// Accept a shot once, where it was heard. Moving closer later must not
// reveal old shots. One mark per firing slot also bounds automatic fire.
class MinimapShots {
public:
    void listen(std::uint8_t viewer);
    void hear(std::uint8_t shooter, bool friendly, glm::vec3 from, glm::vec3 ear,
              std::uint32_t tick, float range = 60.0f);
    std::span<const glm::vec3> active(std::uint32_t tick);

private:
    struct Mark {
        glm::vec3 position{};
        std::uint32_t tick{};
        bool live = false;
    };
    std::uint8_t viewer_ = kNoPlayer;
    std::array<Mark, kMaxPlayers> marks_{};
    std::array<glm::vec3, kMaxPlayers> output_{};
};

}  // namespace game
