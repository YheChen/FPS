#pragma once

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/character_animation.h"
#include "game/client/viewmodel.h"
#include "game/client/weapon_preview.h"
#include "game/shared/footsteps.h"

namespace eng {
class ParticlePool;
class PhysicsWorld;
}  // namespace eng

namespace game {
struct Arsenal;
class AttachmentModels;
struct Attachments;
struct EffectAudio;
class HighlightPlayback;
class ImpactDecals;
class MinimapView;
class NetClient;
class ReplaySession;
class ShotLedger;
struct WeaponConfig;

// Fire events arrive before this frame's draw list, so their muzzle flashes
// use the last rendered hand. A broken track invalidates the entire pose.
struct RemotePoses {
    std::unordered_map<std::uint8_t, CharacterAnimation> animations;
    std::unordered_map<std::uint8_t, FootstepState> footsteps;
    std::unordered_map<std::uint8_t, glm::mat4> hands;

    void clear();
    void observe(const NetClient& net);
};

struct Tracer {
    glm::vec3 from;
    glm::vec3 to;
    float ttl;
};

// Presentation only. Prediction and practice share the first-person path,
// while the server alone confirms hits and leaves lasting marks online.
struct CombatEffects {
    const Arsenal& arsenal;
    const Arsenal& base_arsenal;
    std::span<const WeaponModel> weapon_models;
    const AttachmentModels& attachments;
    eng::PhysicsWorld& world;
    eng::ParticlePool& particles;
    ImpactDecals& decals;
    const EffectAudio& sounds;
    RemotePoses& poses;

    std::unordered_map<std::uint8_t, CharacterAnimation> replay_animations{};
    std::vector<Tracer> tracers{};
    ViewmodelState viewmodel{};
    // Multiple shots in a frame still produce one flash, after camera placement.
    bool muzzle_flash_armed = false;
    std::uint32_t muzzle_flash_seed = 0;

    const WeaponModel* model_for(std::uint8_t slot) const;
    void advance_tracers(float dt);
    void local_shot(std::uint8_t slot, const WeaponConfig& gun, bool stab, std::uint32_t seed);
    void receive_shots(NetClient& net, ShotLedger& shot_ledger, MinimapView& minimap,
                       std::uint32_t client_tick);
    void replay(const ReplaySession& playback, bool replay_eye);
    void highlights(const HighlightPlayback& highlight);
    void receive_blasts(NetClient& net, bool showing_highlight);
    void explode(glm::vec3 position, std::uint32_t seed);
    void show_flash(const WeaponModel* held, const glm::mat4& viewmodel_model,
                    std::uint8_t viewmodel_slot, const Attachments& view_parts);

private:
    const char* fire_sound_for(std::uint8_t slot) const;
    void gunshot(std::uint8_t slot, bool suppressed, const glm::vec3* source = nullptr) const;
};

void emit_impact(eng::ParticlePool& pool, const glm::vec3& position, const glm::vec3& normal,
                 std::uint32_t seed);
void emit_blood(eng::ParticlePool& pool, const glm::vec3& position, const glm::vec3& direction,
                std::uint32_t seed);
void emit_death_burst(eng::ParticlePool& pool, const glm::vec3& position, std::uint32_t seed);
}  // namespace game
