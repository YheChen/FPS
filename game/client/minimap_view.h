#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "game/client/minimap_contacts.h"
#include "game/client/minimap_hud.h"
#include "game/shared/player_movement.h"

namespace game {

// Resolve contacts at the interpolated tick used by the scene. A spectator
// camera can be several metres behind the eyes of the player it follows.
class MinimapView {
public:
    MinimapHud hud;
    void reset();
    void begin_frame();
    void fired(std::uint8_t shooter, glm::vec3 from, float range = 60.0f);
    void draw(const NetClient& net, std::uint8_t watched, const eng::Camera& camera, glm::vec3 feet,
              const MoveConfig& movement, double render_tick, const eng::PhysicsWorld& world,
              const PingMarkers& pings, const Settings& settings, const MapMarkers& markers,
              bool touch, bool trace);

private:
    struct Shot {
        glm::vec3 from;
        float range;
    };
    std::array<std::optional<Shot>, kMaxPlayers> pending_{};
    MinimapShots shots_;
    bool traced_ = false;
};

}  // namespace game
