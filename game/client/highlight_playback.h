#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

#include <glm/glm.hpp>

#include "engine/rendering/camera.h"
#include "game/client/highlight_timeline.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace game {

struct HudBindings;

class NetClient;

// The server still consumes inputs and sends live snapshots during results.
// Keep the clip's clock, names and poses separate from those live slots.
class HighlightPlayback {
public:
    struct Actor {
        PlayerState state;
        float yaw = 0;
        float pitch = 0;
        std::uint8_t slot = 0;
        bool alive = false;
        bool present = false;
        glm::vec3 color{};
    };

    void advance(NetClient& net, float dt, bool skip);
    bool can_replay(const NetClient& net) const;
    void request_replay() { timeline_.request_replay(); }
    bool active() const { return timeline_.active(); }
    std::uint8_t hero_id() const { return timeline_.clip().hero; }
    const Actor& hero() const { return actors_[hero_id()]; }
    const Actor& actor(std::uint8_t id) const { return actors_[id]; }
    std::span<const HighlightEvent> events() const { return timeline_.events(); }
    eng::Camera camera() const;
    void draw_card(const HudBindings& hints) const;

private:
    HighlightTimeline timeline_;
    std::array<Actor, kMaxPlayers> actors_{};
    std::string name_;
};

}  // namespace game
