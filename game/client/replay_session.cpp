#include "game/client/replay_session.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

#include <glm/glm.hpp>

#include "engine/net/byte_buffer.h"
#include "game/client/mode_display.h"
#include "game/shared/player_movement.h"

namespace game {
namespace {
MapGeometry geometry(const Replay& replay, const eng::GltfModel& model, const MapMarkers& markers) {
    MapGeometry map{replay.map_path, {}, markers, replay.mode};
    for (const auto& node : model.nodes) {
        if (node.mesh < 0)
            continue;
        for (const auto& primitive : model.meshes[static_cast<std::size_t>(node.mesh)].primitives)
            map.meshes.emplace_back(primitive.mesh, node.transform);
    }
    return map;
}
}  // namespace

ReplaySession::ReplaySession(Replay input, const eng::GltfModel& model, const MapMarkers& markers)
    : replay(std::move(input)),
      map(geometry(replay, model, markers)),
      cursor(map, replay),
      names(cursor.names()) {}

void ReplaySession::collect() {
    const auto name = [&](std::uint8_t id) {
        return id < kMaxPlayers ? names[id] : std::string{"World"};
    };
    for (auto& entry : feed)
        entry.ttl -= kTickSeconds;
    while (!feed.empty() && feed.front().ttl <= 0)
        feed.pop_front();
    for (const auto& msg : cursor.messages()) {
        eng::ByteReader r{msg.data};
        const auto type = read_message_type(r);
        if (type == MessageType::FireEvent) {
            if (auto shot = read_fire_event(r))
                shots.push_back(std::move(*shot));
        } else if (type == MessageType::PlayerDied) {
            if (const auto death = read_player_died(r))
                feed.push_back({death->killer,
                                death->victim,
                                name(death->killer),
                                name(death->victim),
                                5,
                                false,
                                {},
                                death->source});
        } else if (type == MessageType::ObjectiveEvent) {
            if (const auto event = read_objective_event(r))
                feed.push_back({kNoPlayer,
                                kNoPlayer,
                                {},
                                {},
                                5,
                                false,
                                objective_event_text(*event, name(event->player))});
        } else if (type == MessageType::RocketExploded) {
            if (auto impact = read_rocket_exploded(r))
                rockets.push_back(*impact);
        } else if (type == MessageType::GrenadeExploded) {
            if (auto blast = read_grenade_exploded(r))
                blasts.push_back(*blast);
        }
    }
    while (feed.size() > 5)
        feed.pop_front();
}

void ReplaySession::advance(TheaterControls& controls, double dt) {
    shots.clear();
    blasts.clear();
    rockets.clear();
    if (controls.seek) {
        const auto goal = std::clamp(*controls.seek, replay.start_tick, replay.end_tick);
        const bool single_step = goal > cursor.tick() && goal - cursor.tick() == 1;
        if (goal < cursor.tick())
            cursor.restart();
        if (!single_step)
            feed.clear();
        debt_ = 0;
        // Wall time only bounds work between paints. Every simulated tick
        // still runs, in order, even for a backwards seek.
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(12);
        while (cursor.tick() < goal && std::chrono::steady_clock::now() < until)
            cursor.step();
        if (cursor.tick() == goal) {
            if (single_step)
                collect();
            controls.seek.reset();
        }
    } else if (!controls.paused && dt > 0) {
        debt_ += std::min(dt, 0.25) * kTickRate * controls.speed;
        while (debt_ >= 1 && !cursor.finished()) {
            cursor.step();
            collect();
            --debt_;
        }
    }
    if (cursor.finished() && !controls.seek) {
        controls.paused = true;
        if (cursor.checksum() != replay.checksum)
            controls.error = "Simulation differs from the recording";
    }
    names = cursor.names();
    follow = static_cast<std::uint8_t>(controls.follow);
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        actors[id] = cursor.actor(id);
}

bool ReplaySession::camera(const TheaterControls& controls, const eng::PhysicsWorld& world,
                           eng::Camera& out) const {
    const auto& p = subject();
    if (controls.view == ReplayView::Free || !p.active)
        return false;
    const auto head = p.state.position + glm::vec3{0, eye_height_for(p.state), 0};
    out.position = head;
    out.yaw = p.yaw + p.loadout.recoil.yaw;
    out.pitch = p.pitch + p.loadout.recoil.pitch;
    if (!first_person(controls)) {
        const glm::vec3 boom{-std::sin(p.yaw) * 4, 1.3f, std::cos(p.yaw) * 4};
        const auto direction = glm::normalize(boom);
        const auto hit = world.raycast(head, direction, glm::length(boom));
        out.position += hit ? direction * std::max(0.0f, hit->distance - 0.18f) : boom;
        out.pitch = -0.22f;
    }
    return true;
}
}  // namespace game
