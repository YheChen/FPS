#include "game/server/server_game.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/weapon.h"

namespace game {

void ServerGame::launch(std::uint8_t shooter, const InputCommand& command,
                        eng::IServerTransport& net) {
    if (rockets_.size() >= kMaxRockets)
        return;
    auto& player = *players_[shooter];
    const auto eye = player.state.position + glm::vec3{0, eye_height_for(player.state), 0};
    const auto direction = shot_direction(player.loadout, command.yaw, command.pitch);
    auto& rocket = rockets_.emplace_back(
        launch_rocket(shooter, command.sequence, player.team, eye, direction));
    if (owns_weapon(player.loadout.upgrades, player.loadout.slot))
        rocket.damage_scale = kZombieUpgradeDamage;
    FireEventMsg event;
    event.shooter = shooter;
    event.slot = player.loadout.slot;
    event.input_sequence = command.sequence;
    event.from = eye;
    event.rays.push_back({eye + rocket.view.velocity, kNoPlayer});
    if (phase_ == MatchPhase::Playing) {
        ++player.stats.shots;
        highlight_.fire(tick_, event);
    }
    eng::ByteWriter writer;
    write(writer, event);
    broadcast_reliable({writer.data().begin(), writer.data().end()}, net);
    eng::log::debug("Rocket launched by {} at tick {} input {}", shooter, tick_, command.sequence);
}

void ServerGame::step_rockets(eng::IServerTransport& net) {
    if (rockets_.empty())
        return;

    // Sum simultaneous impulses once in flight order. Replays also run
    // this step, including when several blasts land on one tick.
    std::array<glm::vec3, kMaxPlayers> impulses{};
    std::vector<RocketTarget> targets;
    targets.reserve(2 * kMaxPlayers);
    for (auto it = rockets_.begin(); it != rockets_.end();) {
        const auto shooter = it->view.shooter;
        const bool ffa = free_for_all(mode());
        targets.clear();
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            const auto& player = players_[id];
            if (id != shooter && player && player->alive && (ffa || player->team != it->team)) {
                const auto& config = player->controller->config();
                targets.push_back({player->state.position, config.radius,
                                   player->state.crouching ? config.crouch_height : config.height});
            }
            if (sentries_[id] && (ffa || sentries_[id]->team != it->team))
                targets.push_back({sentries_[id]->view.position - glm::vec3{0, kSentryRadius, 0},
                                   kSentryRadius, 2.0f * kSentryRadius});
        }
        for (const auto& zombie : zombies_)
            if (zombie && zombie->state != ZombieState::Dying)
                targets.push_back({zombie_body(*zombie), zombie_radius(zombie->kind),
                                   zombie_height(zombie->kind)});
        if (!step_rocket(*it, world_, targets)) {
            ++it;
            continue;
        }

        const auto position = it->view.position;
        eng::ByteWriter writer;
        write(writer, RocketExplodedMsg{shooter, it->view.input_sequence, position, tick_});
        broadcast_reliable({writer.data().begin(), writer.data().end()}, net);
        bool hit = false;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (sentries_[id] && (ffa || sentries_[id]->team != it->team)) {
                const auto target = sentries_[id]->view.position;
                const float amount = rocket_damage_at(glm::distance(position, target) -
                                                      kSentryRadius - kRocketRadius);
                if (amount > 0 && blast_visible(world_, position, target))
                    damage_sentry(id, amount);
            }
            auto& victim = players_[id];
            if (!victim || !victim->alive ||
                (!ffa && !blast_can_damage(shooter, it->team, id, victim->team)))
                continue;
            const auto blast = rocket_blast(world_, position, victim->state, id == shooter);
            if (blast.damage <= 0.0f)
                continue;
            impulses[id] += blast.impulse;
            // A no-damage blast can still propel players in a headshots-only game.
            hit = hit || (!rules_.headshots_only && id != shooter);
            damage_player(id, shooter, blast.damage, HitZone::Torso, net, KillSource::Rocket);
        }
        for (std::size_t z = 0; z < zombies_.size(); ++z) {
            if (!zombies_[z] || zombies_[z]->state == ZombieState::Dying)
                continue;
            const glm::vec3 feet = zombie_body(*zombies_[z]);
            const auto kind = zombies_[z]->kind;
            const RocketTarget body{feet, zombie_radius(kind), zombie_height(kind)};
            const float gap = body.distance_to(position);
            const auto chest = feet + glm::vec3{0, 0.6f * zombie_height(kind), 0};
            const float amount = rocket_damage_at(gap <= kRocketRadius + 0.0001f ? 0.0f : gap);
            if (amount > 0.0f && blast_visible(world_, position, chest)) {
                hit = true;
                damage_zombie(
                    z, shooter,
                    amount * it->damage_scale * zombie_damage_scale(*zombies_[z], position),
                    HitZone::Torso, net);
            }
        }
        explode_cover(position, kRocketBlastRadius, rocket_damage_at(0.0f) * it->damage_scale,
                      kRocketRadius);
        if (hit && phase_ == MatchPhase::Playing && players_[shooter])
            ++players_[shooter]->stats.hits;
        eng::log::debug("Rocket from {} burst at tick {} input {}", shooter, tick_,
                        it->view.input_sequence);
        it = rockets_.erase(it);
    }
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || impulses[id] == glm::vec3{0.0f})
            continue;
        apply_rocket_impulse(players_[id]->state, impulses[id]);
    }
}

}  // namespace game
