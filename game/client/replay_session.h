#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/camera.h"
#include "game/client/match_panels.h"
#include "game/client/theater_controls.h"
#include "game/server/match_replay.h"

namespace game {

// Geometry and replay own the data borrowed by the cursor. Keep all three
// alive even across a rewind. No connection to the live server is opened.
class ReplaySession {
public:
    ReplaySession(Replay input, const eng::GltfModel& model, const MapMarkers& markers);
    ReplaySession(const ReplaySession&) = delete;
    ReplaySession& operator=(const ReplaySession&) = delete;

    void advance(TheaterControls& controls, double dt);
    bool camera(const TheaterControls& controls, const eng::PhysicsWorld& world,
                eng::Camera& out) const;
    const ReplayActor& subject() const { return actors[follow]; }
    bool first_person(const TheaterControls& controls) const {
        return controls.view == ReplayView::First && subject().active && subject().alive;
    }

    std::uint8_t my_id() const { return follow; }
    bool same_team(std::uint8_t id) const {
        return id < kMaxPlayers && !free_for_all(replay.mode) && actors[id].team == subject().team;
    }
    std::vector<SentryView> sentries() const { return cursor.sentries(); }
    Replay replay;
    MapGeometry map;
    MatchReplay cursor;
    ReplayNames names;
    std::array<ReplayActor, kMaxPlayers> actors{};
    std::uint8_t follow = 0;
    std::deque<KillFeedEntry> feed;
    std::vector<FireEventMsg> shots;
    std::vector<GrenadeExplodedMsg> blasts;
    std::vector<RocketExplodedMsg> rockets;

private:
    void collect();
    double debt_ = 0;
};
}  // namespace game
