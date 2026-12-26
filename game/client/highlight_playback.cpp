#include "game/client/highlight_playback.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <iterator>
#include <numbers>
#include <span>
#include <utility>

#include "engine/core/log.h"
#include "game/client/hud_bindings.h"
#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/player_color.h"

namespace game {
namespace {

void sample(HighlightPlayback::Actor& actor, const HighlightTrack& track, float tick, bool hero) {
    const auto& poses = track.samples;
    const auto next =
        std::upper_bound(poses.begin(), poses.end(), tick,
                         [](float t, const HighlightSample& pose) { return t < pose.tick; });
    const auto& a = next == poses.begin() ? poses.front() : *std::prev(next);
    actor.present = hero || (next != poses.begin() &&
                             tick <= static_cast<float>(poses.back().tick + kSnapshotDivisor));
    actor.state.position = a.position;
    actor.state.velocity = {};
    actor.state.on_ground = (a.flags & kFlagOnGround) != 0;
    actor.state.crouching = (a.flags & kFlagCrouching) != 0;
    actor.alive = (a.flags & kFlagAlive) != 0;
    actor.slot = a.slot;
    actor.yaw = a.yaw;
    actor.pitch = a.pitch;
    // A respawn must never lerp a body or the hero camera across the map.
    if (next == poses.end() || next == poses.begin() || ((a.flags ^ next->flags) & kFlagAlive) ||
        glm::distance(a.position, next->position) > 3.0f)
        return;
    const float span = static_cast<float>(next->tick - a.tick);
    const float weight = (tick - a.tick) / span;
    actor.state.position = glm::mix(a.position, next->position, weight);
    actor.state.velocity = (next->position - a.position) / (span * kTickSeconds);
    actor.yaw += weight * std::remainder(next->yaw - a.yaw, 2.0f * std::numbers::pi_v<float>);
    actor.pitch = std::lerp(a.pitch, next->pitch, weight);
}

}  // namespace

void HighlightPlayback::advance(NetClient& net, float dt, bool skip) {
    if (auto clip = net.take_highlight()) {
        *this = {};
        clip_ = std::move(clip);
        for (const auto& track : clip_->tracks) {
            actors_[track.id].color =
                free_for_all(net.match_mode()) ? player_color(track.id) : ui::team_tint(track.team);
            if (track.id == hero_id()) {
                name_ = track.name;
                // A hero who joined mid-window has no view before this tick.
                const auto start = track.samples.front().tick;
                if (start > kSnapshotDivisor)
                    tick_ = static_cast<float>(start);
            }
        }
        while (next_event_ < clip_->events.size() && clip_->events[next_event_].tick < tick_)
            ++next_event_;
        eng::log::info("Play of the Game: {} ({} ticks)", name_, clip_->duration_ticks);
    } else if (clip_) {
        tick_ += dt / kTickSeconds;
    } else {
        return;
    }
    // Hold briefly on the final kill. The server's end timer always wins,
    // even for a stalled connection or a tab returning from the background.
    if (skip || net.match_phase() != MatchPhase::Ended || net.match_seconds() <= 10 ||
        tick_ > clip_->duration_ticks + 0.45f / kTickSeconds) {
        clip_.reset();
        return;
    }
    for (const auto& track : clip_->tracks)
        sample(actors_[track.id], track, std::min(tick_, static_cast<float>(clip_->duration_ticks)),
               track.id == hero_id());
    first_event_ = next_event_;
    while (next_event_ < clip_->events.size() && clip_->events[next_event_].tick <= tick_) {
        const auto& event = clip_->events[next_event_++];
        if (event.victim != kNoPlayer && event.actor == hero_id()) {
            ++eliminations_;
            last_kill_ = static_cast<float>(event.tick);
        }
    }
}

std::span<const HighlightEvent> HighlightPlayback::events() const {
    if (!clip_)
        return {};
    return std::span{clip_->events}.subspan(first_event_, next_event_ - first_event_);
}

eng::Camera HighlightPlayback::camera() const {
    eng::Camera view;
    view.position = hero().state.position + glm::vec3{0, eye_height_for(hero().state), 0};
    view.yaw = hero().yaw;
    view.pitch = hero().pitch;
    view.clamp_angles();
    return view;
}

void HighlightPlayback::draw_card(const HudBindings& hints) const {
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto size = ImGui::GetIO().DisplaySize;
    if (size.x <= 0 || size.y <= 0)
        return;
    const float s = std::min(ui::scale(), size.x / 400.0f);
    const float width = std::min(size.x - 32 * s, 480 * s);
    const float x = (size.x - width) * 0.5f;
    const float y = size.y - 114 * s;
    draw->AddRectFilled({x, y}, {x + width, y + 88 * s}, ui::panel);
    const float progress = std::min(1.0f, tick_ / clip_->duration_ticks);
    draw->AddRectFilled({x, y}, {x + width * progress, y + 3 * s}, ui::accent);
    ui::text(draw, {x + 18 * s, y + 14 * s}, 17 * s, ui::accent, "PLAY OF THE GAME", {}, true);
    const float font = 32 * s;
    const float text_width = std::max(1.0f, ui::measure(font, name_, true).x);
    ui::text(draw, {x + 18 * s, y + 55 * s}, font * std::min(1.0f, (width - 220 * s) / text_width),
             ui::white, name_, {0, 0.5f}, true);
    ui::text(draw, {x + width - 18 * s, y + 16 * s}, 16 * s, ui::muted,
             std::format("{} TO SKIP", hints.skip()), {1, 0}, true);
    ui::text(draw, {x + width - 18 * s, y + 55 * s}, 21 * s, ui::white,
             std::format("{} PTS", clip_->score), {1, 0.5f}, true);
    const ImVec2 center{size.x * 0.5f, size.y * 0.5f};
    draw->AddCircleFilled(center, 2.0f * s, ui::white);
    if (tick_ - last_kill_ < 36.0f)
        ui::text(draw, {center.x, center.y + 44 * s}, 21 * s, ui::accent,
                 std::format("ELIMINATION  ×{}", eliminations_), {0.5f, 0.5f}, true);
}

}  // namespace game
