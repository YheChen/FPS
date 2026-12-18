#pragma once

#include <memory>
#include <string>

#include "engine/net/client_transport.h"
#include "game/shared/bot.h"
#include "game/shared/protocol.h"

namespace eng {
struct GltfModel;
}

namespace game {

struct BoxMap;
struct Arsenal;
struct MapMarkers;

// Owns the authoritative half of a single-player match. NetClient takes
// the other end of the connection and uses its usual prediction and HUD.
class LocalMatch {
public:
    LocalMatch();
    ~LocalMatch();

    std::unique_ptr<eng::IClientTransport> start(const std::string& path,
                                                 const eng::GltfModel& arena,
                                                 const MapMarkers& markers, const Arsenal& arsenal,
                                                 MatchMode mode, int bots, BotSkill skill,
                                                 std::string& error,
                                                 std::shared_ptr<const BoxMap> custom = {});
    bool active() const { return state_ != nullptr; }
    void stop();

    // Pass only unpaused frames. No elapsed wall time accumulates on pause.
    void advance(double frame_seconds);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace game
