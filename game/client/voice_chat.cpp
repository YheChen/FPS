#include "game/client/voice_chat.h"

#include <imgui.h>

#include <format>
#include <utility>

#include "engine/audio/audio_engine.h"
#include "engine/physics/physics_world.h"
#include "engine/rendering/camera.h"
#include "game/client/match_hud.h"
#include "game/client/match_panels.h"
#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/grenade.h"

namespace game {

VoiceChat::~VoiceChat() {
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        forget(id);
}

void VoiceChat::forget(std::uint8_t id) {
    if (id >= kMaxPlayers)
        return;
    auto& peer = speakers_[id];
    if (mixer_ && peer.decoder)
        mixer_->stop_voice(id);
    peer.decoder.reset();
    peer.jitter = {};
    peer.active_until = 0.0;
    peer.muted = false;
}

void VoiceChat::set_muted(std::uint8_t id, bool value) {
    if (id >= kMaxPlayers)
        return;
    forget(id);
    speakers_[id].muted = value;
}

bool VoiceChat::muted(std::uint8_t id) const {
    return id < kMaxPlayers && speakers_[id].muted;
}

bool VoiceChat::talking(std::uint8_t id) const {
    return id < kMaxPlayers && speakers_[id].active_until > clock_.elapsed();
}

void VoiceChat::receive(VoiceFrameMsg frame) {
    if (frame.player_id >= kMaxPlayers || muted(frame.player_id) || !valid_voice_packet(frame.opus))
        return;
    auto& peer = speakers_[frame.player_id];
    peer.jitter.push(std::move(frame), clock_.elapsed());
}

void VoiceChat::update(NetClient& net, eng::AudioEngine* mixer, glm::vec3 listener, bool pressed,
                       bool held, float volume) {
    mixer_ = mixer;
    const double now = clock_.elapsed();
    // Require a fresh press. Closing chat or resuming a match with V still
    // down must not start recording.
    transmitting_ = held && (transmitting_ || pressed);
    mic_.set_active(transmitting_);
    VoicePcm pcm;
    if (!mic_.ready()) {
        encoder_.reset();
        speakers_[net.my_id()].active_until = 0.0;
    } else {
        if (!encoder_)
            encoder_.emplace();
        while (mic_.read(pcm)) {
            auto bytes = encoder_->encode(pcm);
            if (!bytes.empty()) {
                net.send_voice({kNoPlayer, sequence_++, std::move(bytes)});
                speakers_[net.my_id()].active_until = now + 0.2;
            }
        }
    }

    for (const auto& [id, player] : net.players()) {
        if (id == net.my_id() || id >= kMaxPlayers)
            continue;
        auto& peer = speakers_[id];
        if (peer.muted)
            continue;
        while (auto frame = peer.jitter.pop(now)) {
            if (!peer.decoder)
                peer.decoder.emplace();
            if (!peer.decoder->decode(frame->opus, pcm))
                continue;
            peer.active_until = now + 0.25;
            if (mixer_) {
                // No extra coordinates travel with voice. If fog of war
                // suppressed the snapshot, don't pan from a stale position.
                const auto position =
                    player.seen_in_snapshot ? player.position + glm::vec3{0, 1.5f, 0} : listener;
                mixer_->play_voice(id, pcm, position, volume);
            }
        }
        if (peer.decoder && now >= peer.active_until) {
            if (mixer_)
                mixer_->stop_voice(id);
            peer.decoder.reset();
        }
    }
}

void VoiceChat::draw(const NetClient& net, const eng::Camera& camera,
                     const eng::PhysicsWorld& world, double render_tick,
                     std::uint8_t watching) const {
    if (transmitting_) {
        const auto s = ui::scale();
        auto* draw = ImGui::GetBackgroundDrawList();
        const float x = ImGui::GetIO().DisplaySize.x * 0.5f;
        const float y = ImGui::GetIO().DisplaySize.y * 0.75f;
        draw->AddRectFilled({x - 82 * s, y - 14 * s}, {x + 82 * s, y + 14 * s}, ui::panel);
        ui::text(draw, {x, y}, 16 * s, ui::accent, mic_.ready() ? "MIC ON" : "MIC NOT READY",
                 {0.5f, 0.5f}, true);
    }
    for (const auto& [id, player] : net.players()) {
        if (!talking(id) || id == net.my_id() || id == watching || !player.seen_in_snapshot)
            continue;
        const auto pose = player.history.sample(render_tick);
        if (!pose || !(pose->flags & kFlagAlive))
            continue;
        const auto head =
            pose->position + glm::vec3{0, (pose->flags & kFlagCrouching) ? 1.05f : 1.65f, 0};
        const auto offset = head - camera.position;
        const auto distance = glm::length(offset);
        if (distance < 0.01f || world.raycast(camera.position, offset / distance, distance) ||
            smoke_blocks(net.smoke_clouds(), camera.position, head, net.server_tick()))
            continue;
        draw_world_label(camera, head + glm::vec3{0, 0.4f, 0},
                         std::format("TALKING   {}", player.name), match_player_color(net, id));
    }
}
}  // namespace game
