#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/rendering/texture.h"
#include "game/client/minimap_plan.h"
#include "game/shared/protocol.h"

namespace game {

struct MapMarkers;
class NetClient;
class PingMarkers;
struct Settings;

// Already filtered for the player whose eyes the camera is using. Objective
// carriers must come from this same list, even if their snapshot has a pose.
struct MinimapPlayer {
    std::uint8_t id;
    glm::vec3 feet;
    float yaw;
    bool enemy;
};

struct MinimapFrame {
    glm::vec3 feet{0.0f};
    float yaw = 0.0f;
    std::uint8_t viewer_id = kNoPlayer;
    int uav_ticks = 0;
    std::span<const MinimapPlayer> players{};
    std::span<const glm::vec3> shots{};
    const PingMarkers* pings = nullptr;
};

class MinimapHud {
public:
    void upload(MinimapPlan plan);
    void draw(const MinimapFrame& frame, const Settings& settings, const NetClient* net,
              const MapMarkers& markers, bool touch) const;

private:
    MinimapPlan plan_;
    std::vector<eng::Texture2D> textures_;
};

}  // namespace game
