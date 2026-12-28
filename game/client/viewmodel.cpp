#include "game/client/viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>

#include <glm/gtc/matrix_transform.hpp>

namespace game {
namespace {

// Hip position in camera space, in metres. The same drop clears the
// tallest sight in the kit while keeping the bore below the crosshair.
constexpr float kViewmodelRight = 0.20f;
constexpr float kViewmodelDown = 0.34f;
// Aiming steadies the hands: bob and sway are damped, not removed, because a
// perfectly rigid weapon reads as a frozen frame.
constexpr float kAimSteadiness = 0.22f;
// Extend shorter weapons and draw longer stocks towards the shoulder.
constexpr float kViewmodelBusinessEnd = 0.76f;
// Limit arm extension and keep the breech clear of the camera.
constexpr float kViewmodelForwardMin = 0.42f;
constexpr float kViewmodelForwardMax = 0.60f;

// Bob. Distance ACTUALLY TRAVELLED, not a timer and not speed x dt: a timer
// is a cadence that is right at exactly one speed, and speed x dt keeps
// accumulating while you hold W against a wall, where the player is going
// nowhere and the gun should be still. The stride is the same 2.4 m a
// footstep uses, so the gun's dip lands ON the footfall rather than drifting
// against it; the lateral swing runs at half that rate, so one left-right
// cycle covers a pair of steps.
constexpr float kBobStrideMeters = 2.4f;
// A frame that moves the player further than this is a respawn or a
// reconciliation snap, not a stride, and must not spin the accumulator.
constexpr float kBobMaxStepMeters = 1.0f;
constexpr float kBobLateral = 0.016f;
constexpr float kBobVertical = 0.011f;

// Recoil, as a spring: an impulse on fire and a decay that overshoots
// slightly coming back, which is what reads as the gun settling rather than
// sliding home. Stiffness/damping give zeta ~0.74 and a ~0.3 s settle.
constexpr float kRecoilStiffness = 220.0f;
constexpr float kRecoilDamping = 22.0f;
constexpr float kRecoilImpulse = 26.0f;
// Payload per trigger pull (damage x pellets) against the sniper's, which is
// what makes the config's own numbers decide how hard a weapon kicks:
// smg 0.19, rifle 0.33, sniper 1.00, shotgun 1.17. Nothing here is tuned per
// weapon, so a new .cfg gets a kick that matches its stats for free.
constexpr float kRecoilReferenceDamage = 75.0f;
constexpr float kRecoilPitchRadians = 0.10f;  // muzzle rise about the grip
constexpr float kRecoilBackMeters = 0.05f;    // and a shove toward the eye
constexpr float kRecoilYawRadians = 0.022f;   // alternating, so bursts wander
// A melee weapon has no muzzle to rise: the same impulse drives a slash
// across the view instead.
constexpr float kSwingYawRadians = 0.55f;
constexpr float kSwingRollRadians = 0.50f;
constexpr float kSwingLungeMeters = 0.10f;

// Sway. The gun catches up to the aim over ~0.1 s; the leftover gap is the
// lag, and it is clamped so a fast flick trails the view instead of leaving
// the frame.
constexpr float kSwayCatchup = 11.0f;
constexpr float kSwayMaxRadians = 0.30f;
constexpr float kSwayMeters = 0.16f;
constexpr float kSwayRotate = 0.45f;

// Reload: the weapon drops out of the aim and tips over so the magazine well
// faces the camera, then comes back. Peaks halfway through reload_seconds.
constexpr float kReloadDropMeters = 0.10f;
constexpr float kReloadPitchRadians = 0.55f;
constexpr float kReloadRollRadians = 0.35f;

// Switch: the new weapon comes up from below over switch_seconds. Quadratic,
// so it leaves fast and eases into the aim -- which is what makes the
// knife's 0.15 s feel like a flick and the sniper's 0.7 s feel like work.
constexpr float kRaiseDropMeters = 0.34f;
constexpr float kRaisePitchRadians = 0.9f;

}  // namespace

// A wrap at +/-pi takes the short path, with the delta in [-pi, pi).
float shortest_yaw_delta(float from, float to) {
    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    float delta = std::fmod(to - from + std::numbers::pi_v<float>, kTwoPi);
    if (delta < 0.0f) {
        delta += kTwoPi;
    }
    return delta - std::numbers::pi_v<float>;
}

// Render-only feedback starts on the same tick as the attack.
void fire_viewmodel(ViewmodelState& state, const WeaponConfig& config, bool stab) {
    state.stab = {};
    if (stab) {
        state.stab.start(config);
        state.recoil = state.recoil_velocity = 0.0f;
        return;
    }
    const float payload = config.damage * static_cast<float>(config.pellets);
    state.recoil_velocity += kRecoilImpulse * payload / kRecoilReferenceDamage;
    ++state.shots;
}

// Advances the viewmodel one render frame. `reloading` is a level rather than
// an edge because that is all the online path has (NetClient reports a bool,
// not a remaining time); taking the edge here and running the clip off the
// config's own reload_seconds gives offline and online the same animation
// from the same number.
void update_viewmodel(ViewmodelState& state, const WeaponConfig& config, std::uint8_t slot,
                      bool reloading, bool quickdraw, const glm::vec3& position,
                      const glm::vec3& velocity, bool on_ground, float run_speed, float yaw,
                      float pitch, float dt) {
    if (slot != state.slot) {
        state.slot = slot;
        state.raise_seconds = std::max(draw_seconds(config.switch_seconds, quickdraw), 1e-3f);
        state.raise_remaining = state.raise_seconds;
        // Switching interrupts a reload, exactly as update_loadout does; the
        // level is latched so the new weapon does not inherit the old one's
        // in-progress clip on its first frame.
        state.reload_remaining = 0.0f;
        state.was_reloading = reloading;
        state.recoil = 0.0f;
        state.recoil_velocity = 0.0f;
    }
    state.raise_remaining = std::max(0.0f, state.raise_remaining - dt);
    if (config.melee)
        state.stab.advance(dt);
    else
        state.stab = {};

    // reload_seconds is 0 for a melee weapon, so the knife can never start a
    // reload clip even if something upstream claimed it was reloading.
    if (reloading && !state.was_reloading && config.reload_seconds > 0.0f) {
        state.reload_seconds = config.reload_seconds;
        state.reload_remaining = config.reload_seconds;
    }
    state.was_reloading = reloading;
    state.reload_remaining = std::max(0.0f, state.reload_remaining - dt);

    // Clamped so a frame spike cannot integrate the spring into a divergence;
    // 20 Hz is still an order of magnitude inside its stability limit.
    const float spring_dt = std::min(dt, 0.05f);
    state.recoil_velocity +=
        (-kRecoilStiffness * state.recoil - kRecoilDamping * state.recoil_velocity) * spring_dt;
    state.recoil += state.recoil_velocity * spring_dt;

    glm::vec3 step = position - state.last_position;
    step.y = 0.0f;  // a fall is not a stride
    float travelled = glm::length(step);
    if (!state.position_valid || travelled > kBobMaxStepMeters) {
        travelled = 0.0f;
    }
    state.last_position = position;
    state.position_valid = true;
    if (on_ground) {
        state.bob_distance += travelled;
    }
    // Amplitude still comes from velocity rather than from that step: the
    // simulation only moves on fixed ticks, so at 300 fps four frames in five
    // travel exactly zero and a weight driven off them would flicker.
    const float speed = glm::length(glm::vec2{velocity.x, velocity.z});
    // Off the ground there is no stride to be in phase with, so the bob eases
    // out rather than freezing mid-swing.
    const float target =
        on_ground ? glm::clamp(speed / std::max(run_speed, 0.01f), 0.0f, 1.0f) : 0.0f;
    state.bob_weight += (target - state.bob_weight) * std::min(1.0f, dt * 8.0f);

    if (!state.sway_valid) {
        state.sway_yaw = yaw;
        state.sway_pitch = pitch;
        state.sway_valid = true;
    }
    // Shortest-way, or a turn across +-pi would send the gun the long way
    // round the player's head.
    state.sway_yaw += shortest_yaw_delta(state.sway_yaw, yaw) * std::min(1.0f, dt * kSwayCatchup);
    state.sway_pitch += (pitch - state.sway_pitch) * std::min(1.0f, dt * kSwayCatchup);
}

// A weapon's origin is its grip. Bob, sway, recoil, reload and raise all
// rotate around that point in the camera's right, up and backward basis.
glm::mat4 viewmodel_transform(const ViewmodelState& state, const eng::Camera& camera, float reach,
                              bool melee, float ads_fraction,
                              const std::optional<glm::vec3>& sight) {
    const glm::vec3 forward = camera.forward();
    const glm::vec3 right = camera.right();
    const glm::vec3 up = glm::cross(right, forward);

    const float aim = glm::clamp(ads_fraction, 0.0f, 1.0f);
    // Hip: over to the right and down, with the arm extended so every weapon
    // presents its business end at the same distance from the eye.
    const glm::vec3 hip{
        kViewmodelRight, -kViewmodelDown,
        glm::clamp(kViewmodelBusinessEnd - reach, kViewmodelForwardMin, kViewmodelForwardMax)};
    // A sight at s lands on the eye when the grip sits at (-s.x, -s.y, s.z).
    // Both the knife and the scoped sniper keep the hip pose.
    const glm::vec3 aimed = sight ? glm::vec3{-sight->x, -sight->y, sight->z} : hip;
    glm::vec3 offset = glm::mix(hip, aimed, aim);
    // Everything below adds motion to that rest pose; aiming scales it down.
    const float motion = glm::mix(1.0f, kAimSteadiness, aim);
    float pitch_kick = 0.0f;
    float yaw_kick = 0.0f;
    float roll_kick = 0.0f;

    const float bob_phase = state.bob_distance / kBobStrideMeters * std::numbers::pi_v<float>;
    offset.x += std::sin(bob_phase) * kBobLateral * state.bob_weight * motion;
    // abs() halves the period against the lateral swing and puts a hard
    // bottom on the dip, which is the frame the foot lands.
    offset.y -= std::abs(std::sin(bob_phase)) * kBobVertical * state.bob_weight * motion;

    const float lag_yaw = glm::clamp(shortest_yaw_delta(state.sway_yaw, camera.yaw),
                                     -kSwayMaxRadians, kSwayMaxRadians);
    const float lag_pitch =
        glm::clamp(camera.pitch - state.sway_pitch, -kSwayMaxRadians, kSwayMaxRadians);
    offset.x -= lag_yaw * kSwayMeters * motion;
    offset.y -= lag_pitch * kSwayMeters * motion;
    yaw_kick += lag_yaw * kSwayRotate;
    pitch_kick += lag_pitch * kSwayRotate;

    if (melee && state.stab.progress < 1.0f) {
        const auto pose = stab_pose(state.stab.progress);
        offset += pose.offset;
        pitch_kick += pose.rotation.x;
        yaw_kick += pose.rotation.y;
        roll_kick += pose.rotation.z;
    } else if (melee) {
        // No muzzle to rise: the impulse becomes a slash across the view,
        // and the spring's overshoot brings the blade back the other way.
        yaw_kick -= state.recoil * kSwingYawRadians;
        roll_kick -= state.recoil * kSwingRollRadians;
        offset.z += state.recoil * kSwingLungeMeters;
    } else {
        pitch_kick += state.recoil * kRecoilPitchRadians;
        yaw_kick += state.recoil * kRecoilYawRadians * (state.shots % 2 == 0 ? 1.0f : -1.0f);
        offset.z -= state.recoil * kRecoilBackMeters;
    }

    if (state.reload_remaining > 0.0f && state.reload_seconds > 0.0f) {
        // sin() over the clip: nothing at either end, everything in the
        // middle, so the weapon leaves and returns to the aim smoothly.
        const float t = 1.0f - state.reload_remaining / state.reload_seconds;
        const float arc = std::sin(t * std::numbers::pi_v<float>);
        offset.y -= arc * kReloadDropMeters;
        pitch_kick -= arc * kReloadPitchRadians;
        roll_kick += arc * kReloadRollRadians;
    }

    if (state.raise_remaining > 0.0f && state.raise_seconds > 0.0f) {
        const float remaining = state.raise_remaining / state.raise_seconds;
        const float drop = remaining * remaining;
        offset.y -= drop * kRaiseDropMeters;
        pitch_kick -= drop * kRaisePitchRadians;
    }

    glm::mat4 model{1.0f};
    model[0] = glm::vec4{right, 0.0f};
    model[1] = glm::vec4{up, 0.0f};
    model[2] = glm::vec4{-forward, 0.0f};
    model[3] =
        glm::vec4{camera.position + right * offset.x + up * offset.y + forward * offset.z, 1.0f};
    model = glm::rotate(model, pitch_kick, glm::vec3{1.0f, 0.0f, 0.0f});
    model = glm::rotate(model, yaw_kick, glm::vec3{0.0f, 1.0f, 0.0f});
    model = glm::rotate(model, roll_kick, glm::vec3{0.0f, 0.0f, 1.0f});
    return model;
}

}  // namespace game
