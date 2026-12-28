#include "game/client/combat_effects.h"

#include <algorithm>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

#include "engine/core/log.h"
#include "engine/rendering/particle_sim.h"
#include "game/client/attachment_models.h"
#include "game/client/highlight_playback.h"
#include "game/client/impact_decals.h"
#include "game/client/match_audio.h"
#include "game/client/minimap_view.h"
#include "game/client/net_client.h"
#include "game/client/replay_session.h"
#include "game/client/weapon_effects.h"
#include "game/client/weapon_preview.h"
#include "game/shared/attachments.h"
#include "game/shared/protocol.h"
#include "game/shared/rng.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/weapon.h"

namespace game {
namespace {

// Colors are premultiplied alpha: alpha 0 with bright RGB is additive glow,
// alpha > 0 is an opaque puff. See ParticleRenderer.

void emit_muzzle_flash(eng::ParticlePool& pool, const glm::vec3& position,
                       const glm::vec3& direction, std::uint32_t seed) {
    // Deliberately small and slow. The muzzle sits ~0.5 m from the near
    // plane, so world-space sizes and speeds that look right out in the
    // arena fill the screen with drifting orbs here.
    eng::EmitParams params;
    params.position = position;
    params.direction = direction;
    params.cone_radians = 0.34f;
    params.speed = 1.1f;
    params.speed_jitter = 0.5f;
    params.color_start = {2.4f, 1.7f, 0.7f, 0.0f};  // additive, over-bright
    params.color_end = {0.5f, 0.2f, 0.0f, 0.0f};
    params.size_start = 0.055f;
    params.size_end = 0.005f;
    params.lifetime_seconds = 0.05f;
    params.lifetime_jitter = 0.3f;
    params.drag = 12.0f;
    params.count = 8;
    pool.emit(params, seed);
}

// A blast. Big, bright and brief, and emitted in every direction rather than
// down a cone: the whole point of the visual is that a grenade does not care
// which way it was facing.
void emit_grenade_blast(eng::ParticlePool& pool, const glm::vec3& position, std::uint32_t seed) {
    eng::EmitParams fire;
    fire.position = position;
    fire.direction = {0.0f, 1.0f, 0.0f};
    fire.cone_radians = std::numbers::pi_v<float>;  // a full sphere
    fire.speed = 7.0f;
    fire.speed_jitter = 0.8f;
    fire.color_start = {3.0f, 1.9f, 0.6f, 0.0f};  // additive, over-bright
    fire.color_end = {0.4f, 0.10f, 0.0f, 0.0f};
    fire.size_start = 0.45f;
    fire.size_end = 0.05f;
    fire.lifetime_seconds = 0.35f;
    fire.lifetime_jitter = 0.4f;
    fire.drag = 3.4f;
    fire.count = 48;
    pool.emit(fire, seed);

    // A second, slower, darker pass reads as smoke without a second system.
    eng::EmitParams smoke = fire;
    smoke.speed = 2.2f;
    smoke.color_start = {0.30f, 0.28f, 0.26f, 0.0f};
    smoke.color_end = {0.05f, 0.05f, 0.05f, 0.0f};
    smoke.size_start = 0.7f;
    smoke.size_end = 1.5f;
    smoke.lifetime_seconds = 0.9f;
    smoke.drag = 1.6f;
    smoke.count = 24;
    pool.emit(smoke, seed ^ 0x9e3779b9u);
}

}  // namespace

void emit_impact(eng::ParticlePool& pool, const glm::vec3& position, const glm::vec3& normal,
                 std::uint32_t seed) {
    // Sparks fly back along the surface normal and fall.
    eng::EmitParams sparks;
    sparks.position = position;
    sparks.direction = normal;
    sparks.cone_radians = 0.9f;
    sparks.speed = 4.5f;
    sparks.speed_jitter = 0.7f;
    sparks.color_start = {2.0f, 1.1f, 0.35f, 0.0f};
    sparks.color_end = {0.6f, 0.15f, 0.0f, 0.0f};
    sparks.size_start = 0.035f;
    sparks.size_end = 0.008f;
    sparks.lifetime_seconds = 0.32f;
    sparks.lifetime_jitter = 0.5f;
    sparks.gravity = 11.0f;
    sparks.drag = 1.4f;
    sparks.count = 10;
    pool.emit(sparks, seed);

    // A slower dust puff, opaque so it reads against a bright wall.
    eng::EmitParams dust;
    dust.position = position;
    dust.direction = normal;
    dust.cone_radians = 1.2f;
    dust.speed = 0.9f;
    dust.speed_jitter = 0.6f;
    dust.color_start = {0.34f, 0.32f, 0.30f, 0.42f};
    dust.color_end = {0.0f, 0.0f, 0.0f, 0.0f};
    dust.size_start = 0.10f;
    dust.size_end = 0.34f;
    dust.lifetime_seconds = 0.5f;
    dust.lifetime_jitter = 0.4f;
    dust.gravity = -1.2f;  // negative: the puff drifts upward as it thins
    dust.drag = 3.0f;
    dust.count = 7;
    pool.emit(dust, seed ^ 0x5bf03635u);
}

void emit_blood(eng::ParticlePool& pool, const glm::vec3& position, const glm::vec3& direction,
                std::uint32_t seed) {
    eng::EmitParams params;
    params.position = position;
    params.direction = direction;
    params.cone_radians = 1.0f;
    params.speed = 3.2f;
    params.speed_jitter = 0.7f;
    params.color_start = {0.42f, 0.02f, 0.03f, 0.85f};
    params.color_end = {0.10f, 0.0f, 0.0f, 0.0f};
    params.size_start = 0.07f;
    params.size_end = 0.02f;
    params.lifetime_seconds = 0.45f;
    params.lifetime_jitter = 0.4f;
    params.gravity = 9.0f;
    params.drag = 2.2f;
    params.count = 14;
    pool.emit(params, seed);
}

void emit_death_burst(eng::ParticlePool& pool, const glm::vec3& position, std::uint32_t seed) {
    eng::EmitParams params;
    params.position = position;
    params.direction = {0.0f, 1.0f, 0.0f};
    params.cone_radians = 1.55f;  // very close to a full hemisphere
    params.speed = 6.0f;
    params.speed_jitter = 0.8f;
    params.color_start = {0.55f, 0.03f, 0.04f, 0.9f};
    params.color_end = {0.08f, 0.0f, 0.0f, 0.0f};
    params.size_start = 0.11f;
    params.size_end = 0.03f;
    params.lifetime_seconds = 0.8f;
    params.lifetime_jitter = 0.5f;
    params.gravity = 10.0f;
    params.drag = 1.1f;
    params.count = 46;
    pool.emit(params, seed);
}

void RemotePoses::clear() {
    animations.clear();
    footsteps.clear();
    hands.clear();
}

void RemotePoses::observe(const NetClient& net) {
    // Drop cached poses before processing fire events. Hidden
    // movement should never sound like a stride on reappearance.
    for (const auto& [id, remote] : net.players()) {
        if (!remote.seen_in_snapshot || remote.new_track) {
            animations.erase(id);
            footsteps.erase(id);
            hands.erase(id);
        }
    }
}

const WeaponModel* CombatEffects::model_for(std::uint8_t slot) const {
    if (slot >= weapon_models.size() || !weapon_models[slot].loaded()) {
        return nullptr;
    }
    return &weapon_models[slot];
}

const char* CombatEffects::fire_sound_for(std::uint8_t slot) const {
    // An unknown slot gets the generic bang instead of the first rifle.
    return slot < arsenal.size() ? arsenal.weapons[slot].fire_sound.c_str() : "fire.wav";
}

void CombatEffects::gunshot(std::uint8_t slot, bool suppressed, const glm::vec3* source) const {
    sounds.gunshot(fire_sound_for(slot), suppressed, source);
}

void CombatEffects::advance_tracers(float dt) {
    for (Tracer& tracer : tracers) {
        tracer.ttl -= dt;
    }
    std::erase_if(tracers, [](const Tracer& tracer) { return tracer.ttl <= 0.0f; });
}

void CombatEffects::local_shot(std::uint8_t slot, const WeaponConfig& gun, bool stab,
                               std::uint32_t seed) {
    gunshot(slot, gun.suppressed);
    fire_viewmodel(viewmodel, gun, stab);
    muzzle_flash_armed = !gun.melee;
    muzzle_flash_seed = seed;
}

void CombatEffects::receive_shots(NetClient& net, ShotLedger& shot_ledger, MinimapView& minimap,
                                  std::uint32_t client_tick) {
    for (const auto& fire : net.take_fire_events()) {
        // One trigger pull produces one event, including melee hits.
        std::uint32_t ray_index = 0;
        const bool own_shot = fire.shooter == net.my_id();
        // M57: if this is the echo of a shot we predicted, its tracer,
        // sparks, bang, kick and flash are already on screen from the
        // tick of the trigger. What the echo still carries that the
        // prediction could not is the server's verdict on who was
        // HIT. It drives blood, while HitConfirm drives the marker.
        // An echo with nothing predicted (the server fired a shot we
        // did not expect) is rendered in full, as it always was.
        bool predicted = false;
        if (own_shot) {
            const ShotLedger::Confirmation confirmation = shot_ledger.confirm(fire.input_sequence);
            predicted = confirmation.shot.has_value();
            if (predicted) {
                eng::log::debug(
                    "shot: echo seq {} confirmed prediction seq {} after {} "
                    "ticks ({} refused, {} pending)",
                    fire.input_sequence, confirmation.shot->sequence,
                    client_tick - confirmation.shot->tick, confirmation.refused,
                    shot_ledger.pending());
            } else {
                eng::log::debug(
                    "shot: echo seq {} matched no prediction ({} refused, {} "
                    "pending): drawn in full",
                    fire.input_sequence, confirmation.refused, shot_ledger.pending());
            }
        }
        if (!own_shot && fire.shooter < kMaxPlayers) {
            if (fire.stab)
                poses.animations[fire.shooter].stab.start(arsenal.at(fire.slot));
            else if (const auto found = poses.animations.find(fire.shooter);
                     found != poses.animations.end())
                found->second.stab = {};
        }
        // Where the shooter's barrel was last frame. Resolved once per
        // event rather than per pellet: a shotgun's eight rays all
        // leave the same muzzle. A weapon with no `muzzle` node -- the
        // knife -- suppresses the flash entirely, exactly as it does
        // for the viewmodel, so this stays one rule for the arsenal
        // instead of a slot number to remember.
        const WeaponModel* shooter_weapon =
            own_shot ? nullptr : model_for(arsenal.clamp_slot(fire.slot));
        const auto fired_weapon = fitted_weapon(base_arsenal.at(fire.slot), fire.slot, fire.parts);
        if (!fired_weapon.melee)
            minimap.fired(fire.shooter, fire.from,
                          fired_weapon.suppressed ? kSuppressedRange : 60.0f);
        const bool shooter_flashes = !fired_weapon.melee && (shooter_weapon == nullptr ||
                                                             shooter_weapon->muzzle.has_value());
        std::optional<glm::vec3> shooter_muzzle;
        if (shooter_weapon != nullptr && shooter_weapon->muzzle) {
            if (const auto hand = poses.hands.find(fire.shooter); hand != poses.hands.end()) {
                shooter_muzzle =
                    glm::vec3(hand->second * glm::vec4{attachments.muzzle(fire.slot, fire.parts,
                                                                          *shooter_weapon->muzzle),
                                                       1.0f});
            }
        }
        const bool bullets = fires_bullets(fired_weapon);
        for (const FireRay& ray : fire.rays) {
            // Long-lived marks wait for the server's endpoint, even
            // when we already predicted the tracer and sparks.
            // A launch ray only carries velocity.
            if (bullets) {
                decals.shot(world, fire.from, ray.to, ray.hit_player != kNoPlayer);
                if (!predicted) {
                    tracers.push_back({fire.from + glm::vec3{0.0f, -0.06f, 0.0f}, ray.to, 0.08f});
                }
            }

            const glm::vec3 direction = ray.to - fire.from;
            const float length = glm::length(direction);
            if (length > 1e-4f) {
                const glm::vec3 unit = direction / length;
                const std::uint32_t seed =
                    hash_combine(fire.shooter * 2654435761u + ray_index, client_tick);
                if (ray.hit_player != kNoPlayer) {
                    // Server-confirmed, so drawn even for a predicted
                    // shot: this is the half the prediction withheld.
                    emit_blood(particles, ray.to, -unit, seed);
                } else if (!predicted && bullets) {
                    // The server sends only the endpoint, not the
                    // surface normal, so spray back along the ray.
                    emit_impact(particles, ray.to, -unit, seed);
                }
                // Your own flash comes off the viewmodel's muzzle node
                // below; fire.from is the SERVER's copy of your eye and
                // is tens of centimetres from your camera, which would
                // put your own flash somewhere your gun is not. A
                // remote shooter now has a gun in the arena, so their
                // flash comes off ITS muzzle node -- and a shooter
                // holding the knife has no muzzle node, so a melee
                // swing cannot spit fire here either. The eye-plus-0.3
                // fallback is for the frame a player fires before they
                // have ever been drawn, where the alternative is a
                // bang from nowhere. Direction stays the RAY's, not
                // the weapon's -Z: the hand only yaws with the body,
                // so the gun cannot point up a stairwell even when the
                // shot does.
                if (ray_index == 0 && !own_shot && shooter_flashes) {
                    emit_muzzle_flash(particles, shooter_muzzle.value_or(fire.from + unit * 0.3f),
                                      unit, seed);
                }
            }
            ++ray_index;
        }
        if (!own_shot) {
            gunshot(fire.slot, fired_weapon.suppressed, &fire.from);
        } else if (!predicted) {
            // A predicted shot already kicked, flashed and sounded at the trigger.
            local_shot(fire.slot, fired_weapon, fire.stab, hash_combine(fire.shooter, client_tick));
        }
    }
}

void CombatEffects::explode(glm::vec3 position, std::uint32_t seed) {
    decals.blast(world, position);
    emit_grenade_blast(particles, position, seed);
    sounds.play_at("explosion.wav", position, 1.0f);
}

void CombatEffects::replay(const ReplaySession& playback, bool replay_eye) {
    for (const auto& fire : playback.shots) {
        if (fire.slot >= arsenal.size())
            continue;
        const auto gun =
            fitted_weapon(playback.replay.arsenal.at(fire.slot), fire.slot, fire.parts);
        if (fires_bullets(gun))
            for (const auto& ray : fire.rays) {
                decals.shot(world, fire.from, ray.to, ray.hit_player != kNoPlayer);
                tracers.push_back({fire.from + glm::vec3{0, -0.06f, 0}, ray.to, 0.08f});
            }
        if (fire.stab && !(replay_eye && fire.shooter == playback.follow))
            replay_animations[fire.shooter].stab.start(gun);
        if (replay_eye && fire.shooter == playback.follow) {
            fire_viewmodel(viewmodel, gun, fire.stab);
            muzzle_flash_armed = !gun.melee;
            gunshot(fire.slot, gun.suppressed);
        } else
            gunshot(fire.slot, gun.suppressed, &fire.from);
    }
    for (const auto& impact : playback.rockets)
        explode(impact.position, hash_combine(impact.shooter, impact.input_sequence));
    for (const auto& blast : playback.blasts) {
        if (blast.kind == GrenadeKind::Frag)
            explode(blast.position, blast.id);
        else
            sounds.play_at("explosion.wav", blast.position, 0.6f);
    }
}

void CombatEffects::highlights(const HighlightPlayback& highlight) {
    for (const auto& event : highlight.events()) {
        if (event.victim != kNoPlayer)
            continue;
        if (fires_bullets(arsenal.at(event.slot)))
            tracers.push_back({event.from + glm::vec3{0.0f, -0.06f, 0.0f}, event.to, 0.08f});
        if (event.stab && event.actor != highlight.hero_id())
            replay_animations[event.actor].stab.start(arsenal.at(event.slot));
        if (event.actor == highlight.hero_id()) {
            fire_viewmodel(viewmodel, arsenal.at(event.slot), event.stab);
            muzzle_flash_armed = !arsenal.at(event.slot).melee;
            muzzle_flash_seed = hash_combine(event.actor, event.tick);
            sounds.play(fire_sound_for(event.slot), 0.9f);
        } else {
            sounds.play_at(fire_sound_for(event.slot), event.from, 0.9f, 1.0f,
                           eng::SoundKind::Gunfire);
        }
    }
}

void CombatEffects::receive_blasts(NetClient& net, bool showing_highlight) {
    // Blasts owed by this frame. Taken from the net client rather than
    // driven off the grenade list emptying, because a grenade that goes
    // off is REMOVED from that list by the same message -- watching the
    // list would fire the effect for one that merely left the frame.
    for (const auto& blast : net.take_rocket_blasts()) {
        if (!showing_highlight)
            explode(blast.position, hash_combine(blast.shooter, blast.input_sequence));
    }
    for (const GrenadeExplodedMsg& blast : net.take_grenade_blasts()) {
        if (showing_highlight)
            continue;
        if (blast.kind == GrenadeKind::Frag) {
            explode(blast.position, blast.id);
        } else if (blast.kind == GrenadeKind::Flash) {
            sounds.play_at("explosion.wav", blast.position, 0.8f, 1.6f);
        } else if (net.server_tick() <= blast.tick + kSnapshotDivisor) {
            // Late joiners receive old clouds without replaying their bursts.
            sounds.play_at("explosion.wav", blast.position, 0.35f, 0.7f);
        }
    }
}

void CombatEffects::show_flash(const WeaponModel* held, const glm::mat4& viewmodel_model,
                               std::uint8_t viewmodel_slot, const Attachments& view_parts) {
    // The flash owed by this frame's shots, now that the barrel has a
    // place to be. Emit direction is the weapon's own -Z, so the flash leaves
    // along the barrel rather than along the aim it just kicked off.
    if (muzzle_flash_armed) {
        if (held != nullptr && held->muzzle) {
            emit_muzzle_flash(
                particles,
                glm::vec3(
                    viewmodel_model *
                    glm::vec4{attachments.muzzle(viewmodel_slot, view_parts, *held->muzzle), 1.0f}),
                -glm::vec3(viewmodel_model[2]), muzzle_flash_seed);
        }
        muzzle_flash_armed = false;
    }
}

}  // namespace game
