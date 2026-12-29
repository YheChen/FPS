#pragma once

#include <cstdint>

namespace game {

enum class ClientMode : std::uint8_t {
    Menu,  // lobby, settings and controls
    Editor,
    Offline,     // practice range (targets)
    Surf,        // unarmed ramp practice
    Online,      // connected to a server
    Replay,      // watching a recorded match, no local player
    MapPreview,  // static screenshot, without practice targets
};

}  // namespace game
