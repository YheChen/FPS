#include "game/server/server_game.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

#include "game/shared/bot.h"
#include "game/shared/streaks.h"

namespace game {

void ServerGame::activate_reward(std::uint8_t id, const InputCommand& command) {
    if (!rules_.killstreaks || phase_ != MatchPhase::Playing || mode() == MatchMode::GunGame ||
        mode() == MatchMode::Zombies || party_mode(mode()))
        return;
    auto& player = *players_[id];
    const auto reward = next_reward(player.streak);
    const float yaw = shortest_angle_delta(0.0f, command.yaw + player.loadout.recoil.yaw);
    const auto eye = player.state.position + glm::vec3{0, eye_height_for(player.state), 0};
    switch (reward) {
        case Reward::None:
            return;
        case Reward::Uav:
            break;
        case Reward::Airstrike:
            if (strikes_[id])
                return;
            strikes_[id] = StrikeView{
                id,
                mark_strike(
                    world_, eye, yaw,
                    std::clamp(command.pitch + player.loadout.recoil.pitch, -1.5533f, 1.5533f)),
                yaw, 120};
            break;
        case Reward::Sentry: {
            if (sentries_[id] || !player.state.on_ground)
                return;
            const auto position = place_sentry(world_, player.state.position, yaw);
            if (!position)
                return;
            for (const auto& existing : sentries_) {
                if (existing &&
                    glm::distance(existing->view.position, *position) < 2.0f * kSentryRadius)
                    return;
            }
            sentries_[id] = Sentry{{id, *position, yaw, 1800, 100}, player.team};
            break;
        }
    }
    consume_reward(player.streak, reward);
}

void ServerGame::damage_sentry(std::uint8_t owner, float amount) {
    auto& sentry = sentries_[owner];
    if (amount >= sentry->view.health) {
        sentry.reset();
    } else {
        sentry->view.health = static_cast<std::uint8_t>(sentry->view.health - std::ceil(amount));
        if (sentry->view.health == 0)
            sentry.reset();
    }
}

void ServerGame::step_rewards(eng::IServerTransport& net) {
    // Zombies has no streak rewards: kills of zombies are not kills of players.
    if (mode() == MatchMode::GunGame || mode() == MatchMode::Duel || mode() == MatchMode::Zombies ||
        party_mode(mode()))
        return;
    // Slot order resolves simultaneous damage. A fired strike survives its
    // owner, but never the owner's disconnect or a map change.
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        auto& p = *players_[id];
        if (p.streak.uav_ticks > 0)
            --p.streak.uav_ticks;
        auto& strike = strikes_[id];
        if (strike && --strike->ticks == 0) {
            for (const glm::vec3& position : strike_blasts(*strike)) {
                GrenadeState blast;
                blast.id = next_grenade_id_++;
                blast.thrower = id;
                blast.team = p.team;
                blast.position = position;
                detonate(blast, net, KillSource::Airstrike);
            }
            strike.reset();
        }
        auto& sentry = sentries_[id];
        if (!sentry)
            continue;
        if (--sentry->view.ticks == 0) {
            sentry.reset();
            continue;
        }
        if (const auto target =
                step_sentry(*sentry, contestants(), mode(), world_, smoke_, tick_)) {
            damage_player(*target, id, 15.0f, HitZone::Torso, net, KillSource::Sentry);
        }
    }
}

}  // namespace game
