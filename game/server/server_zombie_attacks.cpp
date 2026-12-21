#include "game/server/server_game.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "engine/net/byte_buffer.h"
#include "game/shared/grenade.h"
#include "game/shared/penetration.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

namespace game {
namespace {
constexpr std::uint16_t kFlightLimit = 120;
constexpr std::uint16_t kPulseTicks = 30;
constexpr float kAcidDamage = 8.0f;
constexpr float kGlobRadius = 0.075f;
}  // namespace

std::vector<AcidView> ServerGame::acid() const {
    std::vector<AcidView> views;
    views.reserve(acid_.size());
    for (const auto& drop : acid_)
        views.push_back(drop.view);
    return views;
}

ZombieBossView ServerGame::boss() const {
    for (const auto& zombie : zombies_)
        if (zombie && zombie->kind == ZombieKind::Boss && zombie->state != ZombieState::Dying)
            return zombie_boss_view(*zombie);
    return {};
}

void ServerGame::burst_bloater(glm::vec3 origin, std::uint8_t attacker,
                               eng::IServerTransport& net) {
    // Each killed bloater adds at most one blast. Resolve chain reactions
    // iteratively in pool order, inheriting the first kill's credit.
    bursts_.push_back(origin);
    if (bursts_.size() != 1)
        return;
    for (std::size_t i = 0; i < bursts_.size(); ++i) {
        const auto point = bursts_[i];
        eng::ByteWriter writer;
        write(writer,
              GrenadeExplodedMsg{next_grenade_id_++, kNoPlayer, point, GrenadeKind::Frag, tick_});
        broadcast_reliable({writer.data().begin(), writer.data().end()}, net);
        frag_blast(point, attacker, Team::B, KillSource::Zombie, net);
    }
    bursts_.clear();
}

void ServerGame::launch_acid(const Zombie& zombie) {
    if (acid_.size() >= kMaxAcid)
        return;
    const auto mouth = zombie.position + glm::vec3{0, zombie_height(zombie.kind) * 0.85f, 0};
    const auto gap = zombie.aim - mouth;
    // Aim where the player was when the warning started. Solve the low
    // arc for gravity applied at the start of each simulation step.
    const auto flight = std::clamp(glm::length(glm::vec2{gap.x, gap.z}) / 15.0f, 0.45f, 0.8f);
    auto velocity = gap / flight;
    velocity.y += 0.5f * kGrenadeGravity * (flight + kTickSeconds);
    acid_.push_back({{mouth, kFlightLimit, false}, velocity});
}

void ServerGame::step_acid(eng::IServerTransport& net) {
    for (auto& drop : acid_) {
        auto& view = drop.view;
        --view.ticks;
        if (!view.landed) {
            drop.velocity.y -= kGrenadeGravity * kTickSeconds;
            if (!step_projectile(view.position, drop.velocity, kGlobRadius, world_))
                continue;
            // A wall catches the glob on its near side. Pool on the surface
            // below that point, never through the wall or on the ceiling.
            const auto floor = world_.raycast(view.position, {0, -1, 0}, 8.0f);
            if (!floor || floor->normal.y < 0.5f) {
                view.ticks = 0;
                continue;
            }
            view.position = floor->position;
            view.landed = true;
            view.ticks = kAcidTicks;
            drop.velocity = {};
            continue;
        }
        // Half a second to step off the new pool, then eight pulses per
        // pool. A rail or partition through it shields the other side.
        if (view.ticks % kPulseTicks != 0)
            continue;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            const auto& player = players_[id];
            if (!player || !player->alive)
                continue;
            const auto delta = player->state.position - view.position;
            if (std::abs(delta.y) > 0.5f ||
                delta.x * delta.x + delta.z * delta.z > kAcidRadius * kAcidRadius)
                continue;
            const glm::vec3 ankle{0, 0.2f, 0};
            if (blast_visible(world_, view.position + ankle, player->state.position + ankle))
                damage_player(id, kNoPlayer, kAcidDamage, HitZone::Torso, net, KillSource::Zombie);
        }
    }
    std::erase_if(acid_, [](const Acid& drop) { return drop.view.ticks == 0; });
}
}  // namespace game
