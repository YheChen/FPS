#include "game/server/server_game.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/shared/hitscan.h"
#include "game/shared/ping.h"

namespace game {

void ServerGame::handle_ping(std::uint8_t sender, Callout callout, eng::IServerTransport& net) {
    auto& player = *players_[sender];
    if (free_for_all(mode()) || !player.alive || player.is_bot || player.blind_ticks != 0 ||
        phase_ == MatchPhase::Ended ||
        (mode() == MatchMode::Search && round_.phase == RoundPhase::Result) ||
        !player.ping_budget.request(tick_))
        return;

    // Only current authoritative poses participate. A ping cannot ask for
    // a rewind, specify an opponent, or supply its own hit position.
    const auto eye = player.state.position + glm::vec3{0, eye_height_for(player.state), 0};
    const auto aim = view_direction(player.view_yaw, player.view_pitch);
    std::vector<PingEnemy> enemies;
    for (const auto& other : players_) {
        if (!other || !other->alive || other->team == player.team)
            continue;
        enemies.push_back({other->state.position, other->controller->config().radius,
                           other->controller->current_height()});
    }

    std::vector<PingTarget> targets;
    if (mode() != MatchMode::Search) {
        for (std::size_t i = 0; i < markers_.pickups.size(); ++i) {
            if (pickup_ticks_[i] == 0)
                targets.push_back({PingKind::Pickup,
                                   markers_.pickups[i].position + glm::vec3{0, 0.62f, 0}, 0.65f});
        }
    }
    const auto objective = [&](glm::vec3 base) {
        targets.push_back({PingKind::Objective, base + glm::vec3{0, 1.15f, 0}, 1.2f});
    };
    const auto& state = objectives_.state;
    if (mode() == MatchMode::Ctf) {
        for (const auto& flag : state.flags)
            if (flag.status != FlagStatus::Carried)
                objective(flag.position);
    } else if (mode() == MatchMode::Domination) {
        for (const auto& point : state.points)
            objective(point.position);
    } else if (mode() == MatchMode::Search) {
        if (round_.phase != RoundPhase::Planted) {
            for (auto site : markers_.sites)
                objective(site);
        }
        if (round_.phase == RoundPhase::Planted ||
            (round_.phase == RoundPhase::Live && player.team == round_.attackers &&
             round_.carrier == kNoPlayer))
            objective(round_.bomb);
    } else if (mode() == MatchMode::Hardpoint) {
        objective(state.hill.position);
    } else if (mode() == MatchMode::KillConfirmed) {
        for (const auto& tag : state.tags)
            targets.push_back({PingKind::Objective, tag.position + glm::vec3{0, 0.76f, 0}, 0.65f});
    }

    const auto hit = resolve_ping(world_, eye, aim, enemies, targets, smoke_, tick_);
    if (!hit)
        return;
    player.ping_budget.publish(tick_, hit->kind);
    if (hit->kind == PingKind::Location)
        rally_[static_cast<std::size_t>(player.team)] = RallyPoint{hit->position, tick_};
    eng::ByteWriter writer;
    write(writer, PingMsg{sender, callout, hit->kind, hit->position});
    for (const auto& recipient : players_) {
        if (recipient && !recipient->is_bot && recipient->team == player.team)
            net.send(recipient->peer, writer.data(), eng::NetChannel::Reliable, true);
    }
}

}  // namespace game
