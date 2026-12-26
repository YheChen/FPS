#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include <glm/glm.hpp>

#include "engine/rendering/camera.h"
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
    bool active() const { return clip_.has_value(); }
    std::uint8_t hero_id() const { return clip_->hero; }
    const Actor& hero() const { return actors_[hero_id()]; }
    const Actor& actor(std::uint8_t id) const { return actors_[id]; }
    std::span<const HighlightEvent> events() const;
    eng::Camera camera() const;
    void draw_card(const HudBindings& hints) const;

private:
    std::optional<HighlightMsg> clip_;
    std::array<Actor, kMaxPlayers> actors_{};
    std::string name_;
    float tick_ = 0;
    std::size_t first_event_ = 0;
    std::size_t next_event_ = 0;
    std::uint16_t eliminations_ = 0;
    float last_kill_ = -60.0f;
};

}  // namespace game
