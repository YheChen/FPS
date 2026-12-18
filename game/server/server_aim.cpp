#include "game/server/server_game.h"

#include <cstdint>
#include <format>
#include <string>
#include <utility>

#include <glm/glm.hpp>

#include "engine/core/log.h"
#include "game/shared/hitscan.h"
#include "game/shared/weapon.h"

namespace game {

AimSample ServerGame::aim_sample(std::uint8_t id, const InputCommand& command, bool held) const {
    const auto& p = *players_[id];
    AimSample sample;
    sample.tick = timeline_tick();
    sample.yaw = command.yaw;
    sample.pitch = command.pitch;
    sample.trigger = held;
    sample.recoil_yaw = p.kick_yaw;
    sample.recoil_pitch = p.kick_pitch;
    if (p.blind_ticks != 0)
        return sample;

    // Use the crosshair just before this shot's recoil. Timing uses the
    // same visible intervals as replication (bot sight for synthetic inputs).
    // Never treat the half-second stale visibility hold as a fresh sighting.
    const auto ray = recoiled_direction(p.loadout, command.yaw, command.pitch);
    const auto eye = p.state.position + glm::vec3{0, eye_height_for(p.state), 0};
    const auto view = clamp_rewind_tick(p.view_tick, tick_);
    float alignment = 0.94f;
    for (std::uint8_t target = 0; target < kMaxPlayers; ++target) {
        if (target == id || !players_[target] || !players_[target]->alive ||
            (!free_for_all(mode()) && players_[target]->team == p.team))
            continue;
        const auto& other = *players_[target];
        const auto feet = other.history.at(view).value_or(other.state.position);
        const bool crouching = other.history.crouching_at(view).value_or(other.state.crouching);
        const auto& shape = other.controller->config();
        const float height = crouching ? shape.crouch_height : shape.height;
        const auto hit = ray_vertical_capsule(eye, ray, feet, shape.radius, height);
        if (hit && (sample.target == kNoPlayer || *hit < sample.distance)) {
            if (world_.raycast(eye, ray, *hit) ||
                smoke_blocks(smoke_, eye, eye + ray * *hit, tick_))
                continue;
            sample.target = target;
            sample.distance = *hit;
            if (const auto since = p.visible_since[target])
                sample.visible_ticks = tick_ - since + 1;
            else
                sample.visible_ticks = 0;
        } else if (held && sample.target == kNoPlayer && p.visible_since[target]) {
            // A miss can only be attributed to a range when at least one
            // visible opponent is close to the aim direction.
            const auto delta = feet + glm::vec3{0, 0.7f * height, 0} - eye;
            const auto distance = glm::length(delta);
            if (distance > 0 && glm::dot(ray, delta) > alignment * distance) {
                alignment = glm::dot(ray, delta) / distance;
                sample.distance = distance;
            }
        }
    }
    return sample;
}

void ServerGame::reset_aim(std::uint8_t id, bool new_player) {
    if (new_player) {
        aim_[id] = {};
        reported_.reset(id);
    } else {
        aim_[id].reset_life();
    }
    auto& p = *players_[id];
    p.kick_yaw = p.kick_pitch = 0;
    p.visible_since = {};
}

AimReport ServerGame::aim_report(std::uint8_t id) const {
    if (id >= kMaxPlayers || !players_[id])
        return {};
    return aim_[id].report(aim_);
}

void ServerGame::check_aim(std::uint8_t id) {
    if (!players_[id] || reported_.test(id) || replaying_ || phase_ == MatchPhase::Warmup)
        return;
    const auto report = aim_report(id);
    if (!report.flagged)
        return;
    reported_.set(id);
    const auto& p = *players_[id];
    const auto text = std::format("tick {} slot {} peer {} '{}' score {} {}", timeline_tick(), id,
                                  p.peer, p.name, report.score, report.evidence);
    eng::log::warn("Aim review on {}: {}", map_name_, text);
    // Preserve the first threshold crossing even if the player disconnects.
    if (reports_.size() + text.size() + 1 <= 32768) {
        reports_ += text;
        reports_ += '\n';
    }
}

std::string ServerGame::suspects() const {
    std::string out = reports_;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || reported_.test(id))
            continue;
        const auto report = aim_report(id);
        if (report.flagged)
            out += std::format("slot {} '{}' score {} {}\n", id, players_[id]->name, report.score,
                               report.evidence);
    }
    if (!previous_reports_.empty())
        out += "Previous match:\n" + previous_reports_;
    return out;
}

void ServerGame::set_review_sink(ReviewSink sink) {
    review_sink_ = std::move(sink);
    if (review_sink_ && phase_ == MatchPhase::Playing && !recording_)
        begin_replay(false);
}

void ServerGame::flush_review() {
    if (reviewed_ || replaying_)
        return;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        check_aim(id);
    reviewed_ = true;
    if (!review_sink_ || reports_.empty())
        return;
    if (recording_)
        review_sink_(*recording_,
                     std::format("Start tick {} at 60 Hz\n{}", recording_->start_tick, reports_));
    else
        eng::log::warn("Aim review unavailable: match exceeded recording limits");
}
}  // namespace game
