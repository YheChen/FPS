#include "game/client/match_events.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "game/client/impact_decals.h"
#include "game/client/match_audio.h"
#include "game/client/mode_display.h"
#include "game/client/net_client.h"
#include "game/client/ragdolls.h"
#include "game/shared/prediction.h"

namespace game {

void MatchEvents::respawns(NetClient& net, Ragdolls& ragdolls, Prediction& prediction,
                           PlayerState& player, PlayerState& previous_player,
                           const std::function<bool(const glm::vec3&)>& face_duel_opponent) {
    for (const auto& respawn : net.take_respawn_events()) {
        ragdolls.remove(respawn.player);
        if (respawn.player == net.my_id()) {
            damage_cues = {};
            prediction.reset(respawn.position, net.infected(), net.server_tick());
            player = prediction.state();
            previous_player = player;
            // A duel starts looking down the arena at the opponent.
            if (net.match_mode() == MatchMode::Duel)
                face_duel_opponent(respawn.position);
        }
    }
}

void MatchEvents::clear_feedback() {
    hit_feedback = {};
    damage_cues = {};
    damage_numbers.clear();
}

void MatchEvents::advance_numbers(float dt) {
    for (DamageNumber& number : damage_numbers) {
        number.ttl -= dt;
        number.world.y += dt * 0.6f;  // float upward
    }
    std::erase_if(damage_numbers, [](const DamageNumber& n) { return n.ttl <= 0.0f; });
}

void MatchEvents::receive(NetClient& net, const PlayerState& player, Ragdolls& ragdolls,
                          ImpactDecals& decals, MatchAudio& match_audio, const EffectAudio& sounds,
                          double sim_time, double dt) {
    constexpr std::size_t kChatLogLines = 6;
    for (const auto& hit : net.take_hit_confirms()) {
        hit_feedback.confirm(hit.kind);
    }
    for (auto& line : net.take_chat_lines()) {
        const bool mine = !net.spectator() && line.sender == net.my_id();
        chat_log.push_back({std::move(line.name), std::move(line.text), sim_time, mine,
                            !net.spectator() && line.sender == kNoPlayer});
        // Bounded: a long match should not accumulate an unbounded
        // history of strings nobody can scroll back to anyway.
        while (chat_log.size() > kChatLogLines) {
            chat_log.pop_front();
        }
    }

    receive_damage(net, player, dt);
    deaths(net, ragdolls, sounds);
    callouts(net, match_audio, decals, sounds, dt);
}

void MatchEvents::receive_damage(NetClient& net, const PlayerState& player, double dt) {
    damage_cues.advance(static_cast<float>(dt));
    for (const auto& damage : net.take_damage_events()) {
        if (!net.spectator() && damage.victim == net.my_id() && net.self_alive()) {
            const auto from = net.players().find(damage.attacker);
            std::optional<glm::vec3> offset;
            if (damage.attacker != damage.victim && from != net.players().end() &&
                from->second.seen_in_snapshot)
                offset = from->second.position - player.position;
            damage_cues.hit(offset);
        }
        // Remembered so the kill feed can call a killing blow a
        // headshot: PlayerDied carries who, not where, and the damage
        // that caused it always arrives first on the same reliable
        // channel.
        if (damage.victim < kMaxPlayers) {
            last_damage_zone[damage.victim] = damage.zone;
        }
        if (!net.spectator() && damage.attacker == net.my_id() && damage.victim != net.my_id()) {
            const auto victim = net.players().find(damage.victim);
            if (victim != net.players().end() && victim->second.seen_in_snapshot) {
                damage_numbers.push_back(
                    {victim->second.position + glm::vec3{0.0f, 1.4f, 0.0f}, damage.amount, 1.1f});
            }
        }
    }
}

void MatchEvents::deaths(NetClient& net, Ragdolls& ragdolls, const EffectAudio& sounds) {
    for (const auto& [death, killer, victim, killer_emblem, victim_emblem] :
         net.take_death_events()) {
        ragdolls.died(death.victim);
        const bool headshot =
            death.victim < kMaxPlayers && last_damage_zone[death.victim] == HitZone::Head;
        if (headshot && !net.spectator() && death.killer == net.my_id() &&
            death.victim != net.my_id() && death.source == KillSource::Weapon)
            hit_feedback.headshot();
        kill_feed.push_back({death.killer,
                             death.victim,
                             death.source == KillSource::Zombie ? std::string("Zombie") : killer,
                             victim,
                             5.0f,
                             headshot,
                             {},
                             death.source,
                             killer_emblem,
                             victim_emblem});
        if (death.victim == net.my_id()) {
            sounds.play("death.wav", 0.9f);
        }
    }
}

void MatchEvents::callouts(NetClient& net, MatchAudio& match_audio, ImpactDecals& decals,
                           const EffectAudio& sounds, double dt) {
    for (const auto& event : net.take_objective_events()) {
        match_audio.objective(event);
        kill_feed.push_back({kNoPlayer,
                             kNoPlayer,
                             {},
                             {},
                             5.0f,
                             false,
                             objective_event_text(event, net.player_name(event.player))});
    }
    for (const auto& spray : net.take_sprays())
        decals.spray(spray.spray, spray.position, spray.normal);
    ping_markers.advance(dt);
    const auto pings = net.take_pings();
    if (!pings.empty())
        sounds.play("hit.wav", 0.65f, 0.55f);
    for (const auto& ping : pings) {
        ping_markers.add(ping);
        kill_feed.push_back({kNoPlayer,
                             kNoPlayer,
                             {},
                             {},
                             5.0f,
                             false,
                             std::format("{}: {}", net.player_name(ping.player),
                                         ping_label(ping.callout, ping.kind))});
    }
    while (kill_feed.size() > 5)
        kill_feed.pop_front();
    for (KillFeedEntry& entry : kill_feed) {
        entry.ttl -= static_cast<float>(dt);
    }
    std::erase_if(kill_feed, [](const KillFeedEntry& e) { return e.ttl <= 0.0f; });
}

}  // namespace game
