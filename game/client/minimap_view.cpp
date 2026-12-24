#include "game/client/minimap_view.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "engine/core/log.h"
#include "game/client/net_client.h"
#include "game/client/ping.h"
#include "game/client/settings.h"
#include "game/shared/protocol.h"

namespace game {

void MinimapView::begin_frame() {
    pending_.fill(std::nullopt);
}

void MinimapView::reset() {
    begin_frame();
    shots_ = {};
    traced_ = false;
}

void MinimapView::fired(std::uint8_t shooter, glm::vec3 from, float range) {
    if (shooter < pending_.size())
        pending_[shooter] = Shot{from, range};
}

void MinimapView::draw(const NetClient& net, std::uint8_t watched, const eng::Camera& camera,
                       glm::vec3 feet, const MoveConfig& movement, double render_tick,
                       const eng::PhysicsWorld& world, const PingMarkers& pings,
                       const Settings& settings, const MapMarkers& markers, bool touch,
                       bool trace) {
    const auto viewer = watched == kNoPlayer ? net.my_id() : watched;
    shots_.listen(viewer);
    if (viewer == kNoPlayer || (!net.self_alive() && watched == kNoPlayer))
        return;
    eng::Camera eye = camera;
    Team team = net.my_team();
    if (watched != kNoPlayer) {
        const auto it = net.players().find(watched);
        if (it == net.players().end() || !it->second.seen_in_snapshot || !it->second.alive)
            return;
        const auto pose = it->second.history.sample(render_tick);
        if (!pose || !(pose->flags & kFlagAlive))
            return;
        feet = pose->position;
        team = it->second.team;
        const auto height =
            (pose->flags & kFlagCrouching) ? movement.crouch_eye_height : movement.eye_height;
        eye.position = feet + glm::vec3{0, height, 0};
        eye.yaw = pose->yaw;
        eye.pitch = pose->pitch;
    }

    // A public spectator snapshot carries no team-private scanner or ping
    // stream. Never infer a UAV from the size of the replicated player list.
    const auto uav = !net.spectator() && (watched == kNoPlayer || team == net.my_team())
                         ? static_cast<int>(net.uav_ticks())
                         : 0;
    std::array<MinimapPlayer, kMaxPlayers> players{};
    std::size_t count = 0;
    const MinimapSight sight{world, eye, net.smoke_clouds(), net.server_tick()};
    for (const auto& [id, actor] : net.players()) {
        if (id == viewer || id >= pending_.size())
            continue;
        const bool teammate = !free_for_all(net.match_mode()) && team == actor.team;
        if (const auto& shot = pending_[id])
            shots_.hear(id, teammate, shot->from, eye.position, net.server_tick(), shot->range);
        if (!actor.seen_in_snapshot || !actor.alive)
            continue;
        const auto pose = actor.history.sample(render_tick);
        if (!pose || !(pose->flags & kFlagAlive))
            continue;
        const auto head = nameplate_head(pose->position, (pose->flags & kFlagCrouching) != 0);
        const bool visible = sight.show_player(head, teammate, false);
        // Exposed targets move with their rendered poses. A contact only
        // the UAV supplies updates once per sweep, like the old radar.
        if (!visible && uav > 0) {
            const auto elapsed = (60 - uav % 60) % 60;
            const auto scan =
                actor.history.sample(static_cast<double>(net.server_tick()) - elapsed);
            if (scan && (scan->flags & kFlagAlive))
                players[count++] = {id, scan->position, scan->yaw, true};
            continue;
        }
        if (trace && !traced_ && !teammate && !visible) {
            const auto offset = head - eye.position;
            const float distance = glm::length(offset);
            if (distance > 0.01f && world.raycast(eye.position, offset / distance, distance)) {
                eng::log::info("Minimap: wall contact hidden, UAV filter admits it: {}",
                               sight.show_player(head, false, true));
                traced_ = true;
            }
        }
        if (visible)
            players[count++] = {id, pose->position, pose->yaw, !teammate};
    }
    const MinimapFrame frame{feet,
                             eye.yaw,
                             viewer,
                             uav,
                             std::span<const MinimapPlayer>(players.data(), count),
                             shots_.active(net.server_tick()),
                             net.spectator() ? nullptr : &pings};
    hud.draw(frame, settings, &net, markers, touch);
}

}  // namespace game
