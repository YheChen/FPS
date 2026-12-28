#pragma once

#include <array>
#include <deque>
#include <functional>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/damage_cues.h"
#include "game/client/hit_feedback.h"
#include "game/client/match_panels.h"
#include "game/client/ping.h"
#include "game/shared/protocol.h"

namespace game {

struct EffectAudio;
class ImpactDecals;
class MatchAudio;
class NetClient;
struct PlayerState;
class Prediction;
class Ragdolls;

// Damage dealt, floated in world space above where it landed.
struct DamageNumber {
    glm::vec3 world;
    float amount = 0.0f;
    float ttl = 0.0f;
};

// Live messages are drained in the same order as the frame they affect.
// The HUD only reads the resulting feed, markers and damage feedback.
class MatchEvents {
public:
    std::deque<ChatEntry> chat_log;
    std::deque<KillFeedEntry> kill_feed;
    PingMarkers ping_markers;
    HitFeedback hit_feedback;
    DamageCues damage_cues;
    std::vector<DamageNumber> damage_numbers;

    void respawns(NetClient& net, Ragdolls& ragdolls, Prediction& prediction, PlayerState& player,
                  PlayerState& previous_player,
                  const std::function<bool(const glm::vec3&)>& face_duel_opponent);
    void clear_feedback();
    void advance_numbers(float dt);
    void receive(NetClient& net, const PlayerState& player, Ragdolls& ragdolls,
                 ImpactDecals& decals, MatchAudio& match_audio, const EffectAudio& sounds,
                 double sim_time, double dt);

private:
    void receive_damage(NetClient& net, const PlayerState& player, double dt);
    void deaths(NetClient& net, Ragdolls& ragdolls, const EffectAudio& sounds);
    void callouts(NetClient& net, MatchAudio& match_audio, ImpactDecals& decals,
                  const EffectAudio& sounds, double dt);
    std::array<HitZone, kMaxPlayers> last_damage_zone{};
};

}  // namespace game
