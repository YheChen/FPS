#include "game/server/server_game.h"

#include <cmath>
#include <cstdint>
#include <initializer_list>

#include <glm/glm.hpp>

#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "engine/physics/physics_world.h"
#include "game/shared/cosmetics.h"
#include "game/shared/hitscan.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

// Keep a 1.15 m decal on one plane. A centre hit on a narrow post or next
// to an opening must not put the rest of the image in mid-air.
bool fits_spray(const eng::PhysicsWorld& world, const eng::RayHit& hit) {
    constexpr float half_size = kSprayDiameter * 0.5f;
    const auto right = glm::normalize(glm::cross(glm::vec3{0, 1, 0}, hit.normal));
    const auto up = glm::cross(hit.normal, right);
    for (const float x : {-half_size, half_size}) {
        for (const float y : {-half_size, half_size}) {
            const auto corner = hit.position + right * x + up * y;
            const auto support = world.raycast(corner + hit.normal * 0.03f, -hit.normal, 0.06f);
            if (!support || glm::dot(support->normal, hit.normal) < 0.999f ||
                glm::distance(support->position, corner) > 0.005f)
                return false;
        }
    }
    return true;
}

}  // namespace

void ServerGame::handle_equip(std::uint8_t id, Cosmetics choice, eng::IServerTransport& net) {
    auto& player = *players_[id];
    if (!cosmetic_store_ || player.is_bot || player.profile.empty() ||
        (player.last_equip && tick_ - *player.last_equip < 15))
        return;
    player.last_equip = tick_;
    const auto before = profile_progress(id);
    const bool changed =
        before.equipped != choice && cosmetic_store_->equip_cosmetics(player.profile, choice);
    eng::ByteWriter writer;
    write(writer, changed ? profile_progress(id) : before);
    if (changed) {
        player.cosmetic_dirty = true;
        broadcast_reliable({writer.data().begin(), writer.data().end()}, net);
    } else {
        // A denied or unchanged request can only refresh the owner's screen.
        net.send(player.peer, writer.data(), eng::NetChannel::Reliable, true);
    }
}

void ServerGame::handle_spray(std::uint8_t id, eng::IServerTransport& net) {
    auto& player = *players_[id];
    if (!cosmetic_store_ || player.is_bot || player.profile.empty() || !player.alive ||
        player.observing || player.down.bleed_ticks || player.blind_ticks ||
        phase_ == MatchPhase::Ended || (round_mode(mode()) && round_.phase == RoundPhase::Result) ||
        (player.last_spray && tick_ - *player.last_spray < 300) ||
        (player.last_spray_attempt && tick_ - *player.last_spray_attempt < 6))
        return;
    player.last_spray_attempt = tick_;
    const auto* record = cosmetic_store_->find_profile(player.profile);
    if (!record || record->equipped.spray == 0)
        return;

    // Only the button edge crosses the wire. The server chooses the art,
    // origin, view ray and first wall, with no rewind or client coordinates.
    const auto eye = player.state.position + glm::vec3{0, eye_height_for(player.state, move_), 0};
    const auto aim = view_direction(player.view_yaw, player.view_pitch);
    const auto hit = world_.raycast(eye, aim, 4.0f);
    if (!hit || std::abs(hit->normal.y) > 0.5f || glm::dot(hit->normal, aim) >= 0.0f ||
        !fits_spray(world_, *hit))
        return;

    player.last_spray = tick_;
    eng::ByteWriter writer;
    write(writer, SprayPlacedMsg{record->equipped.spray, hit->position, hit->normal});
    observe({writer.data().begin(), writer.data().end()});
    for (const auto& recipient : players_) {
        if (recipient && !recipient->is_bot &&
            glm::distance(recipient->state.position, hit->position) <= 32.0f)
            net.send(recipient->peer, writer.data(), eng::NetChannel::Reliable, true);
    }
}

}  // namespace game
