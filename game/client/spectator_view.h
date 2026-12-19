#pragma once

#include <cstdint>
#include <map>

#include "engine/physics/physics_world.h"
#include "engine/platform/input.h"
#include "engine/rendering/camera.h"
#include "game/client/fly_camera.h"
#include "game/client/net_client.h"
#include "game/shared/move_config.h"
#include "game/shared/protocol.h"

namespace game {

class SpectatorView {
public:
    // Sample the same delayed poses as the renderer. The caller supplies a
    // fallback camera at a spawn for an empty room. Return the body to hide.
    std::uint8_t update(const std::map<std::uint8_t, NetPlayer>& players, double render_tick,
                        const eng::PhysicsWorld& world, const eng::InputState& input, double dt,
                        bool controls_enabled, bool mouse_captured, eng::Camera& camera,
                        const MoveConfig& movement = kMove);

    bool free() const { return free_; }
    bool first_person() const { return first_person_; }
    std::uint8_t follow() const { return free_ ? kNoPlayer : selected_; }

private:
    FlyCamera fly_;
    std::uint8_t selected_ = kNoPlayer;
    bool free_ = false;
    bool third_ = false;
    bool first_person_ = false;
};

}  // namespace game
