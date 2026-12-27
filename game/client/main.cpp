#include "engine/rendering/gl.h"
#include "game/shared/map_geometry.h"

#include <imgui.h>
#include <glm/gtc/matrix_transform.hpp>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "engine/animation/skeleton.h"
#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/audio/audio_engine.h"
#include "engine/core/log.h"
#include "engine/core/time.h"
#include "engine/core/version.h"
#include "engine/debug/imgui_layer.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/camera.h"
#include "engine/rendering/debug_draw.h"
#include "engine/rendering/decal_renderer.h"
#include "engine/rendering/gl_util.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/joint_texture.h"
#include "engine/rendering/light.h"
#include "engine/rendering/particle_renderer.h"
#include "engine/rendering/particle_sim.h"
#include "engine/rendering/postfx.h"
#include "engine/rendering/screenshot.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/shadow_map.h"
#include "engine/rendering/sky.h"
#include "engine/rendering/texture.h"
#include "game/client/map_renderer.h"
#include "game/shared/protocol.h"

#include "game/client/atmosphere.h"
#include "game/client/attachment_models.h"
#include "game/client/box_scene.h"
#include "game/client/break_effects.h"
#include "game/client/character_animation.h"
#include "game/client/character_mesh.h"
#include "game/client/class_ui.h"
#include "game/client/client_args.h"
#include "game/client/control_preferences.h"
#include "game/client/controller_view.h"
#include "game/client/cosmetic_art.h"
#include "game/client/damage_cues.h"
#include "game/client/fly_camera.h"
#include "game/client/footfall_audio.h"
#include "game/client/frame_study.h"
#include "game/client/gamepad.h"
#include "game/client/grenade_hud.h"
#include "game/client/highlight_playback.h"
#include "game/client/hit_feedback.h"
#include "game/client/horde_benchmark.h"
#include "game/client/hotbar.h"
#include "game/client/hud_bindings.h"
#include "game/client/hud_display.h"
#include "game/client/impact_decals.h"
#include "game/client/interaction_hud.h"
#include "game/client/library_ui.h"
#include "game/client/local_match.h"
#include "game/client/map_editor.h"
#include "game/client/map_preview.h"
#include "game/client/match_audio.h"
#include "game/client/match_hud.h"
#include "game/client/match_panels.h"
#include "game/client/menu.h"
#include "game/client/minimap_view.h"
#include "game/client/mode_display.h"
#include "game/client/moderation_ui.h"
#include "game/client/moving_scenery.h"
#include "game/client/net_client.h"
#include "game/client/objective_models.h"
#include "game/client/pickup_items.h"
#include "game/client/ping.h"
#include "game/client/ping_hud.h"
#include "game/client/practice_range.h"
#include "game/client/ragdolls.h"
#include "game/client/replay_session.h"
#include "game/client/results_controls.h"
#include "game/client/rocket_view.h"
#include "game/client/scoreboard.h"
#include "game/client/search_hud.h"
#include "game/client/settings_store.h"
#include "game/client/shadow_filter.h"
#include "game/client/sound_cues.h"
#include "game/client/spectator_hud.h"
#include "game/client/streak_hud.h"
#include "game/client/surface_lighting.h"
#include "game/client/survival_hud.h"
#include "game/client/tactical_effects.h"
#include "game/client/theater_hud.h"
#include "game/client/touch.h"
#include "game/client/touch_hud.h"
#include "game/client/traversal_effects.h"
#include "game/client/tutorial.h"
#include "game/client/tutorial_capture.h"
#include "game/client/tutorial_hud.h"
#include "game/client/tutorial_range.h"
#include "game/client/ui.h"
#include "game/client/update_retry.h"
#include "game/client/weapon_controls.h"
#include "game/client/weapon_effects.h"
#include "game/client/weapon_preview.h"
#include "game/client/web_maps.h"
#include "game/client/zombie_audio.h"
#include "game/client/zombie_hazards.h"
#include "game/client/zombie_props.h"
#include "game/client/zombie_renderer.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/bot.h"
#include "game/shared/break_damage.h"
#include "game/shared/breakables.h"
#include "game/shared/cosmetics.h"
#include "game/shared/door_collision.h"
#include "game/shared/duel.h"
#include "game/shared/footsteps.h"
#include "game/shared/grenade.h"
#include "game/shared/health.h"
#include "game/shared/hitscan.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/interaction.h"
#include "game/shared/interpolation.h"
#include "game/shared/lift_motion.h"
#include "game/shared/map_chunks.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/penetration.h"
#include "game/shared/player_class.h"
#include "game/shared/player_color.h"
#include "game/shared/player_movement.h"
#include "game/shared/prediction.h"
#include "game/shared/replay.h"
#include "game/shared/rng.h"
#include "game/shared/rocket.h"
#include "game/shared/search.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/surface.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

namespace {

#if defined(__EMSCRIPTEN__)
// Telemetry for the automated browser check (tools/web_smoke.mjs, run by the
// `web` CI job). Every web-only defect this project has shipped was invisible
// to the compiler -- a GLSL ES precision error, a 0x0 startup canvas, a WebGL
// uniform-indexing cliff that put one draw call at 1.5 s -- and all three
// looked identical from outside: the page loads, and then nothing moves. So
// the check watches frames go by, and a fingerprint of the pixels proves the
// frames contain a scene rather than a clear colour.
//
// Web-only on purpose. Natively the equivalent evidence is --screenshot, and
// there is no reason to carry a JS bridge into the desktop build.
// clang-format off
// The body is JavaScript, and clang-format reads it as C++: it turns the
// object literal's `frames:` into a `frames :` label. Still valid JS, but it
// reads like a typo, so this one block opts out.
EM_JS(void, fps_set_mouse_capture, (int playing), { Module.setMouseCapture(!!playing); });
EM_JS(void, fps_publish_smoke, (int frames, double seconds, int distinct_colors, double mean_luma, const char* screen), {
    const previous = Module.fpsSmoke;
    Module.fpsSmoke = {
        frames: frames,
        seconds: seconds,
        distinctColors: distinct_colors,
        meanLuma: mean_luma,
        ui: UTF8ToString(screen),
    };
    const lobby = Module.fpsSmoke.ui === 'lobby';
    if (Module.setLobby && (!previous || (previous.ui === 'lobby') !== lobby)) {
        Module.setLobby(lobby);
    }
});
// clang-format on

// Which frame to fingerprint. Late enough that the first frame's warm-up is
// over, early enough that a smoke run does not have to be long: even the
// software rasteriser CI renders with clears this in a couple of seconds.
constexpr int kSmokeSignatureFrame = 30;
#endif

// Shaders omit #version; Shader::create prepends the platform preamble
// (desktop GLSL 410 core vs WebGL2 GLSL ES 300).
// Skinning is shared by the lit and depth shaders, so the two passes cannot
// disagree about where a vertex is -- a skinned mesh that casts an unskinned
// shadow is a very confusing bug to look at.
//
// The texture grows with the supported joint count. No uniform arrays are needed.
constexpr std::string_view kSkinningGlsl = R"(
layout(location = 3) in uvec4 a_joints;
layout(location = 4) in vec4 a_weights;
uniform sampler2D u_joint_texture;   // one matrix per row, 4 RGBA texels wide
uniform bool u_skinned;

mat4 joint_matrix(uint index) {
    int row = int(index);
    return mat4(texelFetch(u_joint_texture, ivec2(0, row), 0),
                texelFetch(u_joint_texture, ivec2(1, row), 0),
                texelFetch(u_joint_texture, ivec2(2, row), 0),
                texelFetch(u_joint_texture, ivec2(3, row), 0));
}

// Returns the matrix to apply before u_model. Static geometry carries all
// weights at 0, so it must fall through to the identity rather than
// accumulating nothing and collapsing to the origin.
//
// Joint matrices arrive in a texture, not a uniform array: dynamically
// indexing a uniform array is a severe WebGL 2 performance cliff (see
// joint_texture.h).
mat4 skin_matrix() {
    if (!u_skinned) {
        return mat4(1.0);
    }
    float total = a_weights.x + a_weights.y + a_weights.z + a_weights.w;
    if (total <= 0.0) {
        return mat4(1.0);
    }
    mat4 skin = a_weights.x * joint_matrix(a_joints.x);
    if (a_weights.y > 0.0) skin += a_weights.y * joint_matrix(a_joints.y);
    if (a_weights.z > 0.0) skin += a_weights.z * joint_matrix(a_joints.z);
    if (a_weights.w > 0.0) skin += a_weights.w * joint_matrix(a_joints.w);
    // Renormalize rather than trusting the asset: weights that sum to 0.98
    // would shrink the mesh slightly, which reads as a wobble in motion.
    return skin / total;
}
)";

constexpr std::string_view kLitVertexSource = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 5) in vec4 a_tangent;   // xyz direction, w handedness
uniform mat4 u_model;
uniform mat3 u_normal_matrix;
uniform mat4 u_view_projection;
out vec3 v_world_pos;
out vec3 v_normal;
out vec2 v_uv;
out vec4 v_tangent;
void main() {
    mat4 skin = skin_matrix();
    vec4 world = u_model * skin * vec4(a_position, 1.0);
    v_world_pos = world.xyz;
    // The joint rotation has to reach the normal too, or a skinned limb keeps
    // the lighting of its bind pose. mat3 of the skin matrix is close enough
    // here: joints are rigid, with no non-uniform scale to invert-transpose.
    v_normal = u_normal_matrix * (mat3(skin) * a_normal);
    // Same transform for the tangent, and the handedness rides through
    // untouched: it is a property of the UV layout, not of the pose. A zero
    // tangent stays zero through both matrices, which is what lets the
    // fragment stage recognise geometry with no tangent frame.
    v_tangent = vec4(u_normal_matrix * (mat3(skin) * a_tangent.xyz), a_tangent.w);
    v_uv = a_uv;
    gl_Position = u_view_projection * world;
}
)";

constexpr std::string_view kLitFragmentSource = R"(
in vec3 v_world_pos;
in vec3 v_normal;
in vec2 v_uv;
#ifndef HORDE
in vec4 v_tangent;
#endif
uniform sampler2D u_base_color;
uniform sampler2D u_normal_map;
uniform float u_normal_strength;   // 0 disables the map without a rebind
uniform sampler2D u_ao;
uniform vec2 u_inv_target;
uniform bool u_use_ao;
uniform vec3 u_tint;
uniform vec3 u_light_direction;
uniform vec3 u_light_color;
uniform vec3 u_ambient;
uniform vec3 u_emissive;
uniform vec2 u_coverage;  // base alpha and mask cutoff (0 to keep all fragments)
uniform bool u_blend;
// LAMP_COUNT is fixed by the active map, so WebGL can unroll the loop.
uniform vec4 u_lamp_position[8];  // xyz, range in metres (0 for unlimited)
uniform vec4 u_lamp_direction[8]; // xyz, outer cosine (-2 for omni)
uniform vec4 u_lamp_color[8];     // radiance, inner cosine
uniform vec3 u_camera_pos;
out vec4 o_color;

// The shading normal: the normal map rotated into world space, or just the
// interpolated vertex normal where there is no tangent frame to rotate it
// with.
//
// Most of the meshes in this game take the second branch -- the character,
// the targets, anything untextured -- so it has to be the safe one. The
// guard is on the length of the ORTHOGONALIZED tangent, which catches both
// "this mesh has no tangents at all" (zero) and "interpolation left the
// tangent parallel to the normal" (also zero after projection). Normalizing
// either would produce a NaN and paint the surface black.
#ifndef HORDE
vec3 shading_normal(vec3 n) {
#ifndef STUDY_REFERENCE
    // Uniform for the entire draw, so derivatives in the sampled path
    // remain defined. Many actors and kit materials have no normal map.
    if (u_normal_strength == 0.0) return n;
#endif
    // Sampled BEFORE the guard, deliberately. texture() picks its mip level
    // from screen-space derivatives, and GLSL ES 3.00 leaves those undefined
    // inside non-uniform control flow -- which the branch below becomes the
    // moment a 2x2 quad straddles a vertex whose tangent is degenerate. No
    // mesh mixes the two today, so nothing is broken now; it would start
    // being broken the first time one does (a UV seam collapsed to a point,
    // or a viewmodel handed tangents by the loader), and the symptom would
    // be a speckled seam on some drivers and not others. Hoisting costs one
    // fetch of the 1x1 flat-normal texture on geometry that then discards it.
    vec3 tangent_normal = texture(u_normal_map, v_uv).xyz * 2.0 - 1.0;

    vec3 t = v_tangent.xyz - n * dot(n, v_tangent.xyz);
    if (dot(t, t) < 1e-12) {
        return n;
    }
    t = normalize(t);
    vec3 b = cross(n, t) * v_tangent.w;
    tangent_normal.xy *= u_normal_strength;
    return normalize(mat3(t, b, n) * tangent_normal);
}
#endif

void main() {
    vec4 texel = texture(u_base_color, v_uv);
    float alpha = texel.a * u_coverage.x;
#ifdef CUTOUT
    if (alpha < u_coverage.y) discard;
#endif
#ifdef HORDE
    fade_body();
    vec3 albedo = texel.rgb * v_skin.rgb;
#else
    vec3 albedo = texel.rgb * u_tint;
#endif
    vec3 geometric = normalize(v_normal);
#ifdef HORDE
    vec3 n = geometric;
#else
    vec3 n = shading_normal(geometric);
#endif
    vec3 l = normalize(-u_light_direction);
    vec3 to_eye = u_camera_pos - v_world_pos;
    float radius = length(to_eye);
    vec3 view_dir = to_eye / max(radius, 0.00001);
    float metal = clamp(u_metallic_roughness.x, 0.0, 1.0);
    float rough = clamp(u_metallic_roughness.y, 0.16, 1.0);

    // The sun and ambient light have independent occlusion terms.
    // The shadow bias is computed from the GEOMETRIC normal, not the mapped
    // one: it is slack for how much depth the surface's own footprint spans
    // in a shadow texel, which is a property of the triangle. Feeding it the
    // bumpy normal would modulate the bias per texel and speckle flat walls
    // with acne.
#ifdef STUDY_REFERENCE
    float visibility = sun_visibility(v_world_pos, geometric, l, radius);
#else
    // Back-facing fragments get zero direct light. Their ambient sky
    // lighting needs no sun visibility or cascade blend.
    float visibility = dot(n,l)>0.0 ? sun_visibility(v_world_pos, geometric, l, radius) : 0.0;
#endif
    vec3 direct = direct_surface(n, view_dir, l, albedo, metal, rough);
    // A blended pane has no surface in the camera depth texture.
    float ao = u_use_ao && !u_blend ? texture(u_ao, gl_FragCoord.xy * u_inv_target).r : 1.0;
    vec3 color = sky_lighting(n, view_dir, albedo, metal, rough, ao, u_ambient);
    color += direct * u_light_color * visibility;
    for (int i = 0; i < LAMP_COUNT; ++i) {
        vec3 offset = u_lamp_position[i].xyz - v_world_pos;
        float d2 = max(dot(offset, offset), 0.0001);
        float range_m = u_lamp_position[i].w;
        vec3 dir = offset * inversesqrt(d2);
        float falloff = 1.0 / max(d2, 0.04);
        if (range_m > 0.0) {
            float ratio = d2 / (range_m * range_m);
            falloff *= max(1.0 - ratio * ratio, 0.0);
        }
        float outer_cos = u_lamp_direction[i].w;
        if (outer_cos >= -1.0) {
            float cone = dot(-dir, u_lamp_direction[i].xyz);
            float width = max(u_lamp_color[i].w - outer_cos, 0.00001);
            falloff *= smoothstep(0.0, 1.0, (cone - outer_cos) / width);
        }
        if (falloff > 0.0)
            color += direct_surface(n, view_dir, dir, albedo, metal, rough)
                     * u_lamp_color[i].rgb * falloff;
    }
    o_color = vec4(apply_fog(color + u_emissive, u_camera_pos, v_world_pos),
                   u_blend ? alpha : 1.0);
}
)";

// Masked fences must leave the same holes in the shadow map and the lit pass.
constexpr std::string_view kDepthVertexSource = R"(
layout(location = 0) in vec3 a_position;
layout(location = 2) in vec2 a_uv;
out vec2 v_uv;
uniform mat4 u_model;
uniform mat4 u_light_view_projection;
void main() {
    v_uv = a_uv;
#ifdef STUDY_REFERENCE
    gl_Position = u_light_view_projection * u_model * skin_matrix() * vec4(a_position, 1.0);
#else
    // Match the lit vertex shader operation for operation. Camera depth
    // from the AO pass becomes the opaque visibility buffer.
    mat4 skin = skin_matrix();
    vec4 world = u_model * skin * vec4(a_position, 1.0);
    gl_Position = u_light_view_projection * world;
#endif
}
)";

constexpr std::string_view kDepthFragmentSource = R"(
in vec2 v_uv;
uniform vec2 u_coverage;
uniform sampler2D u_base_color;
void main() {
    if (u_coverage.y > 0.0 && texture(u_base_color, v_uv).a * u_coverage.x < u_coverage.y)
        discard;
}
)";

using game::RenderPrimitive;
using game::WeaponModel;

// One drawable submission, shared by the shadow pass and the lit pass.
enum class DrawKind : std::uint8_t {
    Crate,      // unit cube with the shared wood texture
    Fragment,   // tapered debris from broken glass or wood
    Cube,       // the unit cube (targets)
    Barricade,  // a boarded window, paid shutter or loose rail
    Hazard,     // pool, ring or emitting warning geometry
    WallGun,    // a plaque with the side profile of weapon slot mesh
    Character,  // the skinned figure, posed by `joint_offset`
    Weapon,     // a weapon in a character's hand, `mesh` is its arsenal slot
};

struct DrawItem {
    glm::mat4 model{1.0f};
    DrawKind kind = DrawKind::Cube;
    // Arsenal slot for held weapons.
    int mesh = -1;
    glm::vec3 tint{1.0f};
    // Slice into the frame's joint-matrix pool. Both passes read the same
    // slice, so a character cannot be posed differently for its shadow.
    int joint_offset = -1;
    int joint_count = 0;
    std::uint8_t weapon_skin = 0;
    bool upgraded = false;
    game::Attachments parts{};
};

// Shortest signed step from `from` to `to`, in (-pi, pi]. bot.h has the
// canonical copy, but the client has no business pulling in bot
// decision-making for three lines of angle maths. Interpolating yaw without
// this spins the long way round whenever a sample pair straddles +/-pi, which
// on screen reads as the camera glitching rather than as an angle wrap.
float shortest_yaw_delta(float from, float to) {
    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    float delta = std::fmod(to - from + std::numbers::pi_v<float>, kTwoPi);
    if (delta < 0.0f) {
        delta += kTwoPi;
    }
    return delta - std::numbers::pi_v<float>;
}

// Killcam playback rate. Must match the rate the server SAMPLES at
// (kKillCamTickStride against the 60 Hz tick), or the replay runs fast or
// slow and the moment of the shot lands somewhere other than the end.
constexpr float kKillCamPlaybackHz = 60.0f / static_cast<float>(game::kKillCamTickStride);

using game::CharacterAnimation;
using game::CharacterMotion;
using game::update_character_animation;

// The offline mannequin's demo loop: every state the machine can be in, in
// order, so the whole set can be looked at without a server. Without it the
// only way to see a strafe or a death is to arrange for someone to strafe or
// die in front of you, and a clip nobody looks at is a clip nobody notices is
// broken. Velocities are in the mannequin's own frame -- it faces -Z and
// never turns, so +X really is its right.
struct MannequinPhase {
    glm::vec3 velocity;
    bool on_ground;
    bool crouching;
    bool alive;
};
constexpr float kMannequinPhaseSeconds = 2.0f;
constexpr std::array<MannequinPhase, 9> kMannequinPhases{{
    {{0.0f, 0.0f, 0.0f}, true, false, true},    // idle
    {{0.0f, 0.0f, -5.5f}, true, false, true},   // run forward
    {{5.5f, 0.0f, 0.0f}, true, false, true},    // strafe right
    {{-5.5f, 0.0f, 0.0f}, true, false, true},   // strafe left
    {{0.0f, 0.0f, 0.0f}, true, true, true},     // crouch, still
    {{0.0f, 0.0f, -2.4f}, true, true, true},    // crouch, moving
    {{0.0f, 3.0f, -2.0f}, false, false, true},  // airborne
    {{0.0f, 0.0f, 0.0f}, true, false, true},    // touchdown, then standing
    {{0.0f, 0.0f, 0.0f}, true, false, false},   // dead; wrapping revives it
}};

// WebGL validates the comparison sampler even if the shader skips the lookup.
// Keep a one-texel depth texture bound while shadows are disabled.
constexpr int shadow_resolution(game::Quality quality) {
    if (quality == game::Quality::Off)
        return 1;
    return quality == game::Quality::Low ? 1024 : 2048;
}

// Enough for a shotgun blast (8 impacts) plus several older bursts still
// fading. Bursts are clipped rather than queued when it fills.
constexpr std::size_t kMaxParticles = 4096;

// --- particle effects ----------------------------------------------------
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

// --- first-person viewmodel ------------------------------------------------
// The held weapon, drawn from the camera basis. Nothing here is in world
// space and nothing here is simulated: like particles and the character
// animation above, the viewmodel runs on the RENDER clock and must never
// feed back into the fixed tick, or two clients would disagree about where a
// shot went because one of them had a better frame rate.

// Hip position in camera space, in metres. The same drop clears the
// tallest sight in the kit while keeping the bore below the crosshair.
constexpr float kViewmodelRight = 0.20f;
constexpr float kViewmodelDown = 0.34f;
// Aiming steadies the hands: bob and sway are damped, not removed, because a
// perfectly rigid weapon reads as a frozen frame.
constexpr float kAimSteadiness = 0.22f;
// At high magnification the sniper's reticle takes over from the model.
// Iron sights stay visible and line up with the camera via their marker.
constexpr float kScopeHidesModelAbove = 0.55f;

// Extend shorter weapons and draw longer stocks towards the shoulder.
constexpr float kViewmodelBusinessEnd = 0.76f;
// Limit arm extension and keep the breech clear of the camera.
constexpr float kViewmodelForwardMin = 0.42f;
constexpr float kViewmodelForwardMax = 0.60f;

// Near plane for the viewmodel's own projection. See the draw site: the gun
// is closer than the world's 0.05 m near plane in places.
constexpr float kViewmodelNear = 0.01f;
constexpr float kViewmodelFar = 10.0f;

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

// Everything the viewmodel remembers between frames.
struct ViewmodelState {
    // Which weapon is drawn. 0xFF means "nothing yet", so the first frame
    // raises the starting weapon instead of silently skipping the animation.
    std::uint8_t slot = 0xFF;
    float raise_remaining = 0.0f;
    float raise_seconds = 0.0f;
    float reload_remaining = 0.0f;
    float reload_seconds = 0.0f;
    bool was_reloading = false;
    float recoil = 0.0f;
    float recoil_velocity = 0.0f;
    game::StabAnimation stab;
    int shots = 0;  // parity only, so consecutive kicks alternate sideways
    float bob_distance = 0.0f;
    float bob_weight = 0.0f;
    glm::vec3 last_position{0.0f};
    bool position_valid = false;
    // The aim the gun has caught up to. The gap to the camera's is the lag.
    float sway_yaw = 0.0f;
    float sway_pitch = 0.0f;
    bool sway_valid = false;
};

// Render-only feedback starts on the same tick as the attack.
void fire_viewmodel(ViewmodelState& state, const game::WeaponConfig& config, bool stab) {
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
void update_viewmodel(ViewmodelState& state, const game::WeaponConfig& config, std::uint8_t slot,
                      bool reloading, bool quickdraw, const glm::vec3& position,
                      const glm::vec3& velocity, bool on_ground, float run_speed, float yaw,
                      float pitch, float dt) {
    if (slot != state.slot) {
        state.slot = slot;
        state.raise_seconds = std::max(game::draw_seconds(config.switch_seconds, quickdraw), 1e-3f);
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
        const auto pose = game::stab_pose(state.stab.progress);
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

void draw_capsule(eng::DebugDraw& draw, const glm::vec3& feet, float radius, float height,
                  const glm::vec3& color) {
    constexpr int kSegments = 16;
    const glm::vec3 bottom = feet + glm::vec3{0.0f, radius, 0.0f};
    const glm::vec3 top = feet + glm::vec3{0.0f, height - radius, 0.0f};
    for (int i = 0; i < kSegments; ++i) {
        const float a0 = static_cast<float>(i) / kSegments * 2.0f * std::numbers::pi_v<float>;
        const float a1 = static_cast<float>(i + 1) / kSegments * 2.0f * std::numbers::pi_v<float>;
        const glm::vec3 r0{std::cos(a0) * radius, 0.0f, std::sin(a0) * radius};
        const glm::vec3 r1{std::cos(a1) * radius, 0.0f, std::sin(a1) * radius};
        draw.line(bottom + r0, bottom + r1, color);
        draw.line(top + r0, top + r1, color);
        if (i % 4 == 0) {
            draw.line(bottom + r0, top + r0, color);
        }
    }
    draw.line(feet, feet + glm::vec3{0.0f, height, 0.0f}, color);
}

using Target = game::PracticeTarget;

struct Tracer {
    glm::vec3 from;
    glm::vec3 to;
    float ttl;
};

using game::KillFeedEntry;
using game::Settings;

enum class Mode : std::uint8_t {
    Menu,  // lobby, settings and controls
    Editor,
    Offline,     // practice range (targets)
    Online,      // connected to a server
    Replay,      // watching a recorded match, no local player
    MapPreview,  // static screenshot, without practice targets
};

// Loads one weapon's mesh instances from assets/weapons/<name>.glb.
//
// `name` is a literal from the arsenal list rather than the parsed config's
// `name=` field: a value out of an asset file has no business being joined
// onto a path, which is the same reason fire_sound is validated in
// parse_weapon_config.
//
// A weapon that fails to load simply is not drawn. A GUN that loads without a
// `muzzle` node is a broken asset and says so here, because the alternative
// is a gun that silently fires blanks for the rest of the build's life.
WeaponModel load_weapon_model(eng::AssetCache& assets, const char* name, bool melee) {
    WeaponModel model;
    const eng::GltfModel* gltf = assets.model("weapons/" + std::string(name) + ".glb");
    if (gltf == nullptr) {
        return model;
    }

    model.geometry = gltf;
    // The generator binds all gun materials to the same embedded palette.
    if (!gltf->images.empty() && gltf->images.front().valid()) {
        const auto& image = gltf->images.front();
        model.atlas.emplace(
            eng::Texture2D::from_pixels(image.width, image.height, image.pixels, true));
    }

    // Instances share the GPU copy of each primitive.
    std::vector<int> first_primitive(gltf->meshes.size(), 0);
    for (std::size_t i = 0; i < gltf->meshes.size(); ++i) {
        first_primitive[i] = static_cast<int>(model.primitives.size());
        for (const eng::GltfPrimitive& primitive : gltf->meshes[i].primitives) {
            RenderPrimitive rp{eng::GpuMesh::upload(primitive.mesh)};
            if (primitive.material >= 0) {
                const auto& material =
                    gltf->materials[static_cast<std::size_t>(primitive.material)];
                rp.colors = game::weapon_tints(material.name, glm::vec3{material.base_color});
            } else {
                rp.colors.fill(glm::vec3{1.0f});
            }
            model.primitives.push_back(std::move(rp));
        }
    }

    eng::Bounds extent;
    for (const eng::GltfNode& node : gltf->nodes) {
        if (node.mesh < 0) {
            // Mesh-less nodes are markers, read by name -- the same mechanism
            // the maps use for `spawn_N`.
            if (node.name == "muzzle") {
                model.muzzle = glm::vec3(node.transform[3]);
            } else if (node.name == "sight") {
                model.sight = glm::vec3(node.transform[3]);
            }
            continue;
        }
        const std::size_t mesh = static_cast<std::size_t>(node.mesh);
        for (std::size_t i = 0; i < gltf->meshes[mesh].primitives.size(); ++i) {
            eng::Bounds local;
            for (const eng::Vertex& vertex : gltf->meshes[mesh].primitives[i].mesh.vertices) {
                local.expand(vertex.position);
            }
            extent.expand(local, node.transform);
            model.parts.push_back({node.transform, first_primitive[mesh] + static_cast<int>(i)});
        }
    }
    // -Z is forward, so the furthest-forward geometry is the smallest z.
    if (!extent.empty()) {
        model.bounds = extent;
        model.reach = std::max(0.0f, -extent.min.z);
    }

    if (!melee && !model.muzzle) {
        eng::log::error("Weapon '{}' has no `muzzle` node; it will fire without a flash", name);
    }
    eng::log::info("Weapon {}: {} parts, {} materials, reach {:.3f} m", name, model.parts.size(),
                   model.primitives.size(), model.reach);
    return model;
}

game::InputCommand make_command(const eng::InputState& input, const Settings& settings, float yaw,
                                float pitch, std::uint32_t sequence, std::uint8_t weapon_slot) {
    game::InputCommand command;
    command.sequence = sequence;
    command.yaw = yaw;
    command.pitch = pitch;
    command.weapon_slot = weapon_slot;
    game::set_button(command, game::Button::Forward, settings.held(input, game::Action::Forward));
    game::set_button(command, game::Button::Back, settings.held(input, game::Action::Back));
    game::set_button(command, game::Button::Left, settings.held(input, game::Action::Left));
    game::set_button(command, game::Button::Right, settings.held(input, game::Action::Right));
    game::set_button(command, game::Button::Jump, settings.held(input, game::Action::Jump));
    game::set_button(command, game::Button::Reload, settings.held(input, game::Action::Reload));
    game::set_button(command, game::Button::Sprint, settings.held(input, game::Action::Sprint));
    game::set_button(command, game::Button::Crouch, settings.held(input, game::Action::Crouch));
    game::set_button(command, game::Button::Grenade, settings.held(input, game::Action::Grenade));
    game::set_button(command, game::Button::Tactical, settings.held(input, game::Action::Tactical));
    game::set_button(command, game::Button::Streak, settings.held(input, game::Action::Streak));
    return command;
}

// Damage dealt, floated in world space above where it landed.
struct DamageNumber {
    glm::vec3 world;
    float amount = 0.0f;
    float ttl = 0.0f;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::printf("fps_client %s (protocol %u)\n", eng::version_string(),
                    static_cast<unsigned>(game::kProtocolVersion));
        return 0;
    }
    const auto args = game::parse_client_args(argc, argv);
    if (args.screenshot_burst &&
        (args.screenshot_burst->empty() || !args.screenshot_at || !args.run_seconds ||
         args.screenshot || args.frame_study || args.horde_benchmark || args.tutorial_capture)) {
        eng::log::error(
            "Use --screenshot-burst PREFIX with --screenshot-at and --run-seconds "
            "outside a benchmark or another capture.");
        return 1;
    }
    if (args.frame_study &&
        (!args.run_seconds || args.connect_host || args.editor || args.watch ||
         args.start_local_match() || args.screenshot_marker || args.tutorial_capture ||
         args.replay_path || args.room || args.create_private || args.zombie_baseline ||
         (!args.horde_benchmark && args.map != "maps/coldstore.glb"))) {
        eng::log::error(
            "--frame-study requires offline Cold Store or --horde-benchmark instanced and "
            "--run-seconds");
        return 1;
    }
    if (args.horde_benchmark &&
        (!args.run_seconds || args.editor || args.start_local_match() || args.connect_host ||
         args.watch || args.screenshot_marker || args.replay_path || args.tutorial_capture ||
         args.room || args.create_private)) {
        eng::log::error("--horde-benchmark requires an offline run with --run-seconds");
        return 1;
    }
    const auto preview_kind = game::preview_kind(args.screenshot_zombie.value_or(""));
    if (args.screenshot_players &&
        (!args.screenshot_marker || args.screenshot_zombie || args.watch ||
         !game::player_preview_pose(*args.screenshot_players))) {
        eng::log::error(
            "--screenshot-players needs standing, crouched or running and an offline marker");
        return 1;
    }
    if (args.screenshot_zombie && (!args.screenshot_marker || !preview_kind || args.watch)) {
        eng::log::error(
            "--screenshot-zombie requires a valid kind and an offline --screenshot-marker");
        return 1;
    }
    if (args.screenshot_marker &&
        (!args.screenshot || !args.run_seconds || args.start_local_match() || args.editor ||
         args.connect_host || args.replay_path || args.create_private || args.room ||
         args.tutorial_capture)) {
        eng::log::error("--screenshot-marker requires an offline --screenshot with --run-seconds");
        return 1;
    }
    // Nothing else in the tree logs at Trace, so --audio-trace is in practice
    // an audio-only dump: one line per spatialized sound, giving the emitter,
    // the listener and the emitter's coordinates in the listener's own frame.
    // Far too noisy to leave on, and the only way to check the left/right
    // sign of a running client from the outside.
    eng::log::set_level(args.audio_trace ? eng::log::Level::Trace : eng::log::Level::Debug);
    eng::log::info("FPS client starting (engine {})", eng::version_string());

    if ((args.screenshot_phone || args.screenshot_minimap) && !args.screenshot) {
        eng::log::error("Phone and minimap capture require --screenshot");
        return 1;
    }
    auto window = eng::Window::create({.title = "FPS",
                                       .width = args.screenshot_phone ? 844 : 1280,
                                       .height = args.screenshot_phone ? 390 : 720,
                                       .vsync = args.vsync});
    if (!window) {
        return 1;
    }
    Settings settings = args.frame_study ? Settings{} : game::load_settings();
#if defined(__EMSCRIPTEN__)
    const bool touch_enabled = EM_ASM_INT({ return Module.touchEnabled ? 1 : 0; }) != 0;
    window->set_touch_controls(touch_enabled);
    if (!args.frame_study && touch_enabled && !settings.touch_configured) {
        game::apply_touch_defaults(settings);
        game::save_settings(settings);
    }
#else
    const bool touch_enabled = args.screenshot_phone;
#endif
    auto imgui = eng::ImGuiLayer::create(*window);
    // Both vertex stages get the same skinning helper prepended, so the two
    // passes cannot disagree about where a skinned vertex ends up.
    const std::string vertex_prefix =
        args.study_before ? "#define STUDY_REFERENCE\n" : "invariant gl_Position;\n";
    const std::string lit_vertex =
        vertex_prefix + std::string(kSkinningGlsl) + std::string(kLitVertexSource);
    const std::string depth_vertex =
        vertex_prefix + std::string(kSkinningGlsl) + std::string(kDepthVertexSource);
    std::optional<eng::Shader> lit_shader;
    std::optional<eng::Shader> cutout_shader;
    auto depth_shader = eng::Shader::create("shadow_depth", depth_vertex, "void main() {}");
    auto masked_depth = eng::Shader::create("shadow_mask", depth_vertex, kDepthFragmentSource);
    auto debug_draw = eng::DebugDraw::create();
    auto shadow_quality = args.quality.value_or(settings.shadows);
    auto shadow_map = eng::ShadowMap::create(shadow_resolution(shadow_quality));
    auto particle_renderer = eng::ParticleRenderer::create(kMaxParticles);
    auto postfx = eng::PostFx::create(window->width_px(), window->height_px(),
                                      settings.render_scale, args.study_before);
    auto sky = eng::Sky::create();
    game::SmokeRenderer smoke;
    game::BreakEffects cover;
    game::ZombieBarrierCollision barriers;
    std::array<std::optional<eng::Texture2D>, game::kMaxWeapons> wall_signs;
    auto joint_texture = eng::JointTexture::create(game::kMaxCharacterJoints);
    if (!imgui || !masked_depth || !depth_shader || !debug_draw || !shadow_map ||
        !particle_renderer || !postfx || !sky || !smoke.ready() || !cover.ready() ||
        !joint_texture) {
        return 1;
    }
    eng::ParticlePool particles{kMaxParticles};
    eng::PostFx::Settings postfx_settings;
    eng::Sky::Params sky_params;

    // --- assets & scene ---------------------------------------------------
    const auto assets_root = eng::find_assets_root();
    if (!assets_root) {
        eng::log::error("Could not locate the assets/ directory");
        return 1;
    }
    auto decal_renderer = eng::DecalRenderer::create(*assets_root / "textures/decals.png");
    auto spray_renderer = eng::DecalRenderer::create(*assets_root / "textures/decals_sprays.png");
    if (!decal_renderer || !spray_renderer)
        return 1;
    game::ui::set_spray_atlas(spray_renderer->atlas_id());
    game::ImpactDecals decals;
    game::ui::configure(*assets_root);
    game::Menu menu{*assets_root, settings};
    eng::AssetCache assets{*assets_root};
    // NOT const: the server can rotate the map out from under us between
    // matches (M51), and everything derived from it below is rebuilt when it
    // does. The path is still validated on every load, not just this one.
    std::string map_path = eng::normalize_asset_path(args.map);
    if (map_path.empty() || eng::asset_path_escapes_root(map_path)) {
        eng::log::error("--map '{}' is not a path inside assets/", args.map);
        return 1;
    }
    const eng::GltfModel* arena = nullptr;

    game::MapRenderer map_renderer;
    map_renderer.set_baseline(args.study_before);

    // Stand-ins for untextured geometry (cloth, targets) so the lit shader
    // always has something bound to sample. (128,128,255) decodes to a
    // straight-up tangent-space normal, so a material with no normal map
    // shades exactly as it did before this existed -- belt and braces
    // alongside the shader's zero-tangent fallback, since sampling a unit
    // with nothing bound is undefined rather than harmless. It is uploaded
    // LINEAR: through the sRGB decode 128 would land at 0.21, not 0.5, and
    // every "flat" surface would lean 35 degrees.
    const eng::Texture2D white =
        eng::Texture2D::checkerboard(4, 1, {255, 255, 255}, {255, 255, 255});
    constexpr std::array<std::uint8_t, 4> kFlatNormalTexel{128, 128, 255, 255};
    const eng::Texture2D flat_normal =
        eng::Texture2D::from_pixels(1, 1, kFlatNormalTexel, /*srgb=*/false);
    const eng::GpuMesh cube = eng::GpuMesh::upload(eng::MeshData::unit_cube());
    const auto pool_mesh = eng::GpuMesh::upload(game::zombies_ui::hazard_disc(false));
    const auto ring_mesh = eng::GpuMesh::upload(game::zombies_ui::hazard_disc(true));

    auto zombie_renderer = game::ZombieRenderer::create(assets);
    if (!zombie_renderer) {
        eng::log::error("Could not build the zombie renderer");
        return 1;
    }

    // --- skinned player character ------------------------------------------
    const eng::GltfModel* character_model = assets.model("models/character.glb");
    if (character_model == nullptr || character_model->skins.empty() ||
        character_model->meshes.empty()) {
        eng::log::error("Character model missing or has no skin");
        return 1;
    }
    auto character_skeleton = eng::Skeleton::from_gltf(*character_model, character_model->skins[0]);
    if (!character_skeleton) {
        return 1;
    }
    if (character_skeleton->joint_count() > game::kMaxCharacterJoints) {
        eng::log::error("Character has {} joints; the shader holds {}",
                        character_skeleton->joint_count(), game::kMaxCharacterJoints);
        return 1;
    }
    const std::vector<eng::AnimationClip> character_clips =
        eng::build_clips(*character_model, *character_skeleton);
    game::CharacterAnimator append_character_pose{*character_skeleton, character_clips};
    if (!append_character_pose.valid()) {
        eng::log::error("Player rig is missing a required motion or weapon socket");
        return 1;
    }
    const auto character_mesh = game::CharacterMesh::upload(*character_model);
    if (!character_mesh)
        return 1;
    eng::log::info("Character: {} joints, {} clips", character_skeleton->joint_count(),
                   character_clips.size());

    // Rebuilt every frame but kept allocated across frames.
    std::vector<DrawItem> draw_items;
    std::vector<glm::mat4> joint_pool;

    // Offline practice has no remote players, so a mannequin stands near the
    // centre platform: without it there is nothing skinned to look at, and
    // the whole feature would only be visible in a networked session.
    CharacterAnimation dummy_animation;
    const glm::vec3 dummy_position{11.0f, 0.0f, 10.0f};
    // The local player's own figure. Only ever drawn during the killcam, but
    // updated every frame so the death latches the position and facing this
    // player actually had when the alive flag cleared.
    CharacterAnimation self_animation;
    // Animation phase has to persist per player across frames, or every
    // figure resets to the start of its cycle every frame and never moves.
    std::unordered_map<std::uint8_t, CharacterAnimation> remote_animations;
    // Zombies (M126), by serial. A figure not drawn this frame is dropped.
    struct ZombieFigure {
        CharacterAnimation animation;
        std::uint32_t frame = 0;
    };
    std::map<std::uint16_t, ZombieFigure> zombie_figures;
    std::uint32_t zombie_frame = 0;
    // Last frame's hand transform per player, world space, for the muzzle
    // flash: fire events are handled before the draw list is built, so the
    // current frame's hand does not exist yet when the flash needs a place to
    // start. One frame of staleness at 60-plus Hz is under the duration of
    // the flash itself.
    std::unordered_map<std::uint8_t, glm::mat4> remote_hand_transforms;

    eng::PhysicsWorld world;
    game::MapMarkers arena_markers;
    game::DoorCollision doors;
    game::MovingScenery scenery;
    bool practice_use = false;
    std::uint32_t open_doors = 0;
    std::uint32_t map_tick = 0;
    const auto sync_scenery = [&](std::uint32_t mask, std::uint32_t tick, bool reset) {
        open_doors = mask;
        map_tick = tick;
        doors.apply(world, mask);
        game::sync_lifts(world, arena_markers.traversal, tick);
        if (reset) {
            scenery.reset();
            practice_use = false;
        }
    };
    game::MinimapView minimap;
    game::BreakState practice_cover;
    bool seen_cover = false;
    game::TraversalEffects traversal_fx;
    glm::mat4 light_view_projection{1.0f};
    game::Ragdolls ragdolls(world, *character_skeleton);
    glm::vec3 spawn{};
    // Optional because the map can change under it: a CharacterController
    // holds Jolt bodies belonging to ONE PhysicsWorld, and rebuilding the
    // world leaves the old controller pointing at freed memory.
    std::optional<eng::CharacterController> controller;

    // Loads a map and everything derived from it: textures, GPU meshes, the
    // static batches, the shadow projection, the collision world and the
    // controller standing in it.
    //
    // It exists as one function called TWICE -- once at startup and again
    // whenever the server rotates the map (M51) -- because the alternative is
    // two copies of this that drift. Order matters at the end: the world is
    // rebuilt before the controller, which holds Jolt bodies belonging to it.
    game::MapEditor editor;
    std::shared_ptr<const game::BoxMap> active_boxes;
    std::optional<eng::GltfModel> generated;
    const auto load_arena = [&](const std::string& path,
                                std::shared_ptr<const game::BoxMap> boxes = nullptr) -> bool {
        if (path.empty() || eng::asset_path_escapes_root(path)) {
            eng::log::error("Map '{}' is not a path inside assets/", path);
            return false;
        }
        const eng::GltfModel* loaded = nullptr;
        if (boxes) {
            if (!game::validate_box_map(*boxes).empty())
                return false;
#if defined(__EMSCRIPTEN__)
            const eng::GltfModel plain;
            const auto* palette =
                path == "maps/lobby.json" ? &plain : assets.model("maps/arena01.glb");
#else
            const auto* palette = assets.model("maps/arena03.glb");
#endif
            if (!palette)
                return false;
            generated = game::box_scene(*boxes, *palette);
            loaded = &*generated;
        } else if (!path.starts_with(game::kCustomMapPrefix) && path.ends_with(".glb")) {
            loaded = assets.model(path);
        }
        if (loaded == nullptr) {
            eng::log::error("Could not load map '{}'", path);
            return false;
        }
        std::string parse_error;
        auto parsed = game::parse_map_markers(loaded->nodes, parse_error);
        if (!parsed) {
            eng::log::error("Invalid markers in '{}': {}", path, parse_error);
            return false;
        }
        // Even practice needs a spawn. The online mode arrives separately
        // with MatchState and can change when the server rotates the map.
        if (const auto issue = game::marker_error(*parsed, game::MatchMode::Tdm)) {
            eng::log::error("Invalid markers in '{}': {}", path, *issue);
            return false;
        }
        // A fragment shader containing discard can defeat early depth tests
        // even when the material is opaque. Specialize once at map load.
        const auto lamp_count = std::min(loaded->lamps.size(), eng::kMaxLamps);
        const auto source = std::string{"#define LAMP_COUNT "} + std::to_string(lamp_count) + "\n" +
                            (args.study_before ? "#define STUDY_REFERENCE\n" : "") +
                            std::string{game::kShadowFilterGlsl} + std::string{game::kFogGlsl} +
                            std::string{eng::kEnvironmentGlsl} +
                            std::string{game::kSurfaceLightingGlsl} +
                            std::string{kLitFragmentSource};
        const bool masked = std::ranges::any_of(loaded->materials, [](const auto& material) {
            return material.alpha_mode == eng::AlphaMode::Mask;
        });
        auto lit = eng::Shader::create("lit", lit_vertex, source);
        std::optional<eng::Shader> cutout;
        if (masked)
            cutout = eng::Shader::create("cutout", lit_vertex, "#define CUTOUT\n" + source);
        if (!lit || (masked && !cutout) || !zombie_renderer->load_lighting(source))
            return false;
        lit_shader = std::move(lit);
        cutout_shader = std::move(cutout);
        arena_markers = std::move(*parsed);
        arena = loaded;
        active_boxes = std::move(boxes);
        if (!active_boxes)
            generated.reset();
        map_path = path;
        traversal_fx = {};
        eng::log::info("Map: {}", map_path);

        light_view_projection = map_renderer.load(*arena, sky_params);

        // --- physics ------------------------------------------------------------
        // A FRESH world: adding to the old one would stack two arenas.
        decals.clear();
        ragdolls.clear();
        self_animation = {};
        remote_animations.clear();
        zombie_figures.clear();
        world = eng::PhysicsWorld{};
        doors.install(world, arena_markers.traversal.doors);
        game::install_lifts(world, arena_markers.traversal);
        sync_scenery(0, 0, true);
        cover.install(world, arena_markers.breakables);
        barriers.install(world, arena_markers);
        barriers.apply(world, 0xffff);  // Disabled outside Zombies, including practice.
        seen_cover = false;
        practice_cover = {};
        minimap.reset();
        if (active_boxes) {
            game::add_box_collision(world, *active_boxes);
            minimap.hud.upload(game::make_minimap_plan(*active_boxes));
        } else {
            const auto meshes = game::map_meshes(*arena);
            game::add_map_collision(world, meshes);
            minimap.hud.upload(game::make_minimap_plan(meshes));
        }
        eng::log::info("Physics: {} static bodies", world.body_count());

        spawn = arena_markers.spawns.front();
        // Rebuilt LAST: it binds to the world above.
        controller.emplace(world, spawn);
        return true;
    };

#if defined(__EMSCRIPTEN__)
    // A small generated courtyard keeps a real scene behind the lobby
    // without making the first menu wait for an arena download.
    game::WebMaps packages;
    game::MenuAction deferred = game::MenuAction::None;
    // Loading the lobby changes map_path before command-line actions run.
    const auto launch_map = map_path;
    bool launch_from_args = false;
    if (!load_arena("maps/lobby.json",
                    std::make_shared<game::BoxMap>(args.horde_benchmark ? game::horde_stage()
                                                                        : game::starter_box_map())))
        return 1;
#else
    const bool json_map = map_path.ends_with(".json");
    if (json_map) {
        const auto content = eng::read_text_file(*assets_root / map_path);
        std::string issue;
        auto draft = content ? game::read_box_map(*content, issue) : std::nullopt;
        if (!draft) {
            eng::log::error("Cannot open {}: {}", map_path, issue);
            return 1;
        }
        editor.replace(std::move(*draft));
    }
    if (args.horde_benchmark) {
        if (!load_arena("maps/lobby.json", std::make_shared<game::BoxMap>(game::horde_stage())))
            return 1;
    } else if (json_map && !args.editor) {
        if (!load_arena("maps/editor.json", std::make_shared<game::BoxMap>(editor.map())))
            return 1;
    } else if (!load_arena(json_map ? std::string{"maps/arena01.glb"} : map_path)) {
        return 1;
    }
#endif
    game::PlayerState player;
    player.position = spawn;
    game::PlayerState previous_player = player;

    // --- gameplay: weapon, targets, audio ---------------------------------
    auto audio = eng::AudioEngine::create();  // optional: game runs silent if it fails
    game::MatchAudio match_audio(*assets_root);
    game::ZombieAmbience zombie_ambience;
    game::ReplayZombieAudio replay_zombie_audio;
    // Two deliberately separate paths. sound() is head-relative: it is for
    // things that happen TO this player -- their own weapon, their own death,
    // the hit confirmation -- which have no location in the arena, and which
    // panning would place somewhere outside their own head. sound_at() is for
    // things that happen ELSEWHERE, where knowing the direction is the whole
    // value of hearing it at all.
    const auto sound = [&](const char* name, float volume = 1.0f, float pitch = 1.0f) {
        if (audio) {
            audio->play(*assets_root / "sounds" / name, volume * settings.effects_volume, pitch);
        }
    };
    const auto sound_at = [&](const char* name, const glm::vec3& position, float volume = 1.0f,
                              float pitch = 1.0f, eng::SoundKind kind = eng::SoundKind::Other,
                              float hearing_range = 60.0f) {
        if (audio) {
            audio->play_at(*assets_root / "sounds" / name, position,
                           volume * settings.effects_volume, pitch, kind, hearing_range);
        }
    };

    const auto sync_cover = [&](std::uint64_t broken, bool silent) {
        for (const auto& piece : cover.apply(world, broken, silent))
            sound_at(piece.kind == game::BreakKind::Glass ? "glass.wav" : "crate.wav",
                     piece.center);
    };
    const auto reset_cover = [&] {
        seen_cover = false;
        practice_cover = {};
        sync_cover(0, true);
        sync_scenery(0, 0, true);
        barriers.apply(world, 0xffff);
    };

    // Footsteps. The one sound in the game that is pure information: an enemy
    // crossing the arena in silence is a fight you never knew you were in.
    // Everyone else's steps are positional and are the point of the feature;
    // your own are 2D and quiet, because they tell you nothing you did not
    // already know and at full weight would drown out the ones that do.
    constexpr float kSelfStepVolume = 0.45f;
    game::FootstepState self_footsteps;
    std::unordered_map<std::uint8_t, game::FootstepState> remote_footsteps;

    // Skipping a missing config would shift every subsequent network slot.
    game::Arsenal base_arsenal;
    std::vector<WeaponModel> weapon_models;
    for (const char* weapon_name : game::kWeaponNames) {
        const auto text =
            eng::read_text_file(*assets_root / "weapons" / (std::string(weapon_name) + ".cfg"));
        const auto parsed = text ? game::parse_weapon_config(*text) : std::nullopt;
        if (!parsed || parsed->name != weapon_name) {
            eng::log::error("Missing or invalid weapon config: weapons/{}.cfg", weapon_name);
            return 1;
        }
        base_arsenal.weapons.push_back(*parsed);
        weapon_models.push_back(load_weapon_model(assets, weapon_name, parsed->melee));
    }
    game::AttachmentModels attachments;
    if (!attachments.load(assets))
        return 1;
    game::WeaponPreview weapon_preview{weapon_models, attachments, white};
    const auto selected_build = [&] {
        auto choice = settings.spawn_class(args.weapon);
        if (args.parts && args.weapon) {
            if (*args.weapon == choice.primary)
                choice.primary_parts = *args.parts;
            else if (*args.weapon == choice.secondary)
                choice.secondary_parts = *args.parts;
        }
        return choice;
    };
    game::PlayerClass active_class = selected_build();
    auto arsenal = game::effective_arsenal(base_arsenal, active_class);
    const auto equip_class = [&](const game::PlayerClass& choice) {
        if (choice != active_class) {
            active_class = choice;
            arsenal = game::effective_arsenal(base_arsenal, choice);
        }
    };
    // The weapon whose model to draw, or nullptr when the model failed to load.
    const auto weapon_model_for = [&weapon_models](std::uint8_t slot) -> const WeaponModel* {
        if (slot >= weapon_models.size() || !weapon_models[slot].loaded()) {
            return nullptr;
        }
        return &weapon_models[slot];
    };
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    // Shot prediction (M57). Online, `loadout` above is PREDICTED: the client
    // runs the shared weapon tick on the commands it sends, exactly as it runs
    // the shared movement, and the server's WeaponStatus is a reconciliation
    // input rather than the thing the HUD draws. See shot_prediction.h.
    game::ShotLedger shot_ledger;
    // What each predicted weapon tick read, so a WeaponStatus can be caught
    // up to the present by replaying the commands the server had not yet run.
    game::WeaponInputHistory weapon_history;
    // Off when the server's magazines do not match this build's weapon
    // configs: every predicted count would then be wrong, so the shot is
    // left to the echo and the magazine to the status.
    bool shot_prediction_enabled = true;
    // How long the LAST prediction of a burst waits for its echo before it is
    // written off (every earlier one is settled by the echo after it).
    // Generous, because a late echo discarded early is drawn TWICE -- once
    // predicted, once as an unpredicted echo.
    constexpr std::uint32_t kPredictedShotExpiryTicks = 240;
    // The slot is state rather than an edge (it rides every command), so
    // seeding it here is all --weapon needs to work in BOTH offline and
    // online runs. There is no other way to put a chosen gun in front of an
    // automated screenshot: the keys 1-8 need a keyboard.
    game::BuyItem pending_buy = game::BuyItem::None;
    game::ShopControls shop;
    std::uint8_t desired_slot = args.weapon ? arsenal.clamp_slot(*args.weapon) : 0;

    // The bang for a weapon slot, straight out of its config. Deliberately not
    // arsenal.at(), whose out-of-range clamp to slot 0 would answer "what does
    // slot 9 sound like?" with the rifle -- a confident wrong answer about a
    // weapon this build does not have. The generic bang is the honest one.
    const auto fire_sound_for = [&arsenal](std::uint8_t slot) -> const char* {
        return slot < arsenal.size() ? arsenal.weapons[slot].fire_sound.c_str() : "fire.wav";
    };

    const auto gunshot = [&](std::uint8_t slot, bool suppressed,
                             const glm::vec3* source = nullptr) {
        if (!audio)
            return;
        const auto path = *assets_root / "sounds" / fire_sound_for(slot);
        const float gain = 0.9f * settings.effects_volume;
        if (source)
            audio->play_at(path, *source, gain, 1.0f, eng::SoundKind::Gunfire,
                           suppressed ? game::kSuppressedRange : 60.0f, suppressed);
        else
            audio->play(path, gain, 1.0f, suppressed);
    };

    constexpr float kTargetRadius = 0.4f;
    constexpr float kTargetHeight = 1.8f;
    constexpr float kTargetRespawnSeconds = 3.0f;
    std::vector<Target> targets = {
        {.home = {8.0f, 0.0f, -14.0f}, .position = {}, .health = {50.0f, 50.0f}},
        {.home = {-8.0f, 0.0f, -14.0f}, .position = {}, .health = {50.0f, 50.0f}},
        {.home = {0.0f, 1.5f, 0.0f}, .position = {}, .health = {50.0f, 50.0f}},  // on platform
        {.home = {12.0f, 0.0f, 6.0f},
         .position = {},
         .health = {50.0f, 50.0f},
         .respawn_remaining = 0.0f,
         .patrol_radius = 4.0f},
        {.home = {-12.0f, 0.0f, 6.0f},
         .position = {},
         .health = {50.0f, 50.0f},
         .respawn_remaining = 0.0f,
         .patrol_radius = 4.0f,
         .patrol_phase = 3.14f},
    };
    for (Target& target : targets) {
        target.position = target.home;
    }
    const auto ordinary_targets = targets;
    std::optional<game::Tutorial> tutorial;
    game::TrainingFrag training_frag;
#if !defined(__EMSCRIPTEN__)
    game::TutorialCapture walkthrough;
    bool start_walkthrough = args.tutorial_capture.has_value();
#endif
    int kills = 0;
    int deaths = 0;
    std::vector<Tracer> tracers;
    std::vector<game::RocketState> practice_rockets;
    double sim_time = 0.0;

    // --- settings, menu state, networking ---------------------------------
    if (args.name != "player") {
        settings.name = args.name;  // CLI overrides the saved name
    }
    if (audio) {
        audio->set_master_volume(settings.volume);
    }

    // Declared up here because the replay branch below aims it at the first
    // recorded spawn.
    game::FlyCamera fly;
    game::LocalMatch local;
    std::optional<game::NetClient> net;
    std::optional<game::Prediction> prediction;
    std::optional<game::ReplaySession> playback;
    auto& theater = menu.theater;
    game::SpectatorView spectator;
    game::HighlightPlayback highlight;
    std::unordered_map<std::uint8_t, CharacterAnimation> replay_animations;
    Mode mode = Mode::Menu;
    bool testing_draft = false;
    auto library_intent = game::MenuAction::None;
    std::string menu_error;

    // --- chat (M50) -------------------------------------------------------
    using game::ChatEntry;
    constexpr std::size_t kChatLogLines = 6;
    std::deque<ChatEntry> chat_log;
    bool chat_open = false;
    char chat_input[128]{};
    // Set on the frame chat opens so the text box can take focus once, and
    // so the keystroke that OPENED chat cannot also land inside it.
    bool chat_focus_pending = false;

    game::Reconnect reconnect;
    bool join_party = args.party || args.create_private;
    std::array<std::uint32_t, game::kMaxPlayers> recent_peers{};
    reconnect.port = args.port;
    char menu_name[game::kMaxNameLength + 1]{};
    char menu_ip[game::kAddressCapacity]{};
    std::snprintf(menu_name, sizeof(menu_name), "%s", settings.name.c_str());
    std::snprintf(menu_ip, sizeof(menu_ip), "%s", game::lobby_address(settings.last_ip).c_str());
    const auto connect = [&] {
        if (!reconnect.hello.spectator && settings.profile_secret.empty()) {
            menu_error = "No secure profile code. Restart or restore one in Settings.";
            return false;
        }
        if (!game::valid_server_address(reconnect.host, reconnect.port)) {
            menu_error = "Check the server address and try again.";
            return false;
        }
#if !defined(__EMSCRIPTEN__)
        if (!reconnect.host.starts_with("wss://"))
            eng::log::warn("Unencrypted connection. Use wss:// for online play.");
#endif
        if (!reconnect.waiting())
            reconnect.hello.secret = reconnect.hello.spectator ? "" : settings.profile_secret;
        spectator = {};
        reconnect.hello.player_class = selected_build();
        recent_peers = {};
        reconnect.begin_attempt();
        net = game::NetClient::connect(reconnect.host, reconnect.port, reconnect.hello);
        if (!net) {
            menu_error = game::offline_message(reconnect.host.starts_with("wss://"));
            return false;
        }
        prediction.emplace(world, spawn, arena_markers.traversal);
        return true;
    };

    const auto start_bots = [&](const std::string& path, game::MatchMode match, int bots,
                                game::BotSkill skill, game::HouseRules rules = {}) {
        if (map_path != path && !load_arena(path)) {
            menu_error = "Could not load " + path;
            return false;
        }
        if (active_boxes && std::find(active_boxes->modes.begin(), active_boxes->modes.end(),
                                      match) == active_boxes->modes.end()) {
            menu_error = "This mode is not enabled in the editor.";
            return false;
        }
        auto transport = local.start(map_path, *arena, arena_markers, base_arsenal, match, bots,
                                     skill, menu_error, active_boxes, rules);
        if (!transport)
            return false;
        game::ClientHello hello{settings.name};
        hello.player_class = selected_build();
        net = game::NetClient::attach(std::move(transport), std::move(hello));
        prediction.emplace(world, spawn, arena_markers.traversal);
        return true;
    };
    const auto watch = [&](game::Replay recording) {
        if (!game::valid_replay_map(recording.map_path) || !recording.map_path.ends_with(".glb") ||
            (recording.map_path != map_path && !load_arena(recording.map_path)) ||
            !game::valid_door_mask(recording.open_doors, arena_markers.traversal.doors.size()) ||
            std::ranges::any_of(recording.events,
                                [&](const game::ReplayEvent& event) {
                                    return (event.control == game::ReplayControl::OpenDoor ||
                                            event.control == game::ReplayControl::CloseDoor) &&
                                           event.event.peer >= arena_markers.traversal.doors.size();
                                }) ||
            game::marker_error(arena_markers, recording.mode) ||
            ((recording.mode == game::MatchMode::GunGame || game::party_mode(recording.mode)) &&
             recording.arsenal.size() != game::kMaxWeapons)) {
            menu_error = "This recording needs an unavailable map or mode.";
            return false;
        }
        theater.reset();
        playback.emplace(std::move(recording), *arena, arena_markers);
        eng::log::info("Replay: '{}', {} events", map_path, playback->replay.events.size());
        return true;
    };
    if (!args.error.empty()) {
        menu_error = args.error;
        eng::log::warn("{}", menu_error);
    } else if (args.editor) {
        mode = Mode::Editor;
    } else if (args.start_local_match()) {
#if defined(__EMSCRIPTEN__)
        launch_from_args = true;
        deferred = game::MenuAction::Bots;
#else
        game::HouseRules launch_rules;
        if (args.results_capture && game::timed_rules(args.bot_mode))
            launch_rules.time_limit = 10;
        if (start_bots(map_path, args.bot_mode, args.bots, game::BotSkill::Normal, launch_rules))
            mode = Mode::Online;
#endif
    } else if (args.connect_host || args.room || args.create_private || args.watch) {
        reconnect.host =
            args.connect_host ? *args.connect_host : game::server_host(menu_ip, reconnect.port);
        reconnect.hello = {settings.name, args.room.value_or(""), args.create_private};
        reconnect.hello.spectator = args.watch.has_value();
        reconnect.hello.watch_room = args.watch_room;
        if (connect()) {
#if defined(__EMSCRIPTEN__)
            std::snprintf(menu_ip, sizeof(menu_ip), "%s", reconnect.host.c_str());
#else
            // Keep an explicit LAN port when returning to the lobby. A WS
            // URL already contains its own authority, including IPv6 brackets.
            auto destination = reconnect.host;
            if (!destination.contains("://") && reconnect.port != 7777)
                destination += std::format(":{}", reconnect.port);
            if (destination.size() < sizeof(menu_ip))
                std::snprintf(menu_ip, sizeof(menu_ip), "%s", destination.c_str());
#endif
            mode = Mode::Online;
            if (args.net_sim.enabled()) {
                eng::log::warn("Network simulation active: {} ms +{} ms jitter, {:.1f}% loss",
                               args.net_sim.latency_ms, args.net_sim.jitter_ms,
                               args.net_sim.loss_percent);
            }
        }
    } else if (args.replay_path) {
        auto loaded = game::read_replay_file(*args.replay_path);
        if (!loaded)
            menu_error = "Recording is damaged or from an older game version.";
        else if (watch(std::move(*loaded)))
            mode = Mode::Replay;
    } else if (args.screenshot_marker || args.horde_benchmark) {
        mode = Mode::MapPreview;
    } else if (args.run_seconds && !args.tutorial_capture) {
#if defined(__EMSCRIPTEN__)
        launch_from_args = true;
        deferred = game::MenuAction::Practice;
#else
        mode = Mode::Offline;  // automated runs go straight to the range
#endif
    }
    bool online = mode == Mode::Online;
    std::deque<game::InputCommand> recent_commands;  // newest first
    std::uint32_t client_tick = 0;
    double remote_render_tick = -1.0;  // fractional server tick remote players render at
    std::array<float, 240> prediction_error_history{};
    std::size_t prediction_error_cursor = 0;
    float last_reconcile_error = 0.0f;
    eng::NetSimConfig sim_config = args.net_sim;
    std::deque<KillFeedEntry> kill_feed;
    game::PingWheel ping_wheel;
    game::PingMarkers ping_markers;
    game::HitFeedback hit_feedback;
    game::DamageCues damage_cues;
    // Where each player was last hit, so a death can be reported as a headshot.
    std::array<game::HitZone, game::kMaxPlayers> last_damage_zone{};
    std::vector<DamageNumber> damage_numbers;
    const auto rocket_burst = [&](glm::vec3 position, std::uint32_t seed) {
        decals.blast(world, position);
        emit_grenade_blast(particles, position, seed);
        sound_at("explosion.wav", position, 1.0f);
        if (mode == Mode::Offline &&
            game::blast_cover(practice_cover, arena_markers.breakables, world, position,
                              game::kRocketBlastRadius, 100.0f, game::kRocketRadius))
            sync_cover(practice_cover.broken, false);
    };
    const auto damage_target = [&](Target& target, float damage, game::HitZone zone,
                                   std::uint32_t seed) {
        const bool killed = game::apply_damage(target.health, damage);
        damage_numbers.push_back(
            {target.position + glm::vec3{0.0f, kTargetHeight * 0.7f, 0.0f}, damage, 1.1f});
        hit_feedback.confirm(killed                        ? game::HitKind::Kill
                             : zone == game::HitZone::Head ? game::HitKind::Headshot
                                                           : game::HitKind::Body);
        if (killed && zone == game::HitZone::Head)
            hit_feedback.headshot();
        if (killed) {
            target.respawn_remaining = kTargetRespawnSeconds;
            ++kills;
            emit_death_burst(particles,
                             target.position + glm::vec3{0.0f, kTargetHeight * 0.5f, 0.0f}, seed);
        }
    };
    const auto body_color = [&](std::uint8_t id) {
        return online ? game::match_player_color(*net, id) : game::player_color(id);
    };

    // Everything that has to be thrown away when the ground moves under it.
    // Two callers -- the server rotating mid-session, and finding out at the
    // welcome that it was already on a different map than we guessed -- and
    // they must not drift, for the same reason load_arena is one function
    // called twice rather than two copies.
    const auto rebuild_after_map_load = [&] {
        spectator = {};
        // Prediction held a reference into the world that just went away, so
        // it is rebuilt rather than reset.
        prediction.emplace(world, spawn, arena_markers.traversal, game::move_config(net->rules()));
        player = {};
        player.position = spawn;
        previous_player = player;
        recent_commands.clear();
        remote_render_tick = -1.0;
        kill_feed.clear();
        ping_wheel = {};
        ping_markers = {};
        minimap.reset();
    };

    float view_yaw = 0.0f;
    float view_pitch = 0.0f;
    // The duel round, and the spot, from which the player was last turned
    // toward the far end (M117). The freeze locks movement, so a different
    // spot within one round means a teleport and the player turns again.
    // Mouse look during the freeze is never overridden.
    std::uint8_t duel_faced_round = 0;
    glm::vec3 duel_faced_from{};
    const auto face_duel_opponent = [&](const glm::vec3& position) {
        const auto target = game::duel_facing(arena_markers.spawns, position);
        if (!target || args.fixed_yaw)
            return false;
        view_yaw = game::yaw_towards(position, *target);
        view_pitch = 0.0f;
        return true;
    };
    const auto crossed = [&](const game::TraversalEvent& event, const game::PlayerState& state) {
        if (!event.launched && !event.exit_yaw)
            return;
        if (event.exit_yaw)
            view_yaw = *event.exit_yaw;
        traversal_fx.burst(particles, state.position, event.exit_yaw.has_value());
        sound(event.launched ? "jumppad.wav" : "teleport.wav", 0.82f);
    };
    // The next command's sequence. Starts at 1 because the server's
    // last_processed_input starts at 0 and it only accepts sequences above
    // it: a first command numbered 0 was silently dropped, so the movement
    // predicted for it never happened and a shot predicted on it was fired
    // by the server a command or two later instead (M57 measured exactly
    // that on the first shot of every session).
    std::uint32_t input_sequence = 1;

    ViewmodelState viewmodel;
    // The flash owed to this frame's own shots. Deferred rather than emitted
    // where the shot is taken, because a shot is taken inside the fixed tick
    // and the barrel it leaves is not placed until the camera exists further
    // down the frame. `armed` also covers several shots in one frame (an smg
    // at 900 rpm can tick twice): one flash per frame is all that would be
    // visible anyway.
    bool muzzle_flash_armed = false;
    std::uint32_t muzzle_flash_seed = 0;

    float smoothed_eye_height = game::kMove.eye_height;
    // Killcam playback position, in seconds. Reset while alive rather than on
    // arrival: the message can land a frame before or after PlayerDied, and
    // keying off "am I dead" makes the ordering of the two irrelevant.
    float kill_cam_elapsed = 0.0f;
    fly.camera.position = spawn + glm::vec3{0.0f, 8.0f, 12.0f};
    fly.camera.pitch = -0.5f;
    bool fly_mode = mode == Mode::MapPreview;
    if (args.screenshot_marker) {
        const auto preview = game::map_preview_camera(arena->nodes, *args.screenshot_marker,
                                                      args.fixed_yaw.value_or(0.0f),
                                                      args.fixed_pitch.value_or(0.0f));
        if (!preview) {
            eng::log::error("No preview, spawn or objective '{}' in '{}'", *args.screenshot_marker,
                            map_path);
            return 1;
        }
        fly.camera = *preview;
        if (!game::valid_door_mask(args.preview_doors.value_or(0),
                                   arena_markers.traversal.doors.size())) {
            eng::log::error("Door preview refers to a leaf outside this map");
            return 1;
        }
        sync_scenery(args.preview_doors.value_or(0), args.preview_tick.value_or(0), true);
    } else if (args.horde_benchmark) {
        fly.camera = game::horde_camera();
    }
    bool draw_physics = false;
    bool show_debug = false;
    bool session_menu = false;
    const auto connecting = [&] {
        return online && net->state() != game::NetClient::State::InGame;
    };
    eng::InputState input;
    game::WeaponButtons weapon_buttons;
    game::ControlPreferences controls;
    game::GamepadInput pad;
    game::TouchInput touch;
    bool rating_order = false;
    bool pad_view = false;
    const auto observing = [&] { return online && net->spectator(); };
    game::PreviousWeapon previous_weapon;
    // Input reads the last displayed inventory. Rebuild for drawing after
    // the network poll and prediction in case a purchase or spawn arrived.
    const auto player_hotbar = [&] {
        if (tutorial && tutorial->lesson < game::Lesson::Switch)
            return game::Hotbar{1u << game::kRifleSlot};
        return game::Hotbar{loadout.owned, tutorial ? game::PlayerClass{} : active_class};
    };
    const auto results_phase = [&] {
        return online && !observing() && net->match_phase() == game::MatchPhase::Ended;
    };
    const auto sync_cursor = [&] {
        const bool captured =
            !touch_enabled && mode != Mode::Menu && mode != Mode::Editor &&
            mode != Mode::MapPreview && !connecting() && !session_menu && !results_phase() &&
            !show_debug && (!observing() || spectator.free()) &&
            (mode != Mode::Replay ||
             (theater.view == game::ReplayView::Free && input.is_down(eng::MouseButton::Right)));
        if (captured != window->relative_mouse()) {
            window->set_relative_mouse(captured);
        }
    };
    const auto leave_session = [&] {
        tutorial.reset();
        training_frag = {};
        online = false;
        mode = testing_draft ? Mode::Editor : Mode::Menu;
        testing_draft = false;
        library_intent = game::MenuAction::None;
        session_menu = false;
        show_debug = false;
        fly_mode = false;
        chat_open = false;
        chat_focus_pending = false;
        pending_buy = game::BuyItem::None;
        chat_log.clear();
        menu.reset();
        menu.leave_room();
        match_audio.leave(audio ? &*audio : nullptr);
        net.reset();
        local.stop();
        prediction.reset();
        playback.reset();
        replay_zombie_audio = {};
        zombie_ambience = {};
        reset_cover();
        highlight = {};
        decals.clear();
        ragdolls.clear();
        self_animation = {};
        remote_animations.clear();
        replay_animations.clear();
        kill_feed.clear();
        ping_wheel = {};
        ping_markers = {};
        minimap.reset();
        recent_commands.clear();
        remote_render_tick = -1.0;
        sync_cursor();
    };

    eng::Clock clock;
    double retry_clock = clock.elapsed();
    eng::FixedTimestep step{1.0 / game::kTickRate};

    sync_cursor();

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
#if !defined(__EMSCRIPTEN__)
    // WebGL's default framebuffer is already sRGB-correct; there is no
    // GL_FRAMEBUFFER_SRGB enable in GLES 3.0.
    glEnable(GL_FRAMEBUFFER_SRGB);
#endif

    std::array<float, 240> frame_ms_history{};
    std::size_t frame_ms_cursor = 0;

#if defined(__EMSCRIPTEN__)
    bool had_pointer_lock = false;
    bool capturing_click = false;
    int web_frames = 0;
    int web_distinct_colors = 0;
    float web_mean_luma = 0.0f;
#endif
#if !defined(__EMSCRIPTEN__)
    // Latched, so --screenshot-at writes exactly one PNG rather than
    // re-writing the same path on every frame after its deadline.
    bool screenshot_written = false;
    unsigned burst_frame = 0;
    double results_seconds = 0;
    // clock.elapsed() at the first RENDERED frame, because that is the zero
    // --screenshot-at has to be measured from. Loading assets, compiling
    // shaders and opening a window costs well over a second, so a deadline
    // measured from process start spends its first ~1.2 s before a single
    // frame exists -- and every value below that captured frame 1, which made
    // the flag useless for exactly what it is for: a 0.2 s sight transition.
    //
    // --run-seconds deliberately keeps counting from process start. It bounds
    // how long the program runs, which is a different question.
    //
    // Even at zero this cannot catch the very beginning of a fast transition:
    // FixedTimestep::kMaxPendingTicks is 8, so the first rendered frame has
    // already absorbed up to 0.133 s of simulation. The rifle's 0.20 s sight
    // raise is two-thirds done before frame 1 exists. Slow the transition
    // down in the config if that is the thing under test.
    double first_frame_elapsed = -1.0;
    double horde_start = 0.0;
#endif
    unsigned horde_frames = 0;
    game::FrameStudy study;

    bool running = true;
    // The frame body is a lambda so the same code drives a native while-loop
    // and the browser's requestAnimationFrame callback (emscripten owns the
    // loop there and code must not block).
    const auto frame = [&]() {
        minimap.begin_frame();
#if defined(__EMSCRIPTEN__)
        const auto package = packages.poll();
        if (package == game::WebMaps::State::Loading)
            return;
        if (package == game::WebMaps::State::Failed) {
            if (online)
                leave_session();
            if (deferred == game::MenuAction::Replay)
                theater.take_replay();
            if (deferred == game::MenuAction::TestMap)
                leave_session();
            deferred = game::MenuAction::None;
            launch_from_args = false;
            reconnect.stop_waiting();
            menu_error = packages.error();
        }
#endif
        game::ui::team_palette = settings.hud.team_palette;
        if (!window->poll(input, &*imgui)) {
            running = false;
        }
        if (mode == Mode::MapPreview)
            input = {};  // Poll window events without moving the camera or opening the menu.
        if (mode == Mode::Replay) {
            sync_cursor();
        }
        if (touch_enabled && mode != Mode::Editor && mode != Mode::Menu && mode != Mode::Replay &&
            !session_menu && !show_debug && !connecting() && !chat_open && !fly_mode &&
            !highlight.active()) {
            const auto display = ImGui::GetIO().DisplaySize;
            touch.update(input, {display.x, display.y}, settings.touch_sensitivity,
                         online && game::can_choose_class(*net),
                         online ? game::touch_kit(net->match_mode(), net->my_team(),
                                                  net->buy_phase() && net->self_alive())
                                : game::TouchKit::Standard);
        }
        const auto touch_menu =
            touch.layout.buttons[static_cast<std::size_t>(game::TouchButton::Menu)];
        const bool pad_menu = !menu.capturing() && settings.pressed(input, game::PadAction::Menu);
        const bool pad_back = !menu.capturing() && (mode == Mode::Menu || session_menu) &&
                              input.was_pressed(eng::PadButton::B);
        bool escape = input.was_pressed(eng::Key::Escape) || pad_menu || pad_back || touch.menu;
#if defined(__EMSCRIPTEN__)
        // Browsers can consume Escape themselves when releasing pointer lock.
        // SDL still reports relative mode until we explicitly turn it off.
        const bool locked =
            EM_ASM_INT({ return document.pointerLockElement == Module.canvas; }) != 0;
        escape |= window->relative_mouse() && had_pointer_lock && !locked;
        // The gesture used to acquire capture belongs to the interface until
        // mouse-up, even if Chrome delivered pointer lock in that same frame.
        capturing_click = input.is_down(eng::MouseButton::Left) &&
                          (capturing_click || !had_pointer_lock || !locked);
        had_pointer_lock = locked;
        const bool mouse_ready = locked && !capturing_click;
#else
        const bool mouse_ready = window->relative_mouse();
#endif
        if (escape) {
            if (mode == Mode::Editor) {
                if (!ImGui::GetIO().WantTextInput)
                    mode = Mode::Menu;
            } else if (chat_open) {
                chat_open = false;
            } else if (show_debug) {
                show_debug = false;
            } else if (connecting()) {
                reconnect.stop_waiting();
                leave_session();
            } else if (tutorial) {
                game::advance_tutorial(*tutorial, {.skip = true});
                leave_session();
            } else if (!menu.back() && mode != Mode::Menu) {
                session_menu = !session_menu;
            }
            sync_cursor();
        }
        if (mode != Mode::Editor && input.was_pressed(eng::Key::F2) && !chat_open &&
            !session_menu) {
            show_debug = !show_debug;
            sync_cursor();
        }
        // Never let the tap which skipped a highlight activate an exit.
        const bool results_visible = results_phase() && !highlight.active() && !session_menu &&
                                     !escape && !chat_open && !show_debug &&
                                     net->summary().has_value();
        const bool scoreboard_held =
            args.scoreboard || touch.scoreboard || settings.held(input, game::Action::Scoreboard);
        const bool can_switch =
            !fly_mode && (mode == Mode::Offline ||
                          (online && !observing() && net->self_alive() && !net->combat_frozen() &&
                           net->match_phase() != game::MatchPhase::Ended && !scoreboard_held));
        if (can_switch)
            previous_weapon.observe(loadout.slot, loadout.owned);
        // Claim the shortcut before gameplay sees Reload, then reuse the
        // session menu for cursor capture, touch and gamepad navigation.
        if (online && !local.active() && !observing() && !session_menu && !show_debug &&
            !connecting() && !chat_open && !highlight.active() && !escape &&
            (scoreboard_held || net->match_phase() == game::MatchPhase::Ended) &&
            input.was_pressed(eng::Key::R)) {
            menu.open_players();
            session_menu = true;
            sync_cursor();
        }
        const bool blocked = !input.focused() || input.lost_focus() || mode == Mode::Editor ||
                             session_menu || show_debug || connecting() || mode == Mode::Menu;
        if (observing() || (online && (net->uses_team_camera() || net->paused()))) {
            fly_mode = false;
        } else if (!tutorial && input.was_pressed(eng::Key::F1) && !blocked && !chat_open) {
            fly_mode = !fly_mode;
            eng::log::debug("fly mode: {}", fly_mode);
        }
        if (input.was_pressed(eng::Key::F3)) {
            draw_physics = !draw_physics;
        }
        if (online && !local.active() && !observing() && !blocked && !chat_open &&
            !highlight.active() && net->match_phase() == game::MatchPhase::Ended &&
            input.was_pressed(eng::Key::U) && net->library().can_vote(net->server_map()))
            net->request_library({game::LibraryAction::Vote, net->server_map()});
        if (online && !blocked && !chat_open && !highlight.active() && scoreboard_held &&
            net->match_phase() != game::MatchPhase::Ended && input.was_pressed(eng::Key::L))
            rating_order = !rating_order;
        if (!observing() && !blocked && !chat_open && !highlight.active() && online &&
            net->match_phase() != game::MatchPhase::Ended && scoreboard_held) {
            for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
                if (game::PlayerShortcut{id}.pressed(input))
                    net->toggle_mute(id);
            }
        } else if (!observing() && (!online || !net->paused()) && !blocked && !chat_open &&
                   !highlight.active()) {
            if (online)
                game::update_class_picker(*net, settings, input, touch.next_class);
            const bool buying = online && net->buy_phase() && net->self_alive();
            if (buying) {
                const auto display = ImGui::GetIO().DisplaySize;
                const auto item = shop.update(settings, input, display.x, display.y);
                if (game::allowed_purchase(item, net->rules()))
                    pending_buy = item;
            } else if (online && net->match_phase() == game::MatchPhase::Ended) {
                for (std::uint8_t i = 0; i < game::kWeaponActions.size(); ++i) {
                    if (settings.pressed(input, game::kWeaponActions[i]))
                        net->cast_vote(i);
                }
            } else if (can_switch) {
                // Keep sending the chosen weapon ID every tick, even if
                // the packet carrying the original switch was dropped.
                if (settings.pressed(input, game::Action::LastWeapon) &&
                    !settings.conflict(game::Action::LastWeapon))
                    desired_slot = previous_weapon.slot().value_or(desired_slot);
                for (std::size_t i = 0; i < game::kWeaponActions.size(); ++i) {
                    if (settings.pressed(input, game::kWeaponActions[i])) {
                        desired_slot = player_hotbar().weapon(i).value_or(desired_slot);
                    }
                }
            }
        }

        const double frame_seconds = clock.tick();
        const bool studying =
            args.frame_study && (mode == Mode::Offline || mode == Mode::MapPreview);
        const double dt =
            studying ? (study.profiling() || study.complete() ? 0.0 : 1.0 / 60.0) : frame_seconds;
        const double retry_now = clock.elapsed();
        reconnect.advance(retry_now - retry_clock, connecting() && !local.active());
        retry_clock = retry_now;
        if (reconnect.expired()) {
            reconnect.timeout(menu_error);
            if (online)
                leave_session();
        }

        // View angles update every render frame for minimal aim latency;
        // simulation consumes the latest angles at each fixed tick.
        // Chat opens on T or Enter, and only online -- there is nobody to talk
        // to in offline practice, and a stray T there would silently eat the
        // player's next few keystrokes.
        if (online && !local.active() && !chat_open && !blocked && !highlight.active() &&
            (settings.pressed(input, game::Action::Chat) || input.was_pressed(eng::Key::Enter))) {
            chat_open = true;
            chat_focus_pending = true;
            chat_input[0] = '\0';
        }

        auto ping_input = game::read_ping_input(input, settings);
#if !defined(__EMSCRIPTEN__)
        if (args.auto_ping && first_frame_elapsed >= 0.0) {
            const auto elapsed = clock.elapsed() - first_frame_elapsed;
            const bool held = elapsed >= 1.0 && elapsed < 3.0;
            ping_input = {held, held, {64, 0}};
        }
#endif
        const bool ping_enabled = online && !net->paused() && !observing() && !blocked &&
                                  !chat_open && !fly_mode && !highlight.active() &&
                                  !scoreboard_held && game::can_ping(*net);
        if (const auto request = ping_wheel.update(ping_input, clock.elapsed(), ping_enabled))
            net->send_ping(*request);
        if (online && !local.active() && !observing() && !blocked && !chat_open && !fly_mode &&
            !highlight.active() && !scoreboard_held && !ping_wheel.captures_look() &&
            settings.pressed(input, game::Action::Spray) &&
            !settings.conflict(game::Action::Spray) &&
            net->state() == game::NetClient::State::InGame && !net->paused() && net->self_alive() &&
            net->match_phase() != game::MatchPhase::Ended && !net->round_result() &&
            net->cosmetics(net->my_id()).spray != 0)
            net->send_spray();

        // Mouse deltas never enter the aim-assist path. Only a fresh stick
        // motion or trigger press hands the camera back to a controller.
        const bool mouse_input = input.mouse_dx() != 0 || input.mouse_dy() != 0 ||
                                 input.is_down(eng::MouseButton::Left) ||
                                 input.is_down(eng::MouseButton::Right);
        if (blocked || (online && net->paused()) || chat_open || fly_mode || mode == Mode::Replay ||
            highlight.active() || pad_menu || pad_back) {
            touch = {};
            pad = {};
            pad_view = false;
        } else {
            const float seconds = static_cast<float>(std::min(dt, 0.1));
            pad.update(input, settings, seconds);
            if (ping_wheel.captures_look() || mouse_input || touch.look != glm::vec2{} ||
                !input.gamepad_connected()) {
                pad_view = false;
            } else if (pad.look != glm::vec2{} || settings.pressed(input, game::PadAction::Aim) ||
                       settings.pressed(input, game::PadAction::Fire)) {
                pad_view = true;
            }
            const auto cycle = pad.cycle || touch.cycle ? 1
                               : mouse_ready            ? -input.mouse_wheel()
                                                        : 0;
            if (!ping_wheel.captures_look() && cycle && can_switch)
                desired_slot = player_hotbar().cycle(desired_slot, cycle);

            const float zoom =
                game::ads_lerp(arsenal.at(loadout.slot).ads_fov_scale, loadout.ads_fraction);
            const float aim_scale =
                zoom * game::ads_lerp(game::aim_multiplier(settings, arsenal.at(loadout.slot)),
                                      loadout.ads_fraction);
            if (mouse_ready && !ping_wheel.captures_look()) {
                const float sensitivity = settings.sensitivity * aim_scale;
                view_yaw += input.mouse_dx() * sensitivity;
                view_pitch += (settings.invert_y ? 1.0f : -1.0f) * input.mouse_dy() * sensitivity;
            }
            if (!ping_wheel.captures_look()) {
                view_yaw += touch.look.x * aim_scale;
                view_pitch += (settings.invert_y ? -1.0f : 1.0f) * touch.look.y * aim_scale;
            }
            if (pad_view && pad.active && (!online || net->self_alive())) {
                game::AssistTargets candidates;
                std::span<const game::SmokeCloud> clouds;
                if (online) {
                    candidates.gather(*net, remote_render_tick);
                    clouds = net->smoke_clouds();
                } else {
                    for (const Target& target : targets)
                        if (target.alive())
                            candidates.add(target.position, kTargetHeight);
                }
                const glm::vec3 eye =
                    player.position + glm::vec3{0, game::eye_height_for(player), 0};
                const auto delta = game::assist_look(
                    pad_view,
                    (settings.toggle_aim ? controls.aiming() : pad.aim) && !player.sprinting,
                    {view_yaw + loadout.recoil.yaw, view_pitch + loadout.recoil.pitch},
                    pad.look * zoom, seconds, eye, candidates.view(), world, clouds,
                    online ? net->server_tick() : 0u);
                view_yaw += delta.x;
                view_pitch += delta.y;
            }
            view_pitch = std::clamp(view_pitch, -eng::Camera::kMaxPitchRadians,
                                    eng::Camera::kMaxPitchRadians);
        }

        const bool reload_requested = !blocked && settings.pressed(input, game::Action::Reload);
        bool reload_consumed = false;

        const bool was_connecting = connecting();
        const bool was_member = online && net->in_party();
        const bool paused = session_menu && (!online || local.active());
        if (online && !paused) {
            net->set_simulation(sim_config);
            if (local.active())
                local.advance(dt);
            const auto previous_phase = net->match_phase();
            const bool party_lobby = net->party().in_lobby;
            net->advance_effects(static_cast<float>(dt));
            if (net->server_map() == map_path)
                net->set_door_count(arena_markers.traversal.doors.size());
            net->poll();
            if (net->take_party_return()) {
                reconnect.stop_waiting();
                leave_session();
                return;
            }
            if (!local.active() && !observing() && net->state() == game::NetClient::State::InGame) {
                bool changed = false;
                for (const auto& [id, other] : net->players()) {
                    if (id >= recent_peers.size() || id == net->my_id() || other.bot ||
                        !other.peer || recent_peers[id] == other.peer || other.name.empty())
                        continue;
                    recent_peers[id] = other.peer;
                    changed |= settings.remember_player(other.name);
                }
                if (changed)
                    game::save_settings(settings);
            }
            if (!party_lobby && net->party().in_lobby) {
                menu.reset();
                menu.open_party();
                session_menu = true;
                chat_open = false;
                show_debug = false;
            } else if (party_lobby && !net->party().in_lobby && menu.showing_party()) {
                menu.reset();
                session_menu = false;
            }
            if (party_lobby != net->party().in_lobby || previous_phase != net->match_phase())
                sync_cursor();
            match_audio.observe(*net);
            // A first map download can defer the rest of this frame.
            if (was_connecting && !connecting()) {
                session_menu = reconnect.hello.create_private && !local.active();
                sync_cursor();
            }
#if defined(__EMSCRIPTEN__)
            // Do not reconcile or simulate a single tick in the old world.
            // The reliable map-change notification stays queued until the
            // corresponding package is installed, including on late joins.
            if (net->state() == game::NetClient::State::InGame && !net->server_map().empty() &&
                net->server_map() != map_path &&
                packages.request(net->custom_map(net->server_map()) ? "maps/arena01.glb"
                                                                    : net->server_map()))
                return;
#endif
            if (net->take_pause_reset()) {
                // Drop actions in flight across either timeout boundary.
                // Fresh full snapshots restore position and the held weapon.
                if (net->paused() || !prediction->pending().empty())
                    prediction->reset(player.position, net->infected(), net->server_tick());
                recent_commands.clear();
                weapon_history.clear();
                shot_ledger.clear();
                pending_buy = game::BuyItem::None;
                ping_wheel = {};
                remote_render_tick = -1.0;
            }
            if (net->match_phase() != previous_phase || net->round_result()) {
                ping_wheel = {};
                ping_markers = {};
                minimap.reset();
            }
            if (const auto info = net->take_room_info()) {
                reconnect.hello.room = info->code;
                menu.update_room(*info, game::invite_link(info->code, menu_ip));
                if (settings.remember_room(info->code))
                    game::save_settings(settings);
                if (std::exchange(join_party, false) && !observing()) {
                    net->party_action(game::PartyAction::Join);
                    if (!info->owner) {
                        menu.open_party();
                        session_menu = true;
                        sync_cursor();
                    }
                }
            }
            if (library_intent != game::MenuAction::None &&
                net->state() == game::NetClient::State::InGame && net->room_owner()) {
                const auto intent = std::exchange(library_intent, game::MenuAction::None);
                menu.open_library(
                    *net, intent == game::MenuAction::Publish ? &editor.publication() : nullptr,
                    true);
                session_menu = true;
                sync_cursor();
            }
            if (net->take_room_reset()) {
                // A new simulation can start on the same map. Keep command
                // numbers monotonic, but never replay the old match's inputs.
                reset_cover();
                rebuild_after_map_load();
                weapon_history.clear();
                pending_buy = game::BuyItem::None;
                highlight = {};
                hit_feedback = {};
                damage_cues = {};
                damage_numbers.clear();
                tracers.clear();
                decals.clear();
                ragdolls.clear();
                remote_animations.clear();
                remote_footsteps.clear();
                remote_hand_transforms.clear();
            }
            // Drop cached poses before processing fire events. Hidden
            // movement should never sound like a stride on reappearance.
            for (const auto& [id, remote] : net->players()) {
                if (!remote.seen_in_snapshot || remote.new_track) {
                    remote_animations.erase(id);
                    remote_footsteps.erase(id);
                    remote_hand_transforms.erase(id);
                }
            }
            if (net->self_alive()) {
                kill_cam_elapsed = 0.0f;
            }

            // --- shot prediction bookkeeping (M57) ----------------------
            // Before the tick loop, so the first tick of a new life predicts
            // on a fresh magazine rather than the dead life's.
            const auto status = net->take_weapon_status();
            // Reliable status can precede the first snapshot after spawning.
            // Always reconcile its magazine against the class in that message.
            equip_class(status ? status->active_class : net->active_class());
            loadout.owned = net->owned();
            loadout.quickdraw = net->quickdraw();
            loadout.zombie_perks = net->zombie_perks();
            loadout.upgrades = net->upgrades();
            if (net->match_mode() == game::MatchMode::Survival && net->buy_phase()) {
                // The wave refill supersedes shots sent in flight when the
                // last enemy fell. No combat commands run during the break.
                weapon_history.clear();
                shot_ledger.clear();
            }
            if (net->take_loadout_reset()) {
                controls.reset(settings, input);
                weapon_buttons = {};
                // Welcome or respawn: a fresh loadout on the server, and the
                // shots predicted in the previous life answer to nothing.
                // The input history is NOT cleared: the commands sent since
                // the server respawned us -- while this side still thought
                // it was dead -- are ones the server is running, and the
                // respawn's own WeaponStatus (sent with it) says exactly
                // which commands its fresh loadout already includes.
                game::reset_loadout(loadout, arsenal);
                previous_weapon = {};
                loadout.slot = arsenal.clamp_slot(net->self_weapon_slot());
                desired_slot =
                    args.weapon && net->owns_slot(*args.weapon) ? *args.weapon : loadout.slot;
                shot_ledger.clear();
            }
            // MatchState and WeaponStatus share the reliable channel. Restore
            // the no-reload rule before replaying any unacknowledged shots.
            loadout.chamber = net->match_mode() == game::MatchMode::Oitc;
            if (status) {
                const std::uint8_t slot = arsenal.clamp_slot(status->slot);
                if (net->combat_frozen() || !net->owns_slot(desired_slot)) {
                    desired_slot = slot;
                }
                // A map change can deliver its new inventory just before
                // MatchState. One in the Chamber overrides the stock capacity.
                const bool single = slot == game::kPistolSlot &&
                                    status->owned == game::kChamberWeapons && status->magazine == 1;
                const int expected_magazine = game::weapon_capacity(
                    arsenal.at(slot), game::owns_weapon(status->upgrades, slot));
                if (shot_prediction_enabled && !single && status->magazine != 0 &&
                    status->magazine != expected_magazine) {
                    eng::log::warn(
                        "Server magazine for slot {} is {}, this build's is {}: shots will not "
                        "be predicted (weapon configs differ)",
                        slot, status->magazine, expected_magazine);
                    shot_prediction_enabled = false;
                }
                weapon_history.acknowledge(status->input_sequence);
                const int ammo_before = loadout.weapons[loadout.slot].ammo;
                const std::size_t replayed =
                    game::reconcile_loadout(loadout, arsenal, *status, weapon_history);
                eng::log::debug(
                    "weapon: status at seq {} (slot {} ammo {}), replayed {}: ammo {} -> {}",
                    status->input_sequence, status->slot, status->ammo, replayed, ammo_before,
                    loadout.weapons[loadout.slot].ammo);
            }
            if (const std::size_t expired =
                    shot_ledger.expire(client_tick, kPredictedShotExpiryTicks)) {
                eng::log::debug("shot: {} prediction(s) expired with no echo", expired);
            }
            // The server rotated between matches (M51): rebuild the world
            // and everything standing in it. This runs BEFORE the map check
            // below, which would otherwise see the new name against the old
            // geometry and treat a change the server just told us how to
            // follow as a mismatch.
            if (const auto next_map = net->take_map_change()) {
                highlight = {};
                if (load_arena(*next_map, net->custom_map(*next_map))) {
                    rebuild_after_map_load();
                    eng::log::info("Rotated to '{}'", *next_map);
                } else {
                    // The one failure that cannot be recovered from here: we
                    // are connected to a server simulating geometry we cannot
                    // load, so every position it sends is meaningless.
                    menu_error =
                        "server rotated to " + *next_map + ", which this client cannot load";
                    reconnect.stop_waiting();
                    leave_session();
                }
            }
        }
        if (online) {
            // Geometry has to be loaded before the server can be asked which
            // map it runs, so the welcome is the first chance to find out we
            // guessed wrong. A mismatch is not a degraded match, it is a
            // different world: shots stop at walls the server has never heard
            // of and every authoritative position is meaningless. It cannot
            // be played through.
            //
            // So LOAD what the server is actually running, rather than
            // refusing it. Every arena ships inside the client, and the
            // welcome names the one to switch to -- the same move the
            // rotation above already makes, arriving through a different
            // door. Refusing is kept for the case that check was really
            // written for: a map this client genuinely does not have.
            //
            // Refusing outright is what made a ROTATING server unjoinable
            // for half its uptime. Players already in the match followed the
            // rotation fine; anyone arriving during the second map was told
            // to "relaunch with --map", which a browser cannot do -- it has
            // no argv, and its query string does not take a map.
            const bool map_differs = net->state() == game::NetClient::State::InGame &&
                                     !net->server_map().empty() && net->server_map() != map_path;
            std::optional<std::string> map_error;
            if (map_differs) {
                const std::string wanted = net->server_map();
                if (load_arena(wanted, net->custom_map(wanted))) {
                    rebuild_after_map_load();
                    eng::log::info("Server is on '{}'; loaded it and joined", wanted);
                } else {
                    map_error = "server is on " + wanted + ", which this client cannot load";
                }
            }
            // A snapshot can cross the reliable map/mode change in flight.
            // Only compare markers once the two channels agree on a mode.
            if (!map_error && net->state() == game::NetClient::State::InGame &&
                net->match_phase() == game::MatchPhase::Playing &&
                net->match_mode() == net->objectives().mode) {
                if (const auto issue = game::marker_error(arena_markers, net->match_mode())) {
                    map_error = map_path + ": " + *issue;
                }
            }
            if (!map_error && net->state() == game::NetClient::State::InGame &&
                !game::valid_door_mask(net->open_doors(), arena_markers.traversal.doors.size()))
                map_error = "Server sent a door outside the current map.";
            // Made it in: whatever we were waiting out is over.
            if (net->state() == game::NetClient::State::InGame && reconnect.waiting()) {
                eng::log::info("Reconnected after {} attempt(s)", reconnect.attempts);
                reconnect.stop_waiting();
            }
            // Server gone or refused us: back to the menu.
            const bool rejected = net->state() == game::NetClient::State::Rejected;
            const bool disconnected = net->state() == game::NetClient::State::Disconnected;
            const bool no_welcome =
                was_connecting && connecting() && !local.active() && reconnect.handshake <= 0;
            if (map_error || disconnected || rejected || no_welcome) {
                const auto reason = rejected ? std::optional{net->reject_reason()} : std::nullopt;
                if (!net->moderation().removal().empty()) {
                    reconnect.stop_waiting();
                    menu_error = net->moderation().removal();
                } else if (map_error) {
                    reconnect.stop_waiting();
                    eng::log::error("{}", *map_error);
                    menu_error = *map_error;
                } else if (local.active()) {
                    reconnect.stop_waiting();
                    menu_error = "Local match stopped. Restart the bot match.";
                } else if (disconnected && !was_connecting && !net->lost_connection()) {
                    reconnect.stop_waiting();
                    menu_error = "The server sent an invalid map. Try a different room.";
                } else if (!reconnect.handle_failure(menu_error, net->updating(), reason,
                                                     net->lost_connection())) {
                    menu_error = rejected
                                     ? net->rejection_message()
                                     : game::offline_message(reconnect.host.starts_with("wss://"));
                } else if (reconnect.kind == game::RetryKind::Temporary && was_member) {
                    join_party = true;
                }
                leave_session();
            }
        }

        // The welcome can change the rules without changing maps. Bind the
        // predictor before any spawn, input or reconciliation for this match.
        const auto movement = online     ? game::move_config(net->rules())
                              : playback ? game::move_config(playback->replay.rules)
                                         : game::kMove;
        if (online && prediction->movement() != movement)
            prediction.emplace(world, spawn, arena_markers.traversal, movement);

        // Apply reliable round spawns after a map rebuild and before
        // predicting the first input at the new position.
        if (online) {
            prediction->track_doors(doors, net->open_doors());
            barriers.apply(world, net->match_mode() == game::MatchMode::Zombies
                                      ? net->economy().opened
                                      : std::uint16_t{0xffff});
            // Use the same collision for new commands and the later replay
            // of pending commands. Joining an already damaged map is quiet.
            if (const auto broken = net->broken()) {
                sync_cover(*broken, !seen_cover || highlight.active());
                seen_cover = true;
            }
            for (const auto& respawn : net->take_respawn_events()) {
                ragdolls.remove(respawn.player);
                if (respawn.player == net->my_id()) {
                    damage_cues = {};
                    prediction->reset(respawn.position, net->infected(), net->server_tick());
                    player = prediction->state();
                    previous_player = player;
                    // A duel starts looking down the arena at the opponent.
                    if (net->match_mode() == game::MatchMode::Duel)
                        face_duel_opponent(respawn.position);
                }
            }
        }

        // Only remote matches send neutral commands through the pause menu.
        if (playback) {
            const bool seeking = theater.seek && *theater.seek != playback->cursor.tick() + 1;
            if (seeking) {
                replay_zombie_audio = {};
                zombie_ambience = {};
                replay_animations.clear();
                tracers.clear();
                decals.clear();
                viewmodel = {};
            }
            playback->advance(theater, paused ? 0.0 : dt);
            sync_cover(playback->cursor.game().broken(), seeking);
            sync_scenery(playback->cursor.game().open_doors(),
                         playback->cursor.game().current_tick(), seeking);
            if (playback->replay.mode == game::MatchMode::Zombies)
                barriers.apply(world, playback->cursor.game().economy().opened);
        }
        if (!paused && (!online || !net->paused())) {
            step.advance(dt);
        }
        const bool active_inputs =
            !blocked && !chat_open && !fly_mode && !observing() && mode != Mode::Replay &&
            !highlight.active() &&
            (!online || (!net->paused() && !net->combat_frozen() && net->self_alive() &&
                         net->match_phase() != game::MatchPhase::Ended));
        if (!active_inputs) {
            controls.reset(settings, input);
            touch.aim = false;
        }
        weapon_buttons.update(settings, input, mouse_ready && active_inputs);
        const auto apply_preferences = [&](game::InputCommand& command) {
            if (active_inputs) {
                controls.apply(command, settings, arsenal.at(command.weapon_slot));
                touch.aim = controls.aiming();
            }
        };
        const auto after_shot = [&](const game::WeaponTickResult& result) {
            if (result.fired && settings.auto_switch && active_inputs && can_switch && !tutorial)
                desired_slot =
                    game::next_loaded_weapon(loadout, arsenal, player_hotbar(), desired_slot);
        };
        while (step.consume_tick()) {
            sim_time += game::kTickSeconds;
            ++client_tick;
            previous_player = player;

            if (mode == Mode::Replay)
                continue;
            if (observing() || fly_mode || mode == Mode::Menu || mode == Mode::Editor) {
                continue;
            }

            // Applied to both modes so screenshot runs can aim at whatever
            // the change under test needs to show. Pitch is clamped the same
            // way the mouse path clamps it -- past +-89 degrees the view
            // basis flips over and the frame is useless as evidence.
            // Round one arrives with the join rather than a respawn. Turn
            // once per round, at the freeze, when standing at a duel start.
            if (online && net->match_mode() == game::MatchMode::Duel &&
                net->match_phase() == game::MatchPhase::Playing) {
                const auto& round = net->round();
                const bool moved = glm::distance(duel_faced_from, player.position) > 1.0f;
                if (round.phase == game::RoundPhase::Buy && net->self_alive() &&
                    (round.number != duel_faced_round || moved)) {
                    const auto starts = game::duel_starts(arena_markers.spawns);
                    const auto near = [&](const glm::vec3& start) {
                        return glm::distance(glm::vec2{start.x, start.z},
                                             glm::vec2{player.position.x, player.position.z}) <
                               1.5f;
                    };
                    if (starts && (near(starts->first) || near(starts->second)) &&
                        face_duel_opponent(player.position)) {
                        duel_faced_round = round.number;
                        duel_faced_from = player.position;
                    }
                }
            } else if (!online || net->match_phase() != game::MatchPhase::Playing) {
                duel_faced_round = 0;
            }
            if (args.fixed_yaw) {
                view_yaw = *args.fixed_yaw;
            }
            if (args.fixed_pitch) {
                view_pitch = std::clamp(*args.fixed_pitch, -eng::Camera::kMaxPitchRadians,
                                        eng::Camera::kMaxPitchRadians);
            }
            // --auto-fire PULLS the trigger rather than holding it down. Held,
            // it could never fire a semi-automatic weapon at all -- the
            // shotgun and the sniper need the trigger released between shots,
            // so both fired exactly once and then sat there, and nothing that
            // needs a shotgun to keep shooting could be verified. Every other
            // tick costs an automatic weapon at most one tick of delay against
            // its own cooldown.
            const bool auto_fire_now = args.auto_fire && client_tick % 2 == 0;

            if (online) {
                // Nothing is simulated until the server has said welcome.
                // Before it there is nobody to send a command to (send_input
                // drops it), so a command made here would only spend a
                // sequence number: the first one the server then sees is
                // already that far ahead of the 0 it expects, and a handshake
                // longer than kMaxInputAhead ticks got EVERY input refused
                // forever. It would also predict shots and movement for a
                // player who does not exist yet.
                if (net->state() != game::NetClient::State::InGame) {
                    continue;
                }
                // Predict locally with the shared movement code; the server
                // corrects us via reconcile() below. While dead, inputs keep
                // flowing (so acks stay in sync) but nothing is predicted.
                game::InputCommand command = make_command(input, settings, view_yaw, view_pitch,
                                                          input_sequence++, desired_slot);
                weapon_buttons.apply(command);
                pad.apply(command);
                touch.apply(command);
                apply_preferences(command);
                if (args.auto_fire) {
                    game::set_button(command, game::Button::Fire, auto_fire_now);
                }
                if (args.aim) {
                    game::set_button(command, game::Button::Aim, true);
                }
                if (args.tactical && command.sequence == 60) {
                    game::set_button(command, game::Button::Tactical, true);
                }
                if (args.grenade_cook) {
                    // Pin out at one second, released `grenade_cook` later.
                    // Measured on the SIMULATION clock, so the cook lasts the
                    // duration asked for whatever the frame rate is.
                    const double now = static_cast<double>(client_tick) * game::kTickSeconds;
                    game::set_button(command, game::Button::Grenade,
                                     now >= 1.0 && now < 1.0 + *args.grenade_cook);
                }
                if (args.auto_door && command.sequence == 120)
                    game::set_button(command, game::Button::Use, true);
                if (args.auto_walk) {
                    game::set_button(command, game::Button::Forward, true);
                }
                if (chat_open || blocked || net->match_phase() == game::MatchPhase::Ended) {
                    command.buttons = 0;
                }
                // Queue the key edge until a simulation tick, then include
                // it in the usual redundant input history for packet loss.
                if (net->combat_frozen()) {
                    command.buttons = 0;
                    command.weapon_slot = loadout.slot;
                    if (!blocked && !chat_open && net->buy_phase() && net->self_alive()) {
                        game::set_buy_item(command, pending_buy);
                    }
                } else if (!net->owns_slot(command.weapon_slot)) {
                    command.weapon_slot = loadout.slot;
                }
                pending_buy = game::BuyItem::None;
                game::TraversalEvent crossing;
                if (net->self_alive()) {
                    crossing = prediction->tick(command);
                    crossed(crossing, prediction->state());
                }
                // Movement used the incoming angle. Keep it in the history
                // sent to the server, then aim the shot out of the exit.
                recent_commands.push_front(command);
                command.yaw = crossing.exit_yaw.value_or(command.yaw);
                if (recent_commands.size() > 8) {
                    recent_commands.pop_back();
                }
                net->send_input(
                    recent_commands, client_tick,
                    remote_render_tick > 0.0 ? static_cast<std::uint32_t>(remote_render_tick) : 0u);
                player = prediction->state();
                previous_player = prediction->previous_state();

                // --- predicted weapon tick (M57) ---------------------------
                // The same shared update_loadout the server is about to run
                // on this same command, run here first. Until M57 the online
                // branch skipped it entirely and every piece of your own
                // shot's feedback -- tracer, bang, kick, flash, the HUD's
                // ammo -- waited one round trip for the server's echo. M49d
                // had already pulled ONE field out of that tick (ads_fraction)
                // for exactly that reason; this pulls out the rest.
                //
                // Gated the way the server gates it (server_game.cpp: dead
                // players and an ended match skip the tick), so the two state
                // machines advance in lockstep. Fire and Reload are taken from
                // the COMMAND, not from the keyboard: the command is what the
                // server will read, and the offline path's edge-triggered
                // reload is a different input than the level the server sees.
                const bool secondary_held =
                    game::wants_secondary(command, arsenal.at(command.weapon_slot),
                                          player.sprinting, shot_prediction_enabled);
                // Recorded whether or not this side ticks it below. Whether
                // the SERVER ticks it is decided there, a round trip away:
                // for the commands sent between it respawning us and us
                // hearing about it, it does and we did not, and a replay
                // that skipped them put every predicted shot of the new life
                // four ticks behind the real ones (M57 measured exactly
                // that). Which recorded inputs a status already includes is
                // the status's to say, by its sequence.
                const game::WeaponInput weapon_input{
                    command.sequence,
                    command.weapon_slot,
                    shot_prediction_enabled && game::has_button(command, game::Button::Fire),
                    game::has_button(command, game::Button::Reload),
                    secondary_held,
                    player.crouching};
                if (!net->combat_frozen()) {
                    weapon_history.record(weapon_input);
                }
                const bool tick_weapon = net->self_alive() && !net->combat_frozen() &&
                                         net->match_phase() != game::MatchPhase::Ended;
                if (!tick_weapon) {
                    // Frozen, as on the server -- except the sights, which are
                    // a picture rather than a rule and must still settle.
                    loadout.ads_fraction =
                        game::advance_ads(loadout.ads_fraction, arsenal.at(loadout.slot),
                                          secondary_held, game::kTickSeconds, loadout.quickdraw);
                    continue;
                }
                const game::WeaponTickResult shot =
                    game::update_loadout(loadout, arsenal, weapon_input.weapon_slot,
                                         weapon_input.fire, weapon_input.reload, game::kTickSeconds,
                                         weapon_input.aim, weapon_input.crouching);
                after_shot(shot);
                // Two sounds online play never had: both come out of the tick
                // result, which the online client never used to run.
                if (shot.reload_started) {
                    sound("reload.wav");
                }
                if (shot.dry_fired) {
                    sound("dry.wav", 0.7f);
                }
                if (shot.fired) {
                    const auto weapon_config =
                        game::effective_weapon(loadout, arsenal, loadout.slot);
                    gunshot(loadout.slot, weapon_config.suppressed);
                    fire_viewmodel(viewmodel, weapon_config, shot.stab);
                    muzzle_flash_armed = !weapon_config.melee;
                    muzzle_flash_seed = input_sequence;
                    shot_ledger.predict({command.sequence, client_tick, loadout.slot});
                    eng::log::debug("shot: predicted seq {} on tick {} (slot {}, ammo left {})",
                                    command.sequence, client_tick, loadout.slot,
                                    loadout.weapons[loadout.slot].ammo);
                    // Knife and rocket hits need server confirmation. Neither
                    // has a bullet trail or wall sparks to predict.
                    if (!game::fires_bullets(weapon_config))
                        continue;

                    // Where the tracer goes, from a LOCAL hitscan. The world
                    // is the same geometry the server tests. Remote players
                    // are tested where this client is DRAWING them -- their
                    // interpolated pose at remote_render_tick -- which is the
                    // same tick the client reports as view_tick and the
                    // server rewinds to for lag compensation, so both sides
                    // test against approximately the same bodies.
                    //
                    // The spread is the server's own: pellet_seed hashes the
                    // sequence of this very command and our id, both of which
                    // the server uses for the authoritative shot, so the
                    // predicted pellets leave in the directions the real ones
                    // do. Where they END can still differ, because the eye,
                    // the sights and the remote bodies here are predictions.
                    //
                    // A predicted hit on a player ends the tracer at them and
                    // nothing more: no blood, no hitmarker, no hit sound.
                    // Those stay server-confirmed. A predicted hit the server
                    // then denies would teach the player that the game lies,
                    // which is worse feedback than a one-round-trip delay on
                    // the confirm.
                    const glm::vec3 eye =
                        player.position +
                        glm::vec3{0.0f, game::eye_height_for(player, movement), 0.0f};
                    const glm::vec3 aim = game::shot_direction(loadout, command.yaw, command.pitch);
                    const float spread = glm::radians(
                        game::effective_spread_degrees(weapon_config, loadout.ads_fraction));
                    const auto& capsule = controller->config();
                    // Zombies are tested where they are drawn, too.
                    const auto zombie_poses = net->match_mode() == game::MatchMode::Zombies
                                                  ? net->zombie_tracks().sample(remote_render_tick)
                                                  : std::vector<game::ZombiePose>{};
                    for (int pellet = 0; pellet < weapon_config.pellets; ++pellet) {
                        const std::uint32_t seed =
                            game::pellet_seed(command.sequence, net->my_id(), pellet);
                        const glm::vec3 dir = game::spread_direction(aim, spread, seed);
                        const auto trace = game::trace_shot(world, eye, dir, weapon_config);
                        float hit_t = trace.distance;
                        bool hit_player = false;
                        for (const auto& deployed : net->sentries()) {
                            if (deployed.owner == net->my_id() || net->same_team(deployed.owner))
                                continue;
                            if (const auto hit = game::hit_sentry(deployed, eye, dir);
                                hit && *hit < hit_t) {
                                hit_t = *hit;
                                hit_player = true;
                            }
                        }
                        for (const auto& [id, remote] : net->players()) {
                            if (id == net->my_id() || net->same_team(id) ||
                                !remote.seen_in_snapshot) {
                                continue;
                            }
                            const auto pose = remote.history.sample(remote_render_tick);
                            if (pose && (pose->flags & game::kFlagAlive) == 0) {
                                continue;
                            }
                            const glm::vec3 feet = pose ? pose->position : remote.position;
                            const bool crouched =
                                pose ? (pose->flags & game::kFlagCrouching) != 0 : remote.crouching;
                            const float height = crouched ? capsule.crouch_height : capsule.height;
                            const auto t =
                                game::ray_vertical_capsule(eye, dir, feet, capsule.radius, height);
                            if (t && *t < hit_t) {
                                hit_t = *t;
                                hit_player = true;
                            }
                        }
                        for (const auto& zombie : zombie_poses) {
                            if (zombie.state == game::ZombieState::Dying)
                                continue;
                            const auto t = game::ray_vertical_capsule(
                                eye, dir, zombie.feet, game::zombie_radius(zombie.kind),
                                game::zombie_height(zombie.kind));
                            if (t && *t < hit_t) {
                                hit_t = *t;
                                hit_player = true;
                            }
                        }
                        tracers.push_back({eye + dir * 0.4f - glm::vec3{0.0f, 0.06f, 0.0f},
                                           eye + dir * hit_t, 0.08f});
                        if (!hit_player && trace.distance < weapon_config.range) {
                            emit_impact(particles, eye + dir * hit_t, trace.normal, seed);
                        }
                    }
                }
                continue;  // offline gameplay (targets) stays offline
            }

            game::InputCommand command =
                make_command(input, settings, view_yaw, view_pitch, input_sequence++, desired_slot);
            weapon_buttons.apply(command);
            game::set_button(command, game::Button::Reload, reload_requested && !reload_consumed);
            pad.apply(command);
            touch.apply(command);
            apply_preferences(command);
            if (chat_open || blocked) {
                command.buttons = 0;
            }
            if (args.auto_fire) {
                game::set_button(command, game::Button::Fire, auto_fire_now);
            }
            if (args.aim) {
                game::set_button(command, game::Button::Aim, true);
            }
            if (args.auto_walk) {
                game::set_button(command, game::Button::Forward, true);
            }
            if (tutorial) {
                // Keep a reloadable gun equipped during the shooting lessons.
                if (tutorial->lesson < game::Lesson::Switch)
                    command.weapon_slot = desired_slot = game::kRifleSlot;
#if !defined(__EMSCRIPTEN__)
                if (args.tutorial_capture) {
                    walkthrough.drive(tutorial->lesson, player, command);
                    desired_slot = command.weapon_slot;
                    view_yaw = command.yaw;
                    view_pitch = command.pitch;
                }
#endif
            }
            const bool use = game::has_button(command, game::Button::Use);
            if (use && !practice_use) {
                if (const auto index = game::usable_door(arena_markers.traversal, world, player,
                                                         command, movement)) {
                    const auto bit = std::uint32_t{1} << *index;
                    if (!(open_doors & bit) ||
                        !game::blocks_door(arena_markers.traversal.doors[*index], player)) {
                        open_doors ^= bit;
                        doors.apply(world, open_doors);
                    }
                }
            }
            practice_use = use;
            bool target_hit = false;
            const bool was_on_ground = player.on_ground;
            const auto crossing =
                game::advance_player(player, command, game::kTickSeconds, *controller, world,
                                     movement, arena_markers.traversal, ++map_tick);
            crossed(crossing, player);
            if (crossing.exit_yaw) {
                previous_player = player;
                command.yaw = *crossing.exit_yaw;
            }
            if (!crossing.launched && was_on_ground && !player.on_ground &&
                player.velocity.y > 0.0f) {
                sound("jump.wav", 0.5f);
            }

            // Fell out of the world -> count a death and respawn.
            if (player.position.y < arena_markers.objectives.kill_height) {
                player = {};
                player.position = spawn;
                ++deaths;
                sound("death.wav", 0.8f);
            }

            // --- weapon -------------------------------------------------
            const game::WeaponTickResult shot = game::update_loadout(
                loadout, arsenal, desired_slot, game::has_button(command, game::Button::Fire),
                game::has_button(command, game::Button::Reload), game::kTickSeconds,
                game::wants_secondary(command, arsenal.at(desired_slot), player.sprinting),
                player.crouching);
            const game::WeaponConfig& weapon_config = arsenal.at(loadout.slot);
            after_shot(shot);
            reload_consumed = true;
            if (shot.reload_started) {
                sound("reload.wav");
            }
            if (shot.dry_fired) {
                sound("dry.wav", 0.7f);
            }
            if (shot.fired) {
                gunshot(loadout.slot, weapon_config.suppressed);
                fire_viewmodel(viewmodel, weapon_config, shot.stab);
                // The flash comes out of the drawn barrel, which is not
                // placed until the camera is built further down the frame.
                muzzle_flash_armed = !weapon_config.melee;
                muzzle_flash_seed = input_sequence;
                const glm::vec3 eye =
                    player.position + glm::vec3{0.0f, game::eye_height_for(player, movement), 0.0f};
                const glm::vec3 aim = game::shot_direction(loadout, command.yaw, command.pitch);
                if (weapon_config.rocket)
                    practice_rockets.push_back(
                        game::launch_rocket(0, command.sequence, game::Team::A, eye, aim));
                const float spread = glm::radians(
                    game::effective_spread_degrees(weapon_config, loadout.ads_fraction));

                // Same pellet loop the server runs, so offline practice and
                // online play behave identically.
                for (int pellet = 0; !weapon_config.rocket && pellet < weapon_config.pellets;
                     ++pellet) {
                    const auto seed = game::pellet_seed(command.sequence, 0, pellet);
                    const glm::vec3 dir = game::spread_direction(aim, spread, seed);
                    const auto trace = game::trace_shot(world, eye, dir, weapon_config);
                    Target* hit_target = nullptr;
                    float hit_t = trace.distance;
                    for (Target& target : targets) {
                        if (!target.alive()) {
                            continue;
                        }
                        const auto t = game::ray_vertical_capsule(eye, dir, target.position,
                                                                  kTargetRadius, kTargetHeight);
                        if (t && *t < hit_t) {
                            hit_t = *t;
                            hit_target = &target;
                        }
                    }
                    if (game::fires_bullets(weapon_config)) {
                        tracers.push_back({eye + dir * 0.4f - glm::vec3{0.0f, 0.06f, 0.0f},
                                           eye + dir * hit_t, 0.08f});
                        decals.shot(world, eye, eye + dir * hit_t, hit_target != nullptr);
                    }
                    if (game::damage_cover(practice_cover, arena_markers.breakables, trace,
                                           weapon_config, hit_t, shot.stab))
                        sync_cover(practice_cover.broken, false);
                    if (hit_target != nullptr) {
                        target_hit = !weapon_config.melee;
                        emit_blood(particles, eye + dir * hit_t, -dir, seed);
                    } else if (game::fires_bullets(weapon_config) &&
                               trace.distance < weapon_config.range) {
                        // Only a wall hit has a surface to spark off; a shot
                        // that reaches its max range hits nothing at all.
                        emit_impact(particles, eye + dir * hit_t, trace.normal, seed);
                    }
                    if (hit_target != nullptr) {
                        const auto zone = game::classify_hit_zone(eye + dir * hit_t, eye, dir,
                                                                  hit_target->position,
                                                                  kTargetRadius, kTargetHeight);
                        const float damage =
                            game::damage_at_distance(weapon_config, hit_t, shot.stab) *
                            game::zone_damage_multiplier(weapon_config, zone) *
                            trace.multiplier(hit_t);
                        damage_target(*hit_target, damage, zone, seed);
                    }
                }
            }

            game::step_practice_rockets(practice_rockets, world, player, targets, rocket_burst,
                                        damage_target);
            if (tutorial) {
                const bool thrown =
                    training_frag.step(*tutorial, player, command, world, rocket_burst);
                game::advance_tutorial(
                    *tutorial, {command, previous_player, player, target_hit, shot.reload_started,
                                loadout.ads_fraction, shot.switched, thrown});
                if (tutorial->lesson == game::Lesson::Complete) {
                    session_menu = true;
                    sync_cursor();
                    break;
                }
            }
            // --- targets --------------------------------------------------
            for (std::size_t t = 0; t < targets.size(); ++t) {
                Target& target = targets[t];
                if (!target.alive()) {
                    target.respawn_remaining -= game::kTickSeconds;
                    if (target.alive()) {
                        game::reset_health(target.health);
                        target.position = target.home;
                    }
                    continue;
                }
                if (target.patrol_radius > 0.0f) {
                    const float phase = static_cast<float>(sim_time) * 0.8f + target.patrol_phase;
                    target.position =
                        target.home + glm::vec3{std::sin(phase) * target.patrol_radius, 0.0f, 0.0f};
                }
            }
        }
        for (Tracer& tracer : tracers) {
            tracer.ttl -= static_cast<float>(dt);
        }
        std::erase_if(tracers, [](const Tracer& tracer) { return tracer.ttl <= 0.0f; });
        // Particles advance on the render clock, not the fixed tick: they
        // are cosmetic, so they should stay smooth rather than deterministic.
        particles.update(static_cast<float>(dt));
        if (mode != Mode::Editor && mode != Mode::Menu && !paused)
            traversal_fx.update(particles, arena_markers.traversal, static_cast<float>(dt));
        decals.update(static_cast<float>(dt));
        ragdolls.advance(static_cast<float>(dt));
        for (DamageNumber& number : damage_numbers) {
            number.ttl -= static_cast<float>(dt);
            number.world.y += static_cast<float>(dt) * 0.6f;  // float upward
        }
        std::erase_if(damage_numbers, [](const DamageNumber& n) { return n.ttl <= 0.0f; });
        if (audio) {
            audio->set_muffle(online ? net->flash_strength() : 0.0f);
        }

        if (online && !paused) {
            // Combat events -> visuals and audio.
            for (const auto& fire : net->take_fire_events()) {
                // One trigger pull produces one event, including melee hits.
                std::uint32_t ray_index = 0;
                const bool own_shot = fire.shooter == net->my_id();
                // M57: if this is the echo of a shot we predicted, its tracer,
                // sparks, bang, kick and flash are already on screen from the
                // tick of the trigger. What the echo still carries that the
                // prediction could not is the server's verdict on who was
                // HIT. It drives blood, while HitConfirm drives the marker.
                // An echo with nothing predicted (the server fired a shot we
                // did not expect) is rendered in full, as it always was.
                bool predicted = false;
                if (own_shot) {
                    const game::ShotLedger::Confirmation confirmation =
                        shot_ledger.confirm(fire.input_sequence);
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
                if (!own_shot && fire.shooter < game::kMaxPlayers) {
                    if (fire.stab)
                        remote_animations[fire.shooter].stab.start(arsenal.at(fire.slot));
                    else if (const auto found = remote_animations.find(fire.shooter);
                             found != remote_animations.end())
                        found->second.stab = {};
                }
                // Where the shooter's barrel was last frame. Resolved once per
                // event rather than per pellet: a shotgun's eight rays all
                // leave the same muzzle. A weapon with no `muzzle` node -- the
                // knife -- suppresses the flash entirely, exactly as it does
                // for the viewmodel, so this stays one rule for the arsenal
                // instead of a slot number to remember.
                const WeaponModel* shooter_weapon =
                    own_shot ? nullptr : weapon_model_for(arsenal.clamp_slot(fire.slot));
                const auto fired_weapon =
                    game::fitted_weapon(base_arsenal.at(fire.slot), fire.slot, fire.parts);
                if (!fired_weapon.melee)
                    minimap.fired(fire.shooter, fire.from,
                                  fired_weapon.suppressed ? game::kSuppressedRange : 60.0f);
                const bool shooter_flashes =
                    !fired_weapon.melee &&
                    (shooter_weapon == nullptr || shooter_weapon->muzzle.has_value());
                std::optional<glm::vec3> shooter_muzzle;
                if (shooter_weapon != nullptr && shooter_weapon->muzzle) {
                    if (const auto hand = remote_hand_transforms.find(fire.shooter);
                        hand != remote_hand_transforms.end()) {
                        shooter_muzzle = glm::vec3(
                            hand->second * glm::vec4{attachments.muzzle(fire.slot, fire.parts,
                                                                        *shooter_weapon->muzzle),
                                                     1.0f});
                    }
                }
                const bool bullets = game::fires_bullets(fired_weapon);
                for (const game::FireRay& ray : fire.rays) {
                    // Long-lived marks wait for the server's endpoint, even
                    // when we already predicted the tracer and sparks.
                    // A launch ray only carries velocity.
                    if (bullets) {
                        decals.shot(world, fire.from, ray.to, ray.hit_player != game::kNoPlayer);
                        if (!predicted) {
                            tracers.push_back(
                                {fire.from + glm::vec3{0.0f, -0.06f, 0.0f}, ray.to, 0.08f});
                        }
                    }

                    const glm::vec3 direction = ray.to - fire.from;
                    const float length = glm::length(direction);
                    if (length > 1e-4f) {
                        const glm::vec3 unit = direction / length;
                        const std::uint32_t seed =
                            game::hash_combine(fire.shooter * 2654435761u + ray_index,
                                               static_cast<std::uint32_t>(client_tick));
                        if (ray.hit_player != game::kNoPlayer) {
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
                            emit_muzzle_flash(particles,
                                              shooter_muzzle.value_or(fire.from + unit * 0.3f),
                                              unit, seed);
                        }
                    }
                    ++ray_index;
                }
                if (own_shot && predicted) {
                    // Already heard, kicked and flashed on the tick of the
                    // trigger; nothing to add.
                } else if (own_shot) {
                    // Your own rifle is in your hands, not out in the arena.
                    // Being at zero distance would not save it either:
                    // fire.from is the SERVER's copy of your eye, which
                    // prediction leaves tens of centimetres from your camera,
                    // and panning works off the normalized direction -- so a
                    // 20 cm error pans as hard as a 20 m one, and your own
                    // gun would wander between your ears as you moved.
                    gunshot(fire.slot, fired_weapon.suppressed);
                    // Kick and flash the gun you are actually holding. Only
                    // reached for a shot the client did NOT predict, so it
                    // lands a round trip late; a predicted one did all of
                    // this on the tick of the trigger (M57).
                    fire_viewmodel(viewmodel, fired_weapon, fire.stab);
                    muzzle_flash_armed = !fired_weapon.melee;
                    muzzle_flash_seed =
                        game::hash_combine(fire.shooter, static_cast<std::uint32_t>(client_tick));
                } else {
                    // The one that matters. Distance used to be faked here
                    // with a hand-rolled volume ramp, which told you a shot
                    // was far away but never which way to turn; the muzzle
                    // position now drives real panning and attenuation.
                    gunshot(fire.slot, fired_weapon.suppressed, &fire.from);
                }
            }
            for (const auto& hit : net->take_hit_confirms()) {
                hit_feedback.confirm(hit.kind);
            }
            for (auto& line : net->take_chat_lines()) {
                const bool mine = !observing() && line.sender == net->my_id();
                chat_log.push_back({std::move(line.name), std::move(line.text), sim_time, mine,
                                    !observing() && line.sender == game::kNoPlayer});
                // Bounded: a long match should not accumulate an unbounded
                // history of strings nobody can scroll back to anyway.
                while (chat_log.size() > kChatLogLines) {
                    chat_log.pop_front();
                }
            }
            damage_cues.advance(static_cast<float>(dt));
            for (const auto& damage : net->take_damage_events()) {
                if (!observing() && damage.victim == net->my_id() && net->self_alive()) {
                    const auto from = net->players().find(damage.attacker);
                    std::optional<glm::vec3> offset;
                    if (damage.attacker != damage.victim && from != net->players().end() &&
                        from->second.seen_in_snapshot)
                        offset = from->second.position - player.position;
                    damage_cues.hit(offset);
                }
                // Remembered so the kill feed can call a killing blow a
                // headshot: PlayerDied carries who, not where, and the damage
                // that caused it always arrives first on the same reliable
                // channel.
                if (damage.victim < game::kMaxPlayers) {
                    last_damage_zone[damage.victim] = damage.zone;
                }
                if (!observing() && damage.attacker == net->my_id() &&
                    damage.victim != net->my_id()) {
                    const auto victim = net->players().find(damage.victim);
                    if (victim != net->players().end() && victim->second.seen_in_snapshot) {
                        damage_numbers.push_back(
                            {victim->second.position + glm::vec3{0.0f, 1.4f, 0.0f}, damage.amount,
                             1.1f});
                    }
                }
            }
            for (const auto& [death, killer, victim, killer_emblem, victim_emblem] :
                 net->take_death_events()) {
                ragdolls.died(death.victim);
                const bool headshot = death.victim < game::kMaxPlayers &&
                                      last_damage_zone[death.victim] == game::HitZone::Head;
                if (headshot && !observing() && death.killer == net->my_id() &&
                    death.victim != net->my_id() && death.source == game::KillSource::Weapon)
                    hit_feedback.headshot();
                kill_feed.push_back(
                    {death.killer,
                     death.victim,
                     death.source == game::KillSource::Zombie ? std::string("Zombie") : killer,
                     victim,
                     5.0f,
                     headshot,
                     {},
                     death.source,
                     killer_emblem,
                     victim_emblem});
                if (death.victim == net->my_id()) {
                    sound("death.wav", 0.9f);
                }
            }
            for (const auto& event : net->take_objective_events()) {
                match_audio.objective(event);
                kill_feed.push_back(
                    {game::kNoPlayer,
                     game::kNoPlayer,
                     {},
                     {},
                     5.0f,
                     false,
                     game::objective_event_text(event, net->player_name(event.player))});
            }
            for (const auto& spray : net->take_sprays())
                decals.spray(spray.spray, spray.position, spray.normal);
            ping_markers.advance(dt);
            const auto pings = net->take_pings();
            if (!pings.empty())
                sound("hit.wav", 0.65f, 0.55f);
            for (const auto& ping : pings) {
                ping_markers.add(ping);
                kill_feed.push_back({game::kNoPlayer,
                                     game::kNoPlayer,
                                     {},
                                     {},
                                     5.0f,
                                     false,
                                     std::format("{}: {}", net->player_name(ping.player),
                                                 game::ping_label(ping.callout, ping.kind))});
            }
            while (kill_feed.size() > 5)
                kill_feed.pop_front();
            for (KillFeedEntry& entry : kill_feed) {
                entry.ttl -= static_cast<float>(dt);
            }
            std::erase_if(kill_feed, [](const KillFeedEntry& e) { return e.ttl <= 0.0f; });

            // Reconciliation: rewind to the authoritative state and replay
            // unacked inputs.
            if (const auto ack = net->take_self_ack()) {
                const auto result = prediction->reconcile(ack->state, ack->last_processed_input,
                                                          ack->yaw, ack->server_tick);
                if (args.auto_door) {
                    eng::log::info("door: tick={} ack={} open={} pred_err={:.4f}m server_z={:.3f}m",
                                   ack->server_tick, ack->last_processed_input, net->open_doors(),
                                   result.error_meters, ack->state.position.z);
                }
                if (result.exit_yaw)
                    crossed({false, result.exit_yaw}, prediction->state());
                if (args.auto_fire && arsenal.at(loadout.slot).rocket && player.on_ground &&
                    ack->state.velocity.y > 0.0f) {
                    eng::log::debug(
                        "rocket: launch correction on tick {} (server tick {}, "
                        "velocity {:.2f} m/s, rise {:.2f} m over {} inputs)",
                        client_tick, ack->server_tick, ack->state.velocity.y,
                        prediction->state().position.y - player.position.y, result.replayed);
                }
                last_reconcile_error = result.error_meters;
                prediction_error_history[prediction_error_cursor] = result.error_meters;
                prediction_error_cursor =
                    (prediction_error_cursor + 1) % prediction_error_history.size();
                player = prediction->state();
                previous_player = prediction->previous_state();
                if (args.auto_walk && args.auto_fire && !arena_markers.breakables.empty()) {
                    eng::log::debug(
                        "cover: tick={} ack={} broken={} pred_err={:.4f}m "
                        "predicted_z={:.3f}m server_z={:.3f}m",
                        ack->server_tick, ack->last_processed_input, net->broken().value_or(0),
                        result.error_meters, player.position.z, ack->state.position.z);
                }
                if (net->server_tick() % 300 < game::kSnapshotDivisor) {
                    eng::log::debug(
                        "net: rtt={}ms pred_err={:.4f}m pending={} interp_buffer_tick={:.1f}",
                        net->rtt_ms(), result.error_meters, prediction->pending().size(),
                        remote_render_tick);
                }
            }
            prediction->update_smoothing(static_cast<float>(dt));
            sync_scenery(net->self_alive() ? prediction->open_doors() : net->open_doors(),
                         net->self_alive() ? prediction->predicted_tick() : net->server_tick(),
                         false);

            // Remote render time trails the newest snapshot; advance at tick
            // rate and gently slew toward the target to absorb jitter.
            const double target_tick =
                static_cast<double>(net->server_tick()) - game::kInterpolationDelayTicks;
            if (net->paused()) {
                remote_render_tick = net->server_tick();
            } else if (remote_render_tick < 0.0) {
                remote_render_tick = target_tick;
            } else {
                remote_render_tick += dt * game::kTickRate;
                remote_render_tick += (target_tick - remote_render_tick) * std::min(1.0, dt * 4.0);
            }
        }

        if (online && !paused && !observing()) {
            const bool was_playing = highlight.active();
            highlight.advance(
                *net, static_cast<float>(dt),
                !blocked && !chat_open &&
                    (settings.pressed(input, game::Action::Jump) ||
                     (touch_enabled && std::any_of(input.fingers().begin(), input.fingers().end(),
                                                   [](const auto& finger) {
                                                       return finger.phase ==
                                                              eng::FingerPhase::Down;
                                                   })) ||
                     settings.pressed(input, game::PadAction::Jump)));
            if (was_playing != highlight.active()) {
                viewmodel = {};
                tracers.clear();
                particles.clear();
                decals.clear();
                ragdolls.clear();
                replay_animations.clear();
                muzzle_flash_armed = false;
                chat_open = false;
                chat_focus_pending = false;
            }
        }
        const bool showing_highlight = highlight.active();

        // Your own boots. On the render clock and outside the tick loop above
        // on purpose: this reads the simulation and never writes to it, so
        // prediction and the replay stay bit-exact whatever the frame rate.
        // Head-relative and quiet -- they are confirmation that you are
        // moving, not information about where anyone is, and at full weight
        // they would mask the steps that ARE information.
        if (!showing_highlight && !fly_mode &&
            (mode == Mode::Offline || (online && net->self_alive()))) {
            const game::FootstepEvent footfall = game::update_footsteps(
                self_footsteps, player.position, player.velocity, player.on_ground,
                player.crouching, game::kFootsteps, movement);
            if (footfall.stepped || footfall.landed) {
                const auto clip =
                    game::footfall_clip(game::surface_underfoot(world, player.position), footfall);
                sound(clip.file, clip.gain * kSelfStepVolume, clip.pitch);
            }
        }

        // Drives both the camera below and whether the local player's body is
        // drawn: the two have to agree, because the body is only safe to draw
        // when the view is somewhere other than inside its head.
        const bool kill_cam_active = online && !showing_highlight && !net->uses_team_camera() &&
                                     !net->self_alive() && !net->kill_cam().empty();

        if (const auto cue = hit_feedback.update(static_cast<float>(dt))) {
            sound(cue->file, 0.8f, cue->pitch);
        }
        eng::Camera camera;
        if (showing_highlight) {
            camera = highlight.camera();
        } else if (mode == Mode::Editor) {
            camera = editor.update(input, static_cast<float>(dt), window->aspect());
        } else if (mode == Mode::Menu) {
            // Slow orbit around the arena behind the menu.
            const float angle = static_cast<float>(clock.elapsed()) * 0.15f;
            camera.position = {std::sin(angle) * 24.0f, 12.0f, std::cos(angle) * 24.0f};
            const glm::vec3 to_center = glm::normalize(-camera.position);
            camera.yaw = std::atan2(to_center.x, -to_center.z);
            camera.pitch = std::asin(to_center.y);
        } else if (playback && playback->camera(theater, world, camera)) {
            // The viewed actor supplies its live stance and recoil.
        } else if (fly_mode || mode == Mode::Replay) {
            // A replay has no local player, so the free camera is the default
            // rather than a debug toggle.
            if (!blocked && !chat_open && window->relative_mouse()) {
                fly.update(input, static_cast<float>(dt), true);
            }
            camera = fly.camera;
        } else if (kill_cam_active) {
            // Killcam: the seconds before this death, from the killer's eyes.
            // Driven off wall-clock rather than the simulation tick, because
            // the local player is not being simulated while dead.
            const std::vector<game::ViewSample>& trail = net->kill_cam();
            kill_cam_elapsed += static_cast<float>(dt);
            const float span = static_cast<float>(trail.size() - 1) / kKillCamPlaybackHz;
            // Holds on the final sample instead of looping. A killcam that
            // restarts reads as a bug, and the last frame -- the moment of
            // the shot -- is the one worth sitting on.
            const float t = std::min(kill_cam_elapsed, std::max(span, 0.0f));
            const float exact = t * kKillCamPlaybackHz;
            const std::size_t index = std::min(static_cast<std::size_t>(exact), trail.size() - 1);
            const std::size_t next = std::min(index + 1, trail.size() - 1);
            const float alpha = exact - static_cast<float>(index);

            const game::ViewSample& a = trail[index];
            const game::ViewSample& b = trail[next];
            camera.position = glm::mix(a.position, b.position, alpha) +
                              glm::vec3{0.0f, movement.eye_height, 0.0f};
            // Shortest-way interpolation: a killer who crossed the +/-pi
            // wrap between two samples would otherwise spin the long way
            // round, which looks like the camera glitching.
            camera.yaw = a.yaw + shortest_yaw_delta(a.yaw, b.yaw) * alpha;
            camera.pitch = glm::mix(a.pitch, b.pitch, alpha);
        } else {
            const float alpha = static_cast<float>(step.alpha());
            // Ease the eye between stances so crouching doesn't snap the view.
            const float target_eye = game::eye_height_for(player, movement);
            smoothed_eye_height +=
                (target_eye - smoothed_eye_height) * std::min(1.0f, static_cast<float>(dt) * 14.0f);
            glm::vec3 eye_pos = glm::mix(previous_player.position, player.position, alpha) +
                                glm::vec3{0.0f, smoothed_eye_height, 0.0f};
            if (online) {
                eye_pos += prediction->smoothing_offset();
            }
            camera.position = eye_pos;
            // Keep the command angles raw. Recoil is applied once by the
            // shared shot tick and rendered here as a recoverable offset.
            camera.yaw = view_yaw + loadout.recoil.yaw;
            camera.pitch =
                std::clamp(view_pitch + loadout.recoil.pitch, -eng::Camera::kMaxPitchRadians,
                           eng::Camera::kMaxPitchRadians);
        }
        std::uint8_t watching = game::kNoPlayer;
        if (observing()) {
            camera.position = spawn + glm::vec3{0.0f, movement.eye_height, 0.0f};
            const bool free_before = spectator.free();
            watching = spectator.update(net->players(), remote_render_tick, world, input, dt,
                                        !blocked && !chat_open, mouse_ready, camera, movement);
            if (free_before != spectator.free() || (!spectator.free() && mouse_ready))
                sync_cursor();
        } else if (online && !showing_highlight) {
            watching = game::spectate_teammate(*net, remote_render_tick, camera, movement);
        }
        if (studying && !args.horde_benchmark)
            study.cold_store(camera);
        camera.aspect = window->aspect();
        // Sights narrow the FOV. Driven by the SAME ads_fraction the server
        // uses for the cone, so the zoom and the accuracy it implies arrive
        // together rather than the picture leading the bullets.
        // The loadout is predicted online since M57, so its slot is the gun
        // in your hands on this very tick -- the HUD, the viewmodel and the
        // sights all read the same copy. (Before M57 the online slot had to
        // come from the server, because the local one was never advanced.)
        const bool replay_eye = playback && playback->first_person(theater);
        const auto& equipped = replay_eye ? playback->subject().loadout : loadout;
        const float view_ads = showing_highlight ? 0.0f : equipped.ads_fraction;
        const std::uint8_t viewmodel_slot = showing_highlight
                                                ? arsenal.clamp_slot(highlight.hero().slot)
                                                : arsenal.clamp_slot(equipped.slot);
        // Replay files contain inputs only. Live highlights still have the room's roster.
        const auto skin_for = [&](std::uint8_t id) -> std::uint8_t {
            return online ? net->cosmetics(id).skin : std::uint8_t{0};
        };
        const auto viewmodel_skin = skin_for(showing_highlight ? highlight.hero_id()
                                             : online          ? net->my_id()
                                                               : game::kNoPlayer);
        const auto view_parts =
            showing_highlight
                ? game::Attachments{}
                : game::attachments_for(
                      replay_eye ? playback->subject().active_class : active_class, viewmodel_slot);
        auto viewmodel_config = game::effective_weapon(
            equipped, replay_eye ? playback->replay.arsenal : arsenal, viewmodel_slot);
        if (replay_eye)
            viewmodel_config = game::fitted_weapon(viewmodel_config, viewmodel_slot, view_parts);
        if (mode != Mode::Editor)
            camera.fov_y_degrees =
                settings.fov_degrees * game::ads_lerp(viewmodel_config.ads_fov_scale, view_ads);

        // The ears ride the camera rather than the player, so what you hear
        // always agrees with what you see -- in the killcam and the replay
        // chase cam the view is nowhere near the local player, and hearing
        // the fight from your own corpse would be worse than hearing nothing.
        // Positioned sounds queued earlier start on update after this pose.
        if (audio) {
            audio->set_listener(camera.position, camera.forward(), glm::vec3{0.0f, 1.0f, 0.0f});
        }

        const auto play_horde = [&](std::vector<game::ZombieSound> events, std::uint16_t round,
                                    bool cleared, const game::ZombieEconomy& economy) {
            if (const auto* stinger = zombie_ambience.update(
                    round, cleared, economy, arena_markers.windows, events, arena_markers.traps))
                sound(stinger, 0.42f);
            game::nearest_zombie_sounds(events, camera.position);
            for (const auto& event : events)
                sound_at(event.file, event.position, event.volume, event.pitch,
                         eng::SoundKind::Zombie, event.range);
        };
        if (online && net->match_mode() == game::MatchMode::Zombies) {
            if (!paused && !net->paused())
                play_horde(net->zombie_tracks().take_sounds(), net->survival().wave,
                           net->survival().break_ticks != 0, net->economy());
        } else if (playback && playback->replay.mode == game::MatchMode::Zombies) {
            if (!paused) {
                const auto& recorded = playback->cursor.game();
                play_horde(replay_zombie_audio.sample(recorded.zombies(), recorded.current_tick()),
                           recorded.zombie_round(), recorded.zombies_left() == 0,
                           recorded.economy());
            }
        } else {
            zombie_ambience = {};
        }

        if (online && !observing() && net->state() == game::NetClient::State::InGame) {
            // A pre-voice profile may already bind V to a different action.
            const bool allow_mic = !local.active() && !blocked && !chat_open &&
                                   !showing_highlight &&
                                   net->match_phase() != game::MatchPhase::Ended &&
                                   !settings.conflict(game::Action::PushToTalk);
            net->voice().update(*net, audio ? &*audio : nullptr, camera.position,
                                allow_mic && settings.pressed(input, game::Action::PushToTalk),
                                allow_mic && settings.held(input, game::Action::PushToTalk),
                                settings.voice_volume);
        }

        // --- viewmodel ----------------------------------------------------
        // Only where the camera is genuinely the player's eye. The menu orbit,
        // the fly camera, the replay chase cam and the killcam are all looking
        // through someone else's head (or nobody's), and a gun pinned to the
        // corner of those frames would belong to no one.
        if (playback && !paused) {
            for (const auto& fire : playback->shots) {
                if (fire.slot >= arsenal.size())
                    continue;
                const auto gun = game::fitted_weapon(playback->replay.arsenal.at(fire.slot),
                                                     fire.slot, fire.parts);
                if (game::fires_bullets(gun))
                    for (const auto& ray : fire.rays) {
                        decals.shot(world, fire.from, ray.to, ray.hit_player != game::kNoPlayer);
                        tracers.push_back({fire.from + glm::vec3{0, -0.06f, 0}, ray.to, 0.08f});
                    }
                if (fire.stab && !(replay_eye && fire.shooter == playback->follow))
                    replay_animations[fire.shooter].stab.start(gun);
                if (replay_eye && fire.shooter == playback->follow) {
                    fire_viewmodel(viewmodel, gun, fire.stab);
                    muzzle_flash_armed = !gun.melee;
                    gunshot(fire.slot, gun.suppressed);
                } else
                    gunshot(fire.slot, gun.suppressed, &fire.from);
            }
            for (const auto& impact : playback->rockets)
                rocket_burst(impact.position,
                             game::hash_combine(impact.shooter, impact.input_sequence));
            for (const auto& blast : playback->blasts) {
                if (blast.kind == game::GrenadeKind::Frag)
                    rocket_burst(blast.position, blast.id);
                else
                    sound_at("explosion.wav", blast.position, 0.6f);
            }
        }
        for (const auto& event : highlight.events()) {
            if (event.victim != game::kNoPlayer)
                continue;
            if (game::fires_bullets(arsenal.at(event.slot)))
                tracers.push_back({event.from + glm::vec3{0.0f, -0.06f, 0.0f}, event.to, 0.08f});
            if (event.stab && event.actor != highlight.hero_id())
                replay_animations[event.actor].stab.start(arsenal.at(event.slot));
            if (event.actor == highlight.hero_id()) {
                fire_viewmodel(viewmodel, arsenal.at(event.slot), event.stab);
                muzzle_flash_armed = !arsenal.at(event.slot).melee;
                muzzle_flash_seed = game::hash_combine(event.actor, event.tick);
                sound(fire_sound_for(event.slot), 0.9f);
            } else {
                sound_at(fire_sound_for(event.slot), event.from, 0.9f, 1.0f,
                         eng::SoundKind::Gunfire);
            }
        }
        // Looking through a scope means not looking at the weapon. The cut is
        // hidden by the zoom happening at the same time, and it only applies
        // to true scopes -- iron sights keep the model, because at a 0.75 FOV
        // scale it is still most of what tells you what you are holding.
        const bool scoped_away =
            viewmodel_config.ads_fov_scale <= 0.5f && view_ads > kScopeHidesModelAbove;
        const bool viewmodel_visible =
            showing_highlight || (replay_eye && !scoped_away) ||
            (!fly_mode && !scoped_away && (mode == Mode::Offline || (online && net->self_alive())));
        const WeaponModel* held = weapon_model_for(arsenal.clamp_slot(viewmodel_slot));
        glm::mat4 viewmodel_model{1.0f};
        if (viewmodel_visible) {
            const auto& view_actor = showing_highlight ? highlight.hero().state
                                     : replay_eye      ? playback->subject().state
                                                       : player;
            const bool reloading =
                !showing_highlight && equipped.weapons[equipped.slot].reloading();
            update_viewmodel(viewmodel, viewmodel_config, viewmodel_slot, reloading,
                             !showing_highlight && equipped.quickdraw, view_actor.position,
                             view_actor.velocity, view_actor.on_ground, movement.max_speed,
                             camera.yaw, camera.pitch, static_cast<float>(dt));
            viewmodel_model = viewmodel_transform(
                viewmodel, camera, held != nullptr ? held->reach : 0.0f, viewmodel_config.melee,
                view_ads,
                held != nullptr ? attachments.sight(viewmodel_slot, view_parts, held->sight)
                                : std::optional<glm::vec3>{});
        } else {
            // Hidden means dead, in the menu, or watching someone else. Forget
            // everything, so coming back raises the weapon rather than
            // resuming a clip from before the death, and so the first frame
            // back does not read a respawn across the arena as a stride.
            viewmodel = ViewmodelState{};
        }
        // The flash owed by this frame's shots, now that the barrel has a
        // place to be. Emit direction is the weapon's own -Z, so the flash leaves
        // along the barrel rather than along the aim it just kicked off.
        // Blasts owed by this frame. Taken from the net client rather than
        // driven off the grenade list emptying, because a grenade that goes
        // off is REMOVED from that list by the same message -- watching the
        // list would fire the effect for one that merely left the frame.
        if (online) {
            for (const auto& blast : net->take_rocket_blasts()) {
                if (!showing_highlight)
                    rocket_burst(blast.position,
                                 game::hash_combine(blast.shooter, blast.input_sequence));
            }
            for (const game::GrenadeExplodedMsg& blast : net->take_grenade_blasts()) {
                if (showing_highlight)
                    continue;
                if (blast.kind == game::GrenadeKind::Frag) {
                    decals.blast(world, blast.position);
                    emit_grenade_blast(particles, blast.position, blast.id);
                    sound_at("explosion.wav", blast.position, 1.0f);
                } else if (blast.kind == game::GrenadeKind::Flash) {
                    sound_at("explosion.wav", blast.position, 0.8f, 1.6f);
                } else if (net->server_tick() <= blast.tick + game::kSnapshotDivisor) {
                    // Late joiners receive old clouds without replaying their bursts.
                    sound_at("explosion.wav", blast.position, 0.35f, 0.7f);
                }
            }
        }

        if (muzzle_flash_armed) {
            if (viewmodel_visible && held != nullptr && held->muzzle) {
                emit_muzzle_flash(particles,
                                  glm::vec3(viewmodel_model *
                                            glm::vec4{attachments.muzzle(viewmodel_slot, view_parts,
                                                                         *held->muzzle),
                                                      1.0f}),
                                  -glm::vec3(viewmodel_model[2]), muzzle_flash_seed);
            }
            muzzle_flash_armed = false;
        }

        // --- render -----------------------------------------------------
        // Collect dynamic actors once for both passes. Static chunks have
        // independent camera and light frusta.
        draw_items.clear();
        joint_pool.clear();
        if (mode == Mode::Editor) {
            for (const auto& box : editor.map().boxes)
                draw_items.push_back({game::box_transform(box), DrawKind::Cube, -1,
                                      game::box_swatch(box.material), -1, 0});
        }

        if (mode != Mode::Editor) {
            for (const auto& part :
                 scenery.update(arena_markers.traversal, open_doors, map_tick,
                                static_cast<float>(dt), mode == Mode::MapPreview))
                draw_items.push_back({part.model, DrawKind::Cube, -1, part.tint});
            for (const auto& item : cover.opaque(static_cast<float>(dt))) {
                const auto kind = item.mesh == game::BreakEffects::Mesh::Crate ? DrawKind::Crate
                                  : item.mesh == game::BreakEffects::Mesh::Fragment
                                      ? DrawKind::Fragment
                                      : DrawKind::Cube;
                draw_items.push_back({item.model, kind, -1, item.tint});
            }
        }

        // Offline: an animated mannequin, so there is something skinned to
        // look at without a server. It walks the whole state table above, so
        // the blends, the cycle rate and every one-shot are visible from the
        // practice range.
        if (mode == Mode::Offline && !tutorial) {
            const float cycle =
                kMannequinPhaseSeconds * static_cast<float>(kMannequinPhases.size());
            const float phase =
                std::fmod(studying ? study.seconds() : static_cast<float>(clock.elapsed()), cycle);
            const MannequinPhase& demo =
                kMannequinPhases[static_cast<std::size_t>(phase / kMannequinPhaseSeconds)];
            update_character_animation(dummy_animation,
                                       CharacterMotion{dummy_position, demo.velocity, 0.0f,
                                                       demo.on_ground, demo.crouching, demo.alive},
                                       movement.max_speed, static_cast<float>(dt));
            dummy_animation.stab = viewmodel.stab;
            glm::mat4 hand{1.0f};
            const int offset = append_character_pose(dummy_animation, joint_pool, hand);
            // Offline has no player ids, so the mannequin borrows slot 0's
            // colour: the practice range should look like the game, and there
            // is nobody else here for it to be confused with.
            const glm::mat4 dummy_model = glm::translate(glm::mat4{1.0f}, dummy_position);
            draw_items.push_back({dummy_model, DrawKind::Character, -1, game::player_color(0),
                                  offset, static_cast<int>(character_skeleton->joint_count())});
            // ...but it carries the weapon YOU are carrying, not slot 0's.
            // Offline is where a weapon is looked at rather than fought with,
            // and the mannequin is the only third-person figure in it, so
            // --weapon showing both ends of the same gun is the whole point.
            draw_items.push_back({dummy_model * hand, DrawKind::Weapon,
                                  static_cast<int>(arsenal.clamp_slot(loadout.slot)),
                                  glm::vec3{1.0f}, -1, 0, 0, false,
                                  game::attachments_for(active_class, loadout.slot)});
        }

        if (mode == Mode::MapPreview && args.screenshot_players) {
            for (const auto& pose : game::preview_players(camera, *args.screenshot_players)) {
                CharacterAnimation animation;
                update_character_animation(animation, pose.motion, movement.max_speed, 0.24f);
                const auto model = glm::rotate(glm::translate(glm::mat4{1}, pose.motion.position),
                                               -pose.motion.yaw, glm::vec3{0, 1, 0});
                glm::mat4 hand{1};
                const int offset = append_character_pose(animation, joint_pool, hand);
                draw_items.push_back({model, DrawKind::Character, -1,
                                      game::ui::team_tint(pose.team), offset,
                                      static_cast<int>(character_skeleton->joint_count())});
                draw_items.push_back(
                    {model * hand, DrawKind::Weapon,
                     static_cast<int>(arsenal.clamp_slot(args.weapon.value_or(0))), glm::vec3{1.0f},
                     -1, 0, 0, false,
                     game::attachments_for(active_class, args.weapon.value_or(0))});
            }
        }

        // Re-simulated replays and sampled highlights share the same rig.
        if (mode == Mode::Replay || showing_highlight) {
            auto draw_recorded = [&](std::uint8_t id, const game::PlayerState& pose, float yaw,
                                     float pitch, bool alive, std::uint8_t slot,
                                     const glm::vec3& color) {
                CharacterAnimation& animation = replay_animations[id];
                if (slot != game::kKnifeSlot)
                    animation.stab = {};
                update_character_animation(
                    animation,
                    CharacterMotion{pose.position, pose.velocity, yaw, pose.on_ground,
                                    pose.crouching, alive, pose.tech.slide_ticks > 0,
                                    pose.tech.mantle_ticks > 0, pitch, pose.sprinting},
                    movement.max_speed, static_cast<float>(dt));
                glm::mat4 model = glm::translate(
                    glm::mat4{1.0f}, animation.dead ? animation.death_position : pose.position);
                model = glm::rotate(model, -(animation.dead ? animation.death_yaw : yaw),
                                    glm::vec3{0.0f, 1.0f, 0.0f});
                glm::mat4 hand{1.0f};
                const int offset = append_character_pose(animation, joint_pool, hand);
                draw_items.push_back({model, DrawKind::Character, -1, color, offset,
                                      static_cast<int>(character_skeleton->joint_count())});
                draw_items.push_back(
                    {model * hand, DrawKind::Weapon, static_cast<int>(arsenal.clamp_slot(slot)),
                     glm::vec3{1.0f}, -1, 0, skin_for(id),
                     playback && !showing_highlight &&
                         game::owns_weapon(playback->actors[id].loadout.upgrades, slot),
                     playback && !showing_highlight
                         ? game::attachments_for(playback->actors[id].active_class, slot)
                         : game::Attachments{}});
            };
            for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
                if (showing_highlight) {
                    const auto& actor = highlight.actor(id);
                    // Players can share a spawn. Never draw the inside of
                    // another head over the recorded first-person camera.
                    if (actor.present && id != highlight.hero_id() &&
                        glm::distance(actor.state.position, highlight.hero().state.position) > 0.4f)
                        draw_recorded(id, actor.state, actor.yaw, actor.pitch, actor.alive,
                                      actor.slot, actor.color);
                } else {
                    const auto& actor = playback->actors[id];
                    if (actor.active && !(replay_eye && id == playback->follow))
                        draw_recorded(id, actor.state, actor.yaw, actor.pitch, actor.alive,
                                      actor.loadout.slot, game::player_color(id));
                }
            }
        }

        // Live deaths start when the interpolated pose turns dead. By then
        // the reliable damage sequence identifies what struck the player.
        const auto append_online_pose = [&](const game::NetPlayer& actor, std::uint8_t id,
                                            const CharacterAnimation& animation,
                                            const glm::mat4& model, glm::mat4& hand) {
            if (animation.dead && actor.death_impact) {
                const auto start = joint_pool.size();
                if (ragdolls.needs_pose(id)) {
                    auto last = animation;
                    last.dead = false;
                    append_character_pose(last, joint_pool, hand);
                } else {
                    joint_pool.resize(start + character_skeleton->joint_count());
                }
                auto matrices = std::span{joint_pool}.subspan(start);
                if (ragdolls.skin(id, *actor.death_impact, model, animation.last_velocity,
                                  matrices)) {
                    hand = append_character_pose.hand(matrices);
                    return static_cast<int>(start);
                }
                joint_pool.resize(start);
            }
            return append_character_pose(animation, joint_pool, hand);
        };

        // The local player's own body. Kept up to date whenever online so the
        // death latches the position and facing it had at the moment the flag
        // cleared, but only drawn from someone else's perspective.
        if (online && !showing_highlight) {
            update_character_animation(
                self_animation,
                CharacterMotion{player.position, player.velocity, view_yaw, player.on_ground,
                                player.crouching, net->self_alive(), player.tech.slide_ticks > 0,
                                player.tech.mantle_ticks > 0, view_pitch, player.sprinting},
                movement.max_speed, static_cast<float>(dt));
            const auto self = net->players().find(net->my_id());
            if (!observing() && self_animation.dead && ragdolls.visible(net->my_id()) &&
                self != net->players().end() && (kill_cam_active || watching != game::kNoPlayer)) {
                glm::mat4 model = glm::translate(glm::mat4{1.0f}, self_animation.death_position);
                model = glm::rotate(model, -self_animation.death_yaw, glm::vec3{0.0f, 1.0f, 0.0f});
                glm::mat4 hand{1.0f};
                const int offset =
                    append_online_pose(self->second, net->my_id(), self_animation, model, hand);
                draw_items.push_back({model, DrawKind::Character, -1, body_color(net->my_id()),
                                      offset, static_cast<int>(character_skeleton->joint_count())});
                // Keep the weapon attached as the arm moves.
                draw_items.push_back({model * hand, DrawKind::Weapon,
                                      static_cast<int>(loadout.slot), glm::vec3{1.0f}, -1, 0,
                                      skin_for(net->my_id()),
                                      game::owns_weapon(loadout.upgrades, loadout.slot),
                                      game::attachments_for(active_class, loadout.slot)});
            }
        }

        // Remote players (online): interpolated ~100 ms in the past.
        if (online && !showing_highlight) {
            for (const auto& [id, remote] : net->players()) {
                if (id == net->my_id() || id == watching || !remote.seen_in_snapshot) {
                    continue;
                }
                const auto pose = remote.history.sample(remote_render_tick);
                if (!pose) {
                    continue;
                }
                if (const auto* effect =
                        traversal_fx.observe(particles, arena_markers.traversal, id, *pose))
                    sound_at(effect, pose->position);
                // Estimate velocity from two
                // interpolated samples. That is only used to pick a clip and
                // a playback rate; nothing depends on it being exact.
                const auto earlier = remote.history.sample(remote_render_tick - 4.0);
                glm::vec3 velocity{0.0f};
                if (earlier && earlier->teleport_cooldown >= pose->teleport_cooldown) {
                    velocity = (pose->position - earlier->position) / (4.0f * game::kTickSeconds);
                }
                CharacterAnimation& animation = remote_animations[id];
                update_character_animation(
                    animation,
                    CharacterMotion{pose->position, velocity, pose->yaw,
                                    (pose->flags & game::kFlagOnGround) != 0,
                                    (pose->flags & game::kFlagCrouching) != 0,
                                    (pose->flags & game::kFlagAlive) != 0, pose->sliding,
                                    pose->mantling, pose->pitch,
                                    (pose->flags & game::kFlagSprinting) != 0},
                    movement.max_speed, static_cast<float>(dt));

                // Someone else's boots, at their feet. This is the entire
                // point of the feature: hearing WHERE an enemy is, from the
                // same interpolated position they are drawn at, so what you
                // hear and what you see cannot disagree. on_ground and
                // crouching ride in the snapshot flags, so a player who
                // crouches really is quieter to everyone else, with no
                // protocol field of its own.
                const game::FootstepEvent footfall = game::update_footsteps(
                    remote_footsteps[id], pose->position, velocity,
                    (pose->flags & game::kFlagOnGround) != 0,
                    (pose->flags & game::kFlagCrouching) != 0, game::kFootsteps, movement);
                if (footfall.stepped || footfall.landed) {
                    const auto& listener =
                        net->self_alive() && !fly_mode ? player.position : camera.position;
                    const float range = game::footfall_range(
                        footfall, velocity, (pose->flags & game::kFlagCrouching) != 0,
                        remote.light_step, movement);
                    if (range > 0.0f && glm::distance(listener, pose->position) <= range) {
                        const auto clip = game::footfall_clip(
                            game::surface_underfoot(world, pose->position), footfall);
                        sound_at(clip.file, pose->position, clip.gain, clip.pitch,
                                 eng::SoundKind::Footstep, range);
                    }
                }

                // The character's feet sit at its origin, so the position is
                // used directly -- no half-height offset like the stretched
                // cube needed. Keep a fixed model matrix for a corpse. Its
                // moving joints are relative to this frame.
                const bool dead = animation.dead;
                if (dead && !ragdolls.visible(id))
                    continue;
                glm::mat4 model = glm::translate(glm::mat4{1.0f},
                                                 dead ? animation.death_position : pose->position);
                // NEGATIVE yaw. The model faces -Z and glm::rotate about +Y
                // sends -Z to (-sin, 0, -cos), while a player with this yaw
                // moves and looks along (+sin, 0, -cos): rotating by +yaw
                // mirrors the figure, so it moonwalked whenever it was not
                // facing straight down -Z. Nothing showed it while the only
                // clips were a symmetric idle and run; a side-step does, and
                // a gun in the hand makes it unmissable -- it would point
                // away from the player it is killing.
                model = glm::rotate(model, -(dead ? animation.death_yaw : pose->yaw),
                                    glm::vec3{0.0f, 1.0f, 0.0f});
                glm::mat4 hand{1.0f};
                const int offset = append_online_pose(remote, id, animation, model, hand);
                draw_items.push_back({model, DrawKind::Character, -1, body_color(id), offset,
                                      static_cast<int>(character_skeleton->joint_count())});

                // Both values come from this player's replicated lifetime.
                const auto slot = remote.weapon_slot;
                const glm::mat4 weapon_model = model * hand;
                draw_items.push_back(
                    {weapon_model, DrawKind::Weapon, static_cast<int>(arsenal.clamp_slot(slot)),
                     glm::vec3{1.0f}, -1, 0, remote.equipped.skin,
                     id < game::kMaxPlayers && game::owns_weapon(net->economy().upgrades[id], slot),
                     remote.parts});
                // Kept for the NEXT frame's fire events, which are drained
                // before this list exists.
                remote_hand_transforms[id] = weapon_model;
            }
        }

        const glm::mat4 view_projection = camera.view_projection();
        zombie_renderer->begin(view_projection, camera.position,
                               studying ? study.seconds() : static_cast<float>(clock.elapsed()));
        const auto hazard = [&](game::zombies_ui::Hazard shape, const glm::mat4& model,
                                const glm::vec3& tint) {
            draw_items.push_back({model, DrawKind::Hazard, static_cast<int>(shape), tint});
        };
        const auto draw_zombie = [&](const game::ZombiePose& pose) {
            game::zombies_ui::submit_boss_warning(pose, hazard);
            if (!args.zombie_baseline) {
                zombie_renderer->submit(pose);
                return;
            }
            // Benchmark control. Keep the old per-figure path for the same camera and crowd.
            ZombieFigure& figure = zombie_figures[pose.serial];
            figure.frame = zombie_frame;
            update_character_animation(figure.animation,
                                       CharacterMotion{pose.feet, pose.velocity, pose.yaw, true,
                                                       pose.state == game::ZombieState::Climb,
                                                       pose.state != game::ZombieState::Dying},
                                       game::kMove.max_speed, static_cast<float>(dt));
            const bool dead = figure.animation.dead;
            glm::mat4 model =
                glm::translate(glm::mat4{1.0f}, dead ? figure.animation.death_position : pose.feet);
            // Negative yaw, as for players: the model faces -Z.
            model = glm::rotate(model, -(dead ? figure.animation.death_yaw : pose.yaw),
                                glm::vec3{0.0f, 1.0f, 0.0f});
            // The hunch: turning by a negative angle about +X tips the head
            // toward -Z, the way the figure faces.
            if (!dead)
                model = glm::rotate(model, -game::zombie_lean(pose), glm::vec3{1.0f, 0.0f, 0.0f});
            model = glm::scale(model, game::zombie_scale(pose.kind));
            glm::mat4 hand{1.0f};
            const int offset = append_character_pose(figure.animation, joint_pool, hand);
            draw_items.push_back({model, DrawKind::Character, -1, game::zombie_tint(pose), offset,
                                  static_cast<int>(character_skeleton->joint_count())});
        };
        const auto draw_props = [&](const game::ZombieEconomy& economy) {
            const auto solid = [&](const glm::mat4& model, glm::vec3 tint) {
                draw_items.push_back({model, DrawKind::Barricade, -1, tint});
            };
            game::zombies_ui::submit_traps(arena_markers, economy, hazard);
            game::zombies_ui::submit_landing(arena_markers, economy, hazard, solid);
            game::zombies_ui::submit_props(
                arena_markers, economy, solid, [&](const glm::mat4& model, std::uint8_t slot) {
                    const auto* source = weapon_model_for(slot);
                    if (!source || slot >= wall_signs.size())
                        return;
                    auto& sign = wall_signs[slot];
                    if (!sign)
                        sign.emplace(eng::Texture2D::from_pixels(
                            game::zombies_ui::kSignWidth, game::zombies_ui::kSignHeight,
                            game::zombies_ui::wall_stencil(*source->geometry), true));
                    draw_items.push_back({model, DrawKind::WallGun, slot, glm::vec3{1.7f}});
                });
        };
        ++zombie_frame;
        if (mode == Mode::MapPreview && args.horde_benchmark) {
            for (const auto& pose : game::horde_preview())
                draw_zombie(pose);
        } else if (mode == Mode::MapPreview && (!arena_markers.windows.empty() || preview_kind)) {
            game::ZombieEconomy preview;
            preview.boards.fill(game::kWindowBoards);
            if (args.screenshot_marker == "preview_trap") {
                preview.power = true;
                preview.traps.front().active_ticks = game::kZombieTrapActiveTicks / 2;
            } else if (args.screenshot_marker == "preview_exfil") {
                preview.exfil_complete = true;
            }
            draw_props(preview);
            if (preview_kind)
                draw_zombie(game::preview_zombie(camera, *preview_kind));
        } else if (online && !showing_highlight && net->match_mode() == game::MatchMode::Zombies) {
            draw_props(net->economy());
            game::zombies_ui::submit_acid(net->acid(), hazard);
            for (const auto& pose : net->zombie_tracks().sample(remote_render_tick))
                draw_zombie(pose);
        } else if (mode == Mode::Replay && playback && !showing_highlight) {
            // Replays re-run the server, horde included.
            if (playback->replay.mode == game::MatchMode::Zombies) {
                draw_props(playback->cursor.game().economy());
                game::zombies_ui::submit_acid(playback->cursor.game().acid(), hazard);
            }
            for (const auto& zombie : playback->cursor.game().zombies())
                if (zombie)
                    draw_zombie(game::zombie_pose(*zombie));
        }
        zombie_renderer->upload();
        std::erase_if(zombie_figures,
                      [&](const auto& entry) { return entry.second.frame != zombie_frame; });

        const auto draw_rocket = [&](const game::RocketView& rocket) {
            game::submit_rocket(rocket, camera.position, static_cast<float>(clock.elapsed()),
                                [&](const glm::mat4& model, const glm::vec3& tint) {
                                    draw_items.push_back({model, DrawKind::Cube, -1, tint, -1, 0});
                                });
        };
        if (mode == Mode::Offline) {
            if (const auto& g = training_frag.grenade; g && !g->in_hand)
                draw_items.push_back({glm::scale(glm::translate(glm::mat4{1}, g->position),
                                                 glm::vec3{2 * game::kGrenadeRadius}),
                                      DrawKind::Cube, -1, glm::vec3{0.12f}, -1, 0});
            for (const auto& rocket : practice_rockets)
                draw_rocket(rocket.view);
        } else if (online && !showing_highlight) {
            for (const auto& rocket : net->rockets().active())
                draw_rocket(rocket);
        }
        if (playback) {
            const auto& match = playback->cursor;
            const auto seconds = static_cast<float>(match.tick()) * game::kTickSeconds;
            const auto submit = [&](const glm::mat4& model, const glm::vec3& tint) {
                draw_items.push_back({model, DrawKind::Cube, -1, tint, -1, 0});
            };
            game::submit_sentries(*playback, submit);
            game::submit_objectives(match, seconds, submit);
            game::submit_pickups(match, arena_markers.pickups, seconds, submit);
            for (const auto& rocket : match.rockets())
                draw_rocket(rocket.view);
            for (const auto& g : match.grenades())
                submit(glm::scale(glm::translate(glm::mat4{1}, g.position),
                                  glm::vec3{2 * game::kGrenadeRadius}),
                       glm::vec3{0.12f});
        }
        // Grenades in the air (M55). A small dark cube: the arena is boxes and
        // so is everything in it, and at 12 cm it is the SILHOUETTE against a
        // pale floor that has to read, not the shape.
        if (online && !showing_highlight) {
            const auto submit_cube = [&](const glm::mat4& model, const glm::vec3& tint) {
                draw_items.push_back({model, DrawKind::Cube, -1, tint, -1, 0});
            };
            game::submit_sentries(*net, submit_cube);
            game::submit_objectives(*net, static_cast<float>(clock.elapsed()), submit_cube);
            game::submit_pickups(*net, arena_markers.pickups, static_cast<float>(clock.elapsed()),
                                 submit_cube);
            for (const game::GrenadeStateMsg::Live& g : net->grenades()) {
                glm::mat4 model = glm::translate(glm::mat4{1.0f}, g.position);
                model = glm::scale(model, glm::vec3{game::kGrenadeRadius * 2.0f});
                const auto tint =
                    g.kind == game::GrenadeKind::Smoke   ? glm::vec3{0.16f, 0.34f, 0.42f}
                    : g.kind == game::GrenadeKind::Flash ? glm::vec3{0.95f, 0.71f, 0.1f}
                                                         : glm::vec3{0.10f, 0.11f, 0.09f};
                draw_items.push_back({model, DrawKind::Cube, -1, tint, -1, 0});
            }
        }

        // Targets: stretched cubes colored by remaining health.
        //
        // Practice-range furniture, and ONLY there. The gameplay that shoots
        // them has always been offline-only -- the online branch `continue`s
        // long before it -- but this draw loop was not, so every online
        // deathmatch contained five red cubes that could not be shot, hurt
        // nobody, and belonged to no one. A replay had them too, standing in
        // a recorded match that never had them.
        //
        // Worth guarding rather than tolerating: they are scenery that every
        // future tracer, team colour or highlight decision would have to stay
        // separable from, and they already cost M41 a palette slot.
        if (mode == Mode::Offline) {
            for (const Target& target : targets) {
                if (!target.alive()) {
                    continue;
                }
                glm::mat4 model = glm::translate(
                    glm::mat4{1.0f}, target.position + glm::vec3{0.0f, kTargetHeight * 0.5f, 0.0f});
                model =
                    glm::scale(model, {kTargetRadius * 2.0f, kTargetHeight, kTargetRadius * 2.0f});
                const float hp = target.health.current / target.health.max;
                draw_items.push_back(
                    {model, DrawKind::Cube, -1, {0.9f, 0.15f + 0.6f * hp, 0.15f}, -1, 0});
            }
        }

        match_audio.update(audio ? &*audio : nullptr, settings, mode == Mode::Menu,
                           static_cast<float>(dt));

        // The listener and every emitter now refer to this frame. The HUD
        // reads only the instances that actually made it into the mixer.
        if (audio)
            audio->update(world, static_cast<float>(dt));

        int draw_calls = 0;
        // Separate diagnostic frames. Never stall the command stream during
        // normal gameplay or the 72 frames used for percentiles.
        const bool measure_passes = studying && study.profiling();
        if (measure_passes) {
            glFinish();
            study.begin_probe(clock.elapsed());
        }
        const auto end_pass = [&](game::FrameStudy::Pass pass) {
            if (measure_passes) {
                glFinish();
                study.mark(pass, clock.elapsed());
            }
        };

        // Native TLS progresses in poll(). A cold graphics driver may spend
        // seconds compiling the first world draw underneath the opaque
        // connection screen. Show the cancellable UI immediately and let
        // the next frame service the handshake before drawing the arena.
        const bool awaiting_join = connecting();
        if (awaiting_join) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, window->width_px(), window->height_px());
            glClearColor(0.025f, 0.04f, 0.06f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        } else {
            // Window resizes have to reach the off-screen targets too, or the
            // post chain keeps resolving at the old size and the image stretches.
            // Skipped while the drawable is degenerate -- the browser canvas
            // reports 0x0 until it is laid out, and reallocating every frame
            // against that would churn for nothing.
            if (window->width_px() > 0 && window->height_px() > 0) {
                postfx->resize(window->width_px(), window->height_px(), settings.render_scale);
            }
            const auto requested_shadows = args.quality.value_or(settings.shadows);
            if (requested_shadows != shadow_quality) {
                if (auto target = eng::ShadowMap::create(shadow_resolution(requested_shadows))) {
                    shadow_map = std::move(target);
                    shadow_quality = requested_shadows;
                } else {
                    settings.shadows = shadow_quality;
                }
            }

            // Uploads a draw item's joint matrices, or turns skinning off. Used
            // by both passes so they read the same slice of the pool.
            const auto bind_joints = [&](const eng::Shader& shader, const DrawItem& item) {
                const bool skinned = item.joint_offset >= 0 && item.joint_count > 0;
                shader.set_int("u_skinned", skinned ? 1 : 0);
                shader.set_int("u_joint_texture", 2);
                if (skinned) {
                    joint_texture->upload_and_bind(
                        std::span<const glm::mat4>{
                            joint_pool.data() + static_cast<std::size_t>(item.joint_offset),
                            static_cast<std::size_t>(item.joint_count)},
                        2);
                }
            };

            const auto draw_depth = [&](const glm::mat4& depth_matrix, bool cull_front) {
                depth_shader->bind();
                depth_shader->set_mat4("u_light_view_projection", depth_matrix);
                if (mode != Mode::Editor)
                    draw_calls += map_renderer.depth(*depth_shader, *masked_depth, depth_matrix,
                                                     white, cull_front);
                for (const DrawItem& item : draw_items) {
                    // Keep a conservative envelope around posed arms and carried gear.
                    // Rigid pieces use the actual transformed unit box.
                    const float reach =
                        item.kind == DrawKind::Character || item.kind == DrawKind::Weapon ? 3.0f
                                                                                          : 0.5f;
                    if (!game::in_view(depth_matrix * item.model,
                                       eng::Bounds{glm::vec3{-reach}, glm::vec3{reach}}))
                        continue;
                    depth_shader->set_mat4("u_model", item.model);
                    bind_joints(*depth_shader, item);
                    switch (item.kind) {
                        case DrawKind::Character:
                            draw_calls += character_mesh->depth();
                            break;
                        case DrawKind::Fragment:
                            cover.draw_fragment();
                            ++draw_calls;
                            break;
                        case DrawKind::Hazard:
                            break;  // a glowing warning casts no shadow
                        case DrawKind::Barricade:
                        case DrawKind::WallGun:
                        case DrawKind::Crate:
                        case DrawKind::Cube:
                            cube.draw();
                            ++draw_calls;
                            break;
                        case DrawKind::Weapon:
                            // A held weapon DOES cast, unlike the viewmodel: this one
                            // is a real object in the arena, and a figure whose shadow
                            // is empty-handed is the tell that the gun is a decal.
                            if (const WeaponModel* weapon =
                                    weapon_model_for(static_cast<std::uint8_t>(item.mesh))) {
                                for (const WeaponModel::Part& part : weapon->parts) {
                                    depth_shader->set_mat4("u_model", item.model * part.local);
                                    weapon->primitives[static_cast<std::size_t>(part.primitive)]
                                        .gpu.draw();
                                    ++draw_calls;
                                }
                                draw_calls += attachments.draw(*depth_shader, item.model,
                                                               static_cast<std::uint8_t>(item.mesh),
                                                               item.parts, true);
                            }
                            break;
                    }
                }
                draw_calls += zombie_renderer->draw_depth(depth_matrix, cull_front);
            };

            // Pass 1: depth from the sun. Front faces are culled so the depth
            // recorded is the caster's back face, which pushes self-shadowing
            // acne to surfaces that are facing away from the light anyway.
            const int cascade_count = shadow_quality == game::Quality::Off    ? 0
                                      : shadow_quality == game::Quality::High ? 4
                                                                              : 2;
            eng::ShadowCascades cascades{{}, glm::vec4{0.0f}};
            if (cascade_count) {
                cascades = eng::shadow_cascades(light_view_projection, camera, cascade_count,
                                                shadow_map->tile_resolution());
                glEnable(GL_DEPTH_TEST);
                shadow_map->begin_depth_pass();
                glEnable(GL_CULL_FACE);
                glCullFace(GL_FRONT);
                for (int i = 0; i < cascade_count; ++i) {
                    shadow_map->select_tile(i);
                    draw_depth(cascades.matrices[static_cast<std::size_t>(i)], true);
                }
                glCullFace(GL_BACK);
                glDisable(GL_CULL_FACE);
                shadow_map->end_depth_pass(window->width_px(), window->height_px());
            }

            end_pass(game::FrameStudy::Pass::Shadow);
            // Pass 2: lit, from the camera, into the HDR post-processing target.
            // The clear colour is black and is never meant to be seen: the sky
            // pass below fills every pixel the world does not, so flat black in a
            // frame means something went wrong rather than "that is the
            // background".
            postfx->begin_scene({0.0f, 0.0f, 0.0f, 1.0f});

            const auto ao = args.quality.value_or(settings.ao);
            if (ao != game::Quality::Off) {
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                draw_depth(view_projection, false);
                postfx->compute_ao(camera.projection(), ao == game::Quality::High);
                if (!args.study_before)
                    glDepthFunc(GL_LEQUAL);
            }

            end_pass(game::FrameStudy::Pass::Occlusion);
            const auto fog = args.quality.value_or(settings.fog);
            sky->bake_environment(sky_params, arena->lighting.sun_direction);
            postfx->bind_ao(4);
            const auto prepare_lit = [&](const eng::Shader& program) {
                program.bind();
                program.set_int("u_ao", 4);
                program.set_int("u_use_ao", ao != game::Quality::Off ? 1 : 0);
                program.set_vec2("u_inv_target", {1.0f / static_cast<float>(postfx->width()),
                                                  1.0f / static_cast<float>(postfx->height())});
                sky->bind_environment(program, 5);
                game::bind_cascades(program, cascades, cascade_count, shadow_map->resolution());
                program.set_int("u_fog_quality", static_cast<int>(fog));
                program.set_vec3("u_fog_color", sky_params.horizon_color);
                program.set_mat4("u_view_projection", view_projection);
                game::bind_lighting(program, *arena, camera.position);
                program.set_vec3("u_camera_pos", camera.position);
                program.set_int("u_base_color", 0);
                program.set_int("u_normal_map", 3);
                program.set_vec2("u_metallic_roughness", {0.0f, 0.70f});
            };
            if (cutout_shader)
                prepare_lit(*cutout_shader);
            prepare_lit(*lit_shader);
            shadow_map->bind_depth(1);

            if (mode != Mode::Editor)
                draw_calls += map_renderer.opaque(*lit_shader, cutout_shader, view_projection,
                                                  camera.position, white, flat_normal);

            lit_shader->set_vec2("u_metallic_roughness", {0.0f, 0.70f});
            // Opaque actors use white unless they bind a texture for their draw.
            white.bind(0);
            flat_normal.bind(3);
            lit_shader->set_float("u_normal_strength", 0.0f);
            lit_shader->set_vec2("u_coverage", {1, 0});
            lit_shader->set_vec3("u_emissive", glm::vec3{0.0f});

            for (const DrawItem& item : draw_items) {
                if ((item.kind == DrawKind::Barricade || item.kind == DrawKind::WallGun) &&
                    !game::zombies_ui::prop_in_view(view_projection, item.model))
                    continue;
                lit_shader->set_mat4("u_model", item.model);
                lit_shader->set_mat3("u_normal_matrix",
                                     glm::mat3(glm::transpose(glm::inverse(item.model))));
                bind_joints(*lit_shader, item);
                if (item.kind == DrawKind::Weapon) {
                    if (const WeaponModel* weapon =
                            weapon_model_for(static_cast<std::uint8_t>(item.mesh))) {
                        weapon->texture(item.weapon_skin, white).bind(0);
                        for (const WeaponModel::Part& part : weapon->parts) {
                            const glm::mat4 model = item.model * part.local;
                            lit_shader->set_mat4("u_model", model);
                            lit_shader->set_mat3("u_normal_matrix",
                                                 glm::mat3(glm::transpose(glm::inverse(model))));
                            const RenderPrimitive& primitive =
                                weapon->primitives[static_cast<std::size_t>(part.primitive)];
                            lit_shader->set_vec3(
                                "u_tint", game::zombies_ui::weapon_finish(
                                              primitive.colors[item.weapon_skin], item.upgraded));
                            primitive.gpu.draw();
                            ++draw_calls;
                        }
                        white.bind(0);
                        draw_calls +=
                            attachments.draw(*lit_shader, item.model,
                                             static_cast<std::uint8_t>(item.mesh), item.parts);
                    }
                    continue;
                }
                if (item.kind == DrawKind::Character) {
                    draw_calls += character_mesh->lit(*lit_shader, white, item.tint);
                    continue;
                }
                lit_shader->set_vec3("u_tint", item.tint);
                if (item.kind == DrawKind::Hazard) {
                    lit_shader->set_vec3("u_emissive", item.tint);
                    const auto shape = static_cast<game::zombies_ui::Hazard>(item.mesh);
                    const auto& mesh = shape == game::zombies_ui::Hazard::Pool   ? pool_mesh
                                       : shape == game::zombies_ui::Hazard::Ring ? ring_mesh
                                                                                 : cube;
                    mesh.draw();
                    lit_shader->set_vec3("u_emissive", glm::vec3{0.0f});
                } else if (item.kind == DrawKind::WallGun) {
                    wall_signs[static_cast<std::size_t>(item.mesh)]->bind(0);
                    cube.draw();
                    white.bind(0);
                } else if (item.kind == DrawKind::Crate) {
                    cover.draw_crate(cube, white);
                } else if (item.kind == DrawKind::Fragment) {
                    cover.draw_fragment();
                } else {
                    cube.draw();
                }
                ++draw_calls;
            }

            if (zombie_renderer->size()) {
                prepare_lit(zombie_renderer->lit_shader());
                draw_calls += zombie_renderer->draw_lit();
                white.bind(0);
                lit_shader->bind();
            }

            glDepthFunc(GL_LESS);
            // Sky last of the opaque work, not first. Its triangle sits exactly
            // on the far plane (gl_Position.z == w, depth func LEQUAL), so the
            // depth test throws it away wherever the arena already covered the
            // pixel and it only ever shades sky you can actually see. Drawing it
            // first with depth writes off would be a line shorter and would shade
            // every pixel in the frame, most of them for the world to paint over
            // immediately. It goes into the HDR target with the rest of the
            // scene, which is what lets the sun feed bloom.
            sky->draw(view_projection, camera.position,
                      glm::normalize(arena->lighting.sun_direction), sky_params);
            ++draw_calls;

            if (mode != Mode::Editor)
                draw_calls += map_renderer.glass(*lit_shader, white, flat_normal);
            if (!showing_highlight && decals.sprays().alive() != 0) {
                spray_renderer->draw(decals.sprays(), view_projection);
                ++draw_calls;
            }
            if (!showing_highlight && decals.pool().alive() != 0) {
                decal_renderer->draw(decals.pool(), view_projection);
                ++draw_calls;
            }
            if (mode != Mode::Editor)
                draw_calls += cover.draw_glass(cube, view_projection, camera.position);
            if (online && !showing_highlight) {
                draw_calls += smoke.draw(net->smoke_clouds(), net->server_tick(), view_projection,
                                         camera.position, static_cast<float>(clock.elapsed()));
            }

            if (playback)
                draw_calls += smoke.draw(
                    playback->cursor.smoke_clouds(), playback->cursor.game().current_tick(),
                    view_projection, camera.position,
                    static_cast<float>(playback->cursor.game().current_tick()) *
                        game::kTickSeconds);

            // Particles after the opaque scene so they blend against it, and
            // before the debug lines so tracers stay readable through smoke.
            particle_renderer->draw(particles, view_projection, camera.right(),
                                    glm::cross(camera.right(), camera.forward()));

            for (const Tracer& tracer : tracers) {
                debug_draw->line(tracer.from, tracer.to, {1.0f, 0.9f, 0.4f});
            }

            // The local player does not exist in a replay, so its capsule and aim
            // ray would just be debug clutter sitting at the default spawn.
            if (draw_physics && mode != Mode::Replay) {
                draw_capsule(
                    *debug_draw, player.position, controller->config().radius,
                    controller->config().height,
                    player.on_ground ? glm::vec3{0.2f, 1.0f, 0.3f} : glm::vec3{1.0f, 0.6f, 0.1f});
                debug_draw->line(player.position, player.position + player.velocity * 0.3f,
                                 {1.0f, 1.0f, 0.2f});
                // Aim ray from the eye.
                const glm::vec3 eye = camera.position;
                if (const auto hit = world.raycast(eye, camera.forward(), 100.0f)) {
                    debug_draw->line(eye, hit->position, {0.9f, 0.2f, 0.2f});
                    debug_draw->line(hit->position, hit->position + hit->normal * 0.5f,
                                     {0.2f, 0.6f, 1.0f});
                }
            }
            if (draw_physics) {
                debug_draw->axes(glm::mat4{1.0f}, 2.0f);
            }
            draw_calls += debug_draw->flush(view_projection) > 0 ? 1 : 0;

            // Pass 3: the first-person weapon, still inside the HDR target so its
            // muzzle flash reaches bloom like everything else in the scene.
            //
            // Depth is CLEARED and the gun drawn with its own projection -- same
            // FOV and aspect, near plane 0.01 instead of the camera's 0.05. That
            // is the whole anti-clipping mechanism: after the clear there is no
            // world depth left to lose against, so a player who walks into a wall
            // gets a gun in front of the wall rather than a barrel through it, and
            // the tight near plane keeps the stock (which lives inside the
            // player's head, as it does in every FPS) from clipping. The FOV MUST
            // match: a point projects to the same pixel in both matrices only if
            // the x/y scale agrees, and if it does not, the flash lands somewhere
            // other than the drawn muzzle.
            //
            // Deliberately AFTER the particles and debug lines, not before: they
            // still need the world's depth buffer to be occluded by the world, and
            // clearing it first would put impact sparks through pillars. The cost
            // is that the gun overdraws the part of its own flash that falls on
            // the barrel in screen space -- which is what a real flash does
            // anyway, since that part is physically behind the barrel.
            //
            // It is not in draw_items, so it casts NO shadow: a first-person gun
            // is not in the world, and a gun-shaped shadow on the floor beside a
            // player who cannot see their own body would be worse than none. It
            // does RECEIVE the world's shadows, because its transform is a genuine
            // world position -- so the gun goes dark when you step into a pillar's
            // shade, for free.
            if (viewmodel_visible && held != nullptr) {
                glClear(GL_DEPTH_BUFFER_BIT);
                const glm::mat4 viewmodel_projection =
                    glm::perspective(glm::radians(camera.fov_y_degrees), camera.aspect,
                                     kViewmodelNear, kViewmodelFar);
                lit_shader->bind();
                // The viewmodel uses a separate depth range.
                lit_shader->set_int("u_use_ao", 0);
                lit_shader->set_int("u_fog_quality", 0);
                lit_shader->set_mat4("u_view_projection", viewmodel_projection * camera.view());
                // The rest of the lit uniforms are program state and survive from
                // pass 2. These do not, because pass 2 leaves them wherever its
                // last draw put them: the last item may have been a skinned
                // character, and unit 0 and unit 3 may still hold whichever arena
                // material was bound last. The normal map matters more than it
                // looks -- the loader derives a tangent frame for every mesh with
                // UVs, so a weapon mesh has a perfectly good one and would happily
                // wear the concrete's bumps at whatever strength the wall left
                // behind. Strength 0 disables normal mapping.
                lit_shader->set_int("u_skinned", 0);
                lit_shader->set_float("u_normal_strength", 0.0f);
                lit_shader->set_vec2("u_metallic_roughness", {0.0f, 0.70f});
                sky->bind_environment(*lit_shader, 5);
                held->texture(viewmodel_skin, white).bind(0);
                flat_normal.bind(3);
                shadow_map->bind_depth(1);
                for (const WeaponModel::Part& part : held->parts) {
                    const glm::mat4 model = viewmodel_model * part.local;
                    lit_shader->set_mat4("u_model", model);
                    lit_shader->set_mat3("u_normal_matrix",
                                         glm::mat3(glm::transpose(glm::inverse(model))));
                    const auto& primitive =
                        held->primitives[static_cast<std::size_t>(part.primitive)];
                    lit_shader->set_vec3(
                        "u_tint", game::zombies_ui::weapon_finish(
                                      primitive.colors[viewmodel_skin],
                                      !showing_highlight &&
                                          game::owns_weapon(equipped.upgrades, viewmodel_slot)));
                    primitive.gpu.draw();
                    ++draw_calls;
                }
                white.bind(0);
                draw_calls +=
                    attachments.draw(*lit_shader, viewmodel_model, viewmodel_slot, view_parts);
            }

            // Resolve the HDR scene to the screen. Everything below this point
            // (HUD, ImGui) draws straight to the default framebuffer, so it is
            // never tonemapped, bloomed or blurred -- text must stay crisp.
            end_pass(game::FrameStudy::Pass::World);
            postfx_settings.bloom = settings.bloom;
            postfx_settings.fxaa = settings.fxaa;
            postfx->resolve(postfx_settings);
            draw_calls += postfx->last_pass_count();
            end_pass(game::FrameStudy::Pass::Resolve);
        }

#if defined(__EMSCRIPTEN__)
        // Sample the resolved scene before drawing the opaque lobby. Its art
        // would otherwise mask a broken 3D renderer in the web smoke test.
        // Read back once, after startup and the first nonzero canvas size.
        ++web_frames;
        if (!awaiting_join && web_distinct_colors == 0 &&
            web_frames >= (args.frame_study ? 9 : kSmokeSignatureFrame) && window->width_px() > 0 &&
            window->height_px() > 0) {
            if (const auto signature =
                    eng::read_framebuffer_signature(window->width_px(), window->height_px())) {
                web_distinct_colors = signature->distinct_colors;
                web_mean_luma = signature->mean_luma;
            }
        }
#endif

        // --- interface ----------------------------------------------------
        imgui->begin_frame();
        frame_ms_history[frame_ms_cursor] = static_cast<float>(dt * 1000.0);
        frame_ms_cursor = (frame_ms_cursor + 1) % frame_ms_history.size();

        using game::MenuAction;
        using game::MenuContext;
        const bool in_menu =
            mode == Mode::Editor || mode == Mode::Menu || session_menu || connecting();
        if (in_menu) {
            const auto context = tutorial               ? MenuContext::TutorialComplete
                                 : mode == Mode::Menu   ? MenuContext::Lobby
                                 : connecting()         ? MenuContext::Connecting
                                 : local.active()       ? MenuContext::Bots
                                 : online               ? MenuContext::Match
                                 : mode == Mode::Replay ? MenuContext::Replay
                                                        : MenuContext::Practice;
            const std::string_view message =
                connecting() ? (net->state() == game::NetClient::State::AwaitingWelcome
                                    ? "Waiting for the server to accept your player"
                                    : "Contacting server")
                             : std::string_view(menu_error);
            const Settings previous = settings;
            auto action = MenuAction::None;
#if defined(__EMSCRIPTEN__)
            if (deferred != MenuAction::None)
                action = std::exchange(deferred, MenuAction::None);
            else
#endif
                if (mode == Mode::Editor) {
                const auto selected = editor.draw();
                if (selected == game::EditorAction::Back)
                    action = MenuAction::Leave;
                if (selected == game::EditorAction::Publish)
                    action = MenuAction::Publish;
                if (selected == game::EditorAction::Play)
                    action = MenuAction::TestMap;
            }
#if !defined(__EMSCRIPTEN__)
            else if (std::exchange(start_walkthrough, false))
                action = MenuAction::Tutorial;
#endif
            else
                action =
                    menu.draw({context, message, reconnect.attempts, reconnect.seconds_until,
                               touch_enabled, net ? net->match_phase() : game::MatchPhase::Playing,
                               testing_draft, online ? &*net : nullptr, &base_arsenal,
                               &weapon_preview, reconnect.kind, reconnect.remaining},
                              settings, menu_name, menu_ip, input);
#if !defined(__EMSCRIPTEN__)
            if (args.tutorial_capture && tutorial && tutorial->lesson == game::Lesson::Complete &&
                walkthrough.current == game::Lesson::Complete && walkthrough.captured)
                action = MenuAction::TutorialBots;
#endif
            // The web loop never exits. Commit changes as they happen so a reload
            // from any menu page keeps the current preferences.
            settings.name = menu_name[0] ? menu_name : "player";
            if (menu_ip[0])
                settings.last_ip = menu_ip;
            if (settings != previous)
                game::save_settings(settings);
            if (online && !observing() && settings.spawn_class() != previous.spawn_class() &&
                game::allowed_primary(settings.spawn_class(), net->rules()))
                net->choose_class(settings.spawn_class());
            if (audio && previous.volume != settings.volume) {
                audio->set_master_volume(settings.volume);
            }

            const auto start_session = [&](Mode next) {
                menu_error.clear();
                controls.reset(settings, input);
                session_menu = false;
                tutorial.reset();
                training_frag = {};
                targets = ordinary_targets;
                player = {};
                player.position = spawn;
                previous_player = player;
                traversal_fx = {};
                controller->set_position(spawn);
                controller->set_velocity({0.0f, 0.0f, 0.0f});
                view_yaw = 0.0f;
                view_pitch = 0.0f;
                input_sequence = 1;  // see its declaration
                // A fresh magazine, as the server gives a joining player.
                // Online play runs this loadout too since M57, so without
                // this a practice session would start on whatever the last
                // match left in it. The history and the ledger are numbered
                // by the previous connection's sequences, which restart.
                loadout = {};
                previous_weapon = {};
                equip_class(next == Mode::Offline ? selected_build() : game::PlayerClass{});
                game::reset_loadout(loadout, arsenal);
                weapon_history.clear();
                shot_ledger.clear();
                hit_feedback = {};
                damage_cues = {};
                viewmodel = {};
                desired_slot = args.weapon ? arsenal.clamp_slot(*args.weapon) : 0;
                damage_numbers.clear();
                tracers.clear();
                practice_rockets.clear();
                kills = 0;
                deaths = 0;
                for (auto& target : targets) {
                    target.position = target.home;
                    game::reset_health(target.health);
                    target.respawn_remaining = 0;
                }
                shot_prediction_enabled = true;
                menu.reset();
                show_debug = false;
                mode = next;
                online = next == Mode::Online;
                sync_cursor();
            };

#if defined(__EMSCRIPTEN__)
            const auto required = [&]() -> std::string {
                if (launch_from_args)
                    return launch_map;
                if (action == MenuAction::Bots)
                    return menu.bots().map;
                if (action == MenuAction::Replay)
                    return theater.replay_map();
                if (action == MenuAction::LibraryBots || action == MenuAction::TestMap ||
                    action == MenuAction::Tutorial || action == MenuAction::FiringRange ||
                    (action == MenuAction::Practice && active_boxes))
                    return "maps/arena01.glb";
                return {};
            }();
            if (!required.empty() && packages.request(required))
                deferred = std::exchange(action, MenuAction::None);
#endif
            if (action == MenuAction::Resume) {
                session_menu = false;
                menu.reset();
                sync_cursor();
            } else if (action == MenuAction::Leave) {
                reconnect.stop_waiting();
                leave_session();
            } else if (action == MenuAction::Quit) {
                running = false;
            } else if (action == MenuAction::Replay) {
                reconnect.stop_waiting();
                if (watch(theater.take_replay()))
                    start_session(Mode::Replay);
            } else if (action == MenuAction::Edit) {
                reconnect.stop_waiting();
                start_session(Mode::Editor);
            } else if (action == MenuAction::TestMap) {
                if (load_arena("maps/editor.json", std::make_shared<game::BoxMap>(editor.map())) &&
                    start_bots(map_path, editor.play_mode(), 5, game::BotSkill::Normal)) {
                    testing_draft = true;
                    start_session(Mode::Online);
                }
            } else if (action == MenuAction::LibraryBots && online) {
                // Retain the verified download across teardown of its online session.
                const auto setup = menu.library_setup();
                const auto preview = net->library().preview(setup.map);
                reconnect.stop_waiting();
                leave_session();
                if (!preview || !load_arena("maps/library.json", preview)) {
                    menu_error = "The shared map is no longer available.";
                } else if (start_bots(map_path, setup.mode, setup.bots, game::BotSkill::Normal)) {
                    start_session(Mode::Online);
                }
            } else if (action == MenuAction::UploadMap) {
                const auto sent = net->upload_map(editor.map(), menu.room_settings());
                menu.upload_result(
                    sent, sent ? game::custom_map_path(game::write_box_map(editor.map())) : "");
            } else if (action == MenuAction::Bots) {
                reconnect.stop_waiting();
                auto setup = menu.bots();
#if defined(__EMSCRIPTEN__)
                if (std::exchange(launch_from_args, false)) {
                    setup.map = launch_map;
                    setup.mode = args.bot_mode;
                    setup.bots = static_cast<std::uint8_t>(args.bots);
                    setup.skill = static_cast<std::uint8_t>(game::BotSkill::Normal);
                }
#endif
                if (start_bots(setup.map, setup.mode, setup.bots,
                               static_cast<game::BotSkill>(setup.skill), setup.rules)) {
                    if (settings.remember_match(setup))
                        game::save_settings(settings);
                    start_session(Mode::Online);
                }
            } else if (action == MenuAction::Tutorial) {
                reconnect.stop_waiting();
                if (map_path == "maps/arena01.glb" || load_arena("maps/arena01.glb")) {
                    start_session(Mode::Offline);
                    tutorial.emplace();
                    player.position = game::kTutorialStart;
                    previous_player = player;
                    controller->set_position(player.position);
                    view_yaw = game::kTutorialYaw;
                    desired_slot = game::kRifleSlot;
                    const auto feet = game::kTutorialTarget - glm::vec3{0, 1, 0};
                    targets = {{.home = feet, .position = feet, .health = {50.0f, 50.0f}}};
                } else {
                    menu_error = "Could not open the practice range.";
                }
            } else if (action == MenuAction::TutorialBots) {
                if (start_bots("maps/arena01.glb", game::MatchMode::Tdm, 5, game::BotSkill::Easy))
                    start_session(Mode::Online);
                else
                    leave_session();
            } else if (action == MenuAction::FiringRange) {
                reconnect.stop_waiting();
                if ((!active_boxes && map_path == "maps/arena01.glb") ||
                    load_arena("maps/arena01.glb")) {
                    start_session(Mode::Offline);
                    // Ignore command-line overrides here. The range must match the
                    // class the player inspected, including its magazine on frame one.
                    equip_class(settings.spawn_class());
                    loadout.owned = game::class_weapons(active_class);
                    loadout.quickdraw = active_class.perk == game::Perk::Quickdraw;
                    game::reset_loadout(loadout, arsenal);
                    desired_slot = loadout.slot = active_class.primary;
                    const auto& primary = arsenal.at(loadout.slot);
                    eng::log::info("Firing range {} ammo={} reload={:.2f}", primary.name,
                                   loadout.weapons[loadout.slot].ammo, primary.reload_seconds);
                } else {
                    menu_error = "Could not open the firing range.";
                }
            } else if (action == MenuAction::Practice) {
                reconnect.stop_waiting();
                std::string practice_map = "maps/arena01.glb";
#if defined(__EMSCRIPTEN__)
                if (std::exchange(launch_from_args, false))
                    practice_map = launch_map;
#endif
                if (!active_boxes || load_arena(practice_map))
                    start_session(Mode::Offline);
                else
                    menu_error = "Could not load " + practice_map;
            } else if (action == MenuAction::CancelRetry) {
                reconnect.stop_waiting();
            } else if (action == MenuAction::ApplySettings) {
                net->apply_room_settings(menu.room_settings());
            } else if (action == MenuAction::Join || action == MenuAction::JoinRoom ||
                       action == MenuAction::CreateRoom || action == MenuAction::Library ||
                       action == MenuAction::Publish) {
                reconnect.stop_waiting();
                reconnect.port = args.port;
                reconnect.host = game::server_host(menu_ip, reconnect.port);
                const bool library = action == MenuAction::Library || action == MenuAction::Publish;
                join_party = action == MenuAction::CreateRoom;
                reconnect.hello = {settings.name,
                                   action == MenuAction::JoinRoom ? menu.room_code() : "",
                                   action == MenuAction::CreateRoom || library};
                if (connect()) {
                    library_intent = library ? action : MenuAction::None;
                    start_session(Mode::Online);
                } else if (action == MenuAction::Publish) {
                    mode = Mode::Menu;
                }
            }
#if defined(__EMSCRIPTEN__)
            if (action == MenuAction::Reload) {
                game::save_settings(settings);
                reconnect.stop_waiting();
                emscripten_run_script(
                    "window.fpsReloadFresh ? window.fpsReloadFresh() : location.reload()");
            }
#endif
            if (mode == Mode::Menu && reconnect.waiting() && !reconnect.hello.spectator &&
                reconnect.hello.secret != settings.profile_secret) {
                reconnect.stop_waiting();
                menu_error = "Profile changed. Join again with your current profile.";
            }
            if (mode == Mode::Menu && reconnect.waiting()) {
                if (reconnect.seconds_until <= 0.0f) {
                    if (connect()) {
                        start_session(Mode::Online);
                    } else {
                        reconnect.handle_failure(menu_error);
                    }
                }
            }
        }

        if (show_debug) {
            ImGui::SetNextWindowPos({10, 10}, ImGuiCond_FirstUseEver);
            ImGui::Begin("Debug");
            ImGui::Text("%.1f fps (%.2f ms)", ImGui::GetIO().Framerate,
                        1000.0f / ImGui::GetIO().Framerate);
            ImGui::PlotLines("frame ms", frame_ms_history.data(),
                             static_cast<int>(frame_ms_history.size()),
                             static_cast<int>(frame_ms_cursor), nullptr, 0.0f, 33.3f, {220, 60});
            ImGui::Text("draw calls: %d", draw_calls);
            ImGui::Text("pos: (%.2f, %.2f, %.2f)", player.position.x, player.position.y,
                        player.position.z);
            ImGui::Text("vel: (%.2f, %.2f, %.2f) |h|=%.2f", player.velocity.x, player.velocity.y,
                        player.velocity.z, std::hypot(player.velocity.x, player.velocity.z));
            ImGui::Text("on_ground: %s", player.on_ground ? "yes" : "no");
            if (online) {
                ImGui::Separator();
                ImGui::Text("net: %s | id %u | rtt %u ms", net->state_name(), net->my_id(),
                            net->rtt_ms());
                ImGui::Text("server tick %u | acked input %u | pending %zu", net->server_tick(),
                            net->last_processed_input(), prediction->pending().size());
                ImGui::Text("players %zu | rx %llu B tx %llu B", net->players().size(),
                            static_cast<unsigned long long>(net->stats().bytes_received),
                            static_cast<unsigned long long>(net->stats().bytes_sent));
                ImGui::Text("prediction error: %.4f m", last_reconcile_error);
                ImGui::PlotLines("pred err", prediction_error_history.data(),
                                 static_cast<int>(prediction_error_history.size()),
                                 static_cast<int>(prediction_error_cursor), nullptr, 0.0f, 0.5f,
                                 {220, 50});
                if (ImGui::CollapsingHeader("network simulation")) {
                    ImGui::SliderInt("latency ms (one-way)", &sim_config.latency_ms, 0, 300);
                    ImGui::SliderInt("jitter ms", &sim_config.jitter_ms, 0, 100);
                    ImGui::SliderFloat("loss %%", &sim_config.loss_percent, 0.0f, 30.0f);
                }
            }
            ImGui::Checkbox("physics debug (F3)", &draw_physics);
            ImGui::Checkbox("fly mode (F1)", &fly_mode);

            if (ImGui::CollapsingHeader("post-processing")) {
                ImGui::Text("scene target: %dx%d %s", postfx->width(), postfx->height(),
                            postfx->hdr() ? "RGBA16F" : "RGBA8 (no HDR)");
                ImGui::Checkbox("bloom", &settings.bloom);
                ImGui::SameLine();
                ImGui::Checkbox("fxaa", &settings.fxaa);
                ImGui::SliderFloat("exposure", &postfx_settings.exposure, 0.1f, 4.0f);
                ImGui::SliderFloat("bloom threshold", &postfx_settings.bloom_threshold, 0.0f, 4.0f);
                ImGui::SliderFloat("bloom knee", &postfx_settings.bloom_knee, 0.0f, 1.0f);
                ImGui::SliderFloat("bloom intensity", &postfx_settings.bloom_intensity, 0.0f, 2.0f);
            }

            if (ImGui::CollapsingHeader("sky")) {
                ImGui::ColorEdit3("horizon", &sky_params.horizon_color.x);
                ImGui::ColorEdit3("zenith", &sky_params.zenith_color.x);
                ImGui::ColorEdit3("sun", &sky_params.sun_color.x);
                // Sun intensity ranges well past 1.0 because the disc is the only
                // thing in the sky the bright pass is meant to catch.
                ImGui::SliderFloat("sun intensity", &sky_params.sun_intensity, 0.0f, 40.0f);
                ImGui::SliderFloat("sun radius", &sky_params.sun_angular_radius, 0.005f, 0.15f);
                ImGui::SliderFloat("halo intensity", &sky_params.halo_intensity, 0.0f, 0.5f);
            }
            ImGui::TextDisabled("F2 closes diagnostics");
            ImGui::End();
        }

        if (mode == Mode::Replay && !in_menu && !show_debug) {
            game::draw_theater_hud(playback->cursor, theater, playback->feed, settings);
            if (theater.draw(playback->replay, playback->cursor.tick(), playback->names, input)) {
                session_menu = true;
                sync_cursor();
            }
        }

        // Keep the scope, objective and shop prompts, chat, touch controls
        // and manual scoreboard available under hardcore rules.
        const bool hardcore = online && !observing() && net->rules().hardcore;
        const bool scores_open =
            online && (scoreboard_held || net->match_phase() == game::MatchPhase::Ended);
        auto& hud_draw = *ImGui::GetBackgroundDrawList();
        const int hud_first = hud_draw.VtxBuffer.Size;
        if (!settings.hud.minimal && settings.minimap && !in_menu && !show_debug && !scores_open &&
            !showing_highlight && !kill_cam_active && !chat_open) {
            if (online && !net->rules().hardcore && !net->paused() && !net->buy_phase()) {
                minimap.draw(*net, observing() ? spectator.follow() : watching, camera,
                             player.position, movement, remote_render_tick, world, ping_markers,
                             settings, arena_markers, touch_enabled, args.minimap_trace);
            } else if ((mode == Mode::Offline && !fly_mode) ||
                       (mode == Mode::MapPreview && args.screenshot_minimap)) {
                const auto feet = fly_mode ? camera.position - glm::vec3{0, movement.eye_height, 0}
                                           : player.position;
                minimap.hud.draw({feet, camera.yaw}, settings, nullptr, arena_markers,
                                 touch_enabled);
            }
        }
        const auto use_command =
            recent_commands.empty() ? game::InputCommand{} : recent_commands.front();
        const bool holding_use =
            active_inputs && game::has_button(use_command, game::Button::Use) &&
            (settings.held(input, game::Action::Use) ||
             settings.held(input, game::PadAction::Interact) || touch.held(game::TouchButton::Use));
        const bool moving_for_use = game::moving_for_interaction(player, use_command);
        const game::HudBindings hints{settings, touch_enabled, pad_view || pad.active};
        if (mode == Mode::Offline && active_inputs && !tutorial)
            game::draw_door_prompt(camera, hints, nullptr, arena_markers.traversal, world, player,
                                   movement, open_doors, view_yaw, view_pitch);
        bool exit_results = false;
        if (showing_highlight && !in_menu) {
            highlight.draw_card(hints);
        } else if (online && !in_menu) {
            if (!scores_open && net->match_mode() == game::MatchMode::Zombies)
                game::draw_zombie_hazards(*net,
                                          camera.position - glm::vec3{0, movement.eye_height, 0},
                                          camera.yaw, settings, touch_enabled);
            if (!scores_open && observing()) {
                game::draw_spectator_hud(*net, spectator, settings);
                game::draw_nameplates(*net, camera, world, remote_render_tick, watching);
            } else if (!scores_open) {
                if (net->match_phase() == game::MatchPhase::Warmup) {
                    game::draw_match_hud(*net, camera, remote_render_tick, arena_markers.objectives,
                                         hints);
                } else if (net->match_mode() == game::MatchMode::Search) {
                    game::draw_search_hud(*net, camera, watching, arena_markers.sites, hints,
                                          player, holding_use, moving_for_use);
                } else if (game::coop_mode(net->match_mode())) {
                    game::draw_survival_hud(*net, watching, settings, touch_enabled,
                                            hints.controller, arena_markers, world, player,
                                            game::view_direction(view_yaw, view_pitch), loadout,
                                            arsenal, camera, holding_use, moving_for_use);
                } else {
                    game::draw_match_hud(*net, camera, remote_render_tick, arena_markers.objectives,
                                         hints);
                }
                if (active_inputs && net->self_alive() && !net->combat_frozen()) {
                    game::draw_door_prompt(camera, hints, &*net, arena_markers.traversal, world,
                                           player, movement, open_doors, view_yaw, view_pitch);
                    if (net->match_mode() == game::MatchMode::Search &&
                        net->match_phase() == game::MatchPhase::Playing)
                        game::search_ui::draw_bomb_pickup(camera, *net, player);
                }
                if (!hardcore && !game::coop_mode(net->match_mode()) &&
                    !game::round_mode(net->match_mode()) && !game::party_mode(net->match_mode()))
                    game::draw_pickup_hud(*net, camera, arena_markers.pickups, touch_enabled,
                                          settings, world, loadout, arsenal,
                                          active_inputs && net->self_alive());
                if (!hardcore && audio && (settings.sound_cues || args.sound_cues) &&
                    !kill_cam_active)
                    game::draw_sound_cues(
                        game::sound_cues(audio->playing_sounds(), camera.position, camera.yaw));
                if (!hardcore && net->rules().killstreaks)
                    game::draw_streak_hud(*net, camera, settings, touch_enabled,
                                          pad_view || pad.active);
                if (!chat_open && !show_debug)
                    game::draw_class_picker(*net, settings, touch_enabled, hints.controller);
                if (!hardcore && !kill_cam_active) {
                    game::draw_nameplates(*net, camera, world, remote_render_tick, watching);
                    game::draw_ping_markers(camera, ping_markers);
                }
                net->voice().draw_mic();
            }
            game::draw_match_panels(*net, kill_feed, scores_open,
                                    touch.scoreboard ? touch.ranking_drag() : rating_order,
                                    touch.scoreboard, hints);
            if (results_phase() && !chat_open && !show_debug) {
                using enum game::ResultsAction;
                const auto choice = game::draw_results_controls(
                    *net, input, local.active(), highlight.can_replay(*net),
                    results_visible && !blocked, pad_view || input.gamepad_connected(),
                    touch_enabled);
                switch (choice) {
                    case Replay:
                        highlight.request_replay();
                        break;
                    case RestartLocal:
                        local.rematch();
                        break;
                    case RestartRoom:
                        net->party_action(game::PartyAction::PlayAgain);
                        break;
                    case PartyLobby:
                        net->party_action(game::PartyAction::ReturnToLobby);
                        break;
                    case OpenParty:
                        menu.open_party();
                        session_menu = true;
                        sync_cursor();
                        break;
                    case Leave:
                        exit_results = true;
                        break;
                    case None:
                    case VoteRematch:
                        break;
                }
            }
            if (!scores_open && net->buy_phase() && net->self_alive())
                game::search_ui::draw_shop(*net, settings, shop, touch_enabled,
                                           input.gamepad_connected());
            game::draw_match_chat(*net, chat_log, sim_time, chat_open, chat_focus_pending,
                                  chat_input, scores_open, hints);
        }

        if (!hardcore && !fly_mode && !in_menu && !scores_open && mode != Mode::Replay &&
            (!online || net->self_alive())) {
            const auto size = ImGui::GetIO().DisplaySize;
            if (online && !observing()) {
                const glm::vec3 chest =
                    player.position + glm::vec3{0, game::eye_height_for(player) * 0.6f, 0};
                game::draw_damage_cues(damage_cues, *net, world, chest, camera.yaw);
            }
            hit_feedback.draw(hud_draw, {size.x * 0.5f, size.y * 0.5f}, settings);
        }

        if (!scores_open && !in_menu && !showing_highlight && mode != Mode::Replay && !show_debug &&
            (!online || (!observing() && net->self_alive() && !net->buy_phase()))) {
            if (settings.hud.performance)
                game::draw_performance(settings, touch_enabled, online ? &*net : nullptr);
            game::fade_hud(hud_draw, hud_first, settings.hud.opacity);
        }

        // --- HUD ---------------------------------------------------------
        // Nothing here applies to a replay: there is no local player whose
        // health, ammo or score any of it could describe.
        if (!fly_mode && !in_menu && mode != Mode::Replay && !scores_open &&
            (!online || (net->self_alive() && !net->combat_frozen()))) {
            ImDrawList* overlay = ImGui::GetBackgroundDrawList();
            const ImVec2 center{ImGui::GetIO().DisplaySize.x * 0.5f,
                                ImGui::GetIO().DisplaySize.y * 0.5f};

            // Which weapon is actually raised. Online this is the predicted
            // loadout (M57), so a switch shows on the tick it is made.
            const std::uint8_t hud_slot = loadout.slot;
            const game::WeaponConfig& hud_weapon = arsenal.at(hud_slot);

            // Crosshair gap tracks the weapon's spread and opens up while
            // moving, so the reticle communicates actual accuracy.
            const float speed_frac =
                std::clamp(std::hypot(player.velocity.x, player.velocity.z) /
                               (movement.max_speed * movement.sprint_multiplier),
                           0.0f, 1.0f);
            // The gap tracks the cone the server will actually roll, so
            // raising the sights visibly tightens the reticle by the same
            // amount it tightens the shot.
            const float aimed_spread =
                game::effective_spread_degrees(hud_weapon, loadout.ads_fraction);
            const float gap = 4.0f + aimed_spread * 1.6f + speed_frac * 5.0f;

            // A weapon that more than halves the FOV is a scope, not a set of
            // iron sights, and gets a scope's reticle instead of the hip-fire
            // one. The two cross-fade on ads_fraction so neither is ever
            // drawn on top of the other.
            const float scope = hud_weapon.ads_fov_scale <= 0.5f ? loadout.ads_fraction : 0.0f;
            const auto reticle_alpha = [](float a) {
                return static_cast<int>(std::clamp(a, 0.0f, 1.0f) * 255.0f);
            };

            if (!hardcore)
                game::ui::draw_reticle(
                    *overlay, center, gap,
                    1.0f - (view_parts.optic == game::Attachment::RedDot ? view_ads : scope),
                    settings);

            if (scope > 0.0f) {
                const ImVec2 display = ImGui::GetIO().DisplaySize;
                const float radius = std::min(display.x, display.y) * 0.42f;
                // Heavy ring plus hairlines out to the edges. Cheap, and it
                // reads as an optic without pretending to be real vignetting
                // -- which would need a shader pass, and this draws over the
                // already-resolved frame.
                overlay->AddCircle(center, radius,
                                   IM_COL32(10, 10, 12, reticle_alpha(0.92f * scope)), 96,
                                   std::max(6.0f, radius * 0.06f));
                const ImU32 hair = IM_COL32(20, 22, 20, reticle_alpha(0.85f * scope));
                overlay->AddLine({center.x - radius, center.y}, {center.x - gap * 1.5f, center.y},
                                 hair, 1.5f);
                overlay->AddLine({center.x + gap * 1.5f, center.y}, {center.x + radius, center.y},
                                 hair, 1.5f);
                overlay->AddLine({center.x, center.y - radius}, {center.x, center.y - gap * 1.5f},
                                 hair, 1.5f);
                overlay->AddLine({center.x, center.y + gap * 1.5f}, {center.x, center.y + radius},
                                 hair, 1.5f);
                overlay->AddCircleFilled(center, 1.6f, IM_COL32(230, 40, 40, reticle_alpha(scope)),
                                         12);
            }

            const int inventory_first = overlay->VtxBuffer.Size;
            // Floating damage numbers, projected from world space.
            if (!hardcore) {
                const glm::mat4 view_proj = camera.view_projection();
                for (const DamageNumber& number : damage_numbers) {
                    const glm::vec4 clip = view_proj * glm::vec4(number.world, 1.0f);
                    if (clip.w <= 0.0f) {
                        continue;  // behind the camera
                    }
                    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
                    const ImVec2 screen{
                        (ndc.x * 0.5f + 0.5f) * ImGui::GetIO().DisplaySize.x,
                        (1.0f - (ndc.y * 0.5f + 0.5f)) * ImGui::GetIO().DisplaySize.y};
                    const float fade = std::clamp(number.ttl / 1.1f, 0.0f, 1.0f);
                    char text[16];
                    std::snprintf(text, sizeof(text), "%.0f", number.amount);
                    overlay->AddText(nullptr, 20.0f, {screen.x + 1.0f, screen.y + 1.0f},
                                     IM_COL32(0, 0, 0, static_cast<int>(180 * fade)), text);
                    overlay->AddText(nullptr, 20.0f, screen,
                                     IM_COL32(255, 220, 90, static_cast<int>(255 * fade)), text);
                }

                game::GrenadeHud grenades;
                if (online) {
                    grenades = game::GrenadeHud::match(net->rules().grenades, net->fixed_loadout(),
                                                       net->self_grenades(), net->self_cooking(),
                                                       net->self_tactical());
                } else if (tutorial && tutorial->lesson == game::Lesson::Frag) {
                    grenades = game::GrenadeHud::lesson(training_frag.grenade.has_value());
                }
                grenades.controller = pad_view || pad.active;
                grenades.touch = touch_enabled;
                game::draw_player_hud(player, loadout, arsenal, online ? &*net : nullptr, kills,
                                      deaths, tutorial.has_value(), settings, player_hotbar(),
                                      grenades);
                game::fade_hud(*overlay, inventory_first, settings.hud.opacity);
            }
            if (tutorial)
                game::draw_tutorial(
                    *tutorial, camera, settings, player, loadout, arsenal, touch_enabled,
                    pad_view || pad.active ||
                        (tutorial->lesson == game::Lesson::Look && input.gamepad_connected()));
        }
#if defined(__EMSCRIPTEN__)
        const bool offer_mouse =
            !touch_enabled && !in_menu && !show_debug && !chat_open && !scores_open &&
            !showing_highlight && !args.horde_benchmark && !args.frame_study &&
            (mode == Mode::Offline ||
             (online &&
              (observing() ? spectator.free() : (net->self_alive() && !net->combat_frozen()))));
        fps_set_mouse_capture(offer_mouse);
#else
        // ImGui and the menu artwork already use display-encoded colors.
        glDisable(GL_FRAMEBUFFER_SRGB);
#endif
        if (online && !in_menu && !showing_highlight) {
            if (!observing() && !scores_open && game::can_ping(*net))
                game::draw_ping_wheel(ping_wheel);
            if (!net->paused())
                game::draw_flash(net->flash_strength());
        }
        if (touch_enabled && !in_menu && !showing_highlight && !fly_mode && !chat_open &&
            mode != Mode::Replay) {
            if (online && (observing() || net->paused() || scores_open)) {
                if (touch_menu.radius > 0)
                    game::draw_touch_button(
                        *ImGui::GetForegroundDrawList(), game::TouchButton::Menu,
                        {touch_menu.center.x, touch_menu.center.y}, touch_menu.radius, false);
            } else {
                game::draw_touch_hud(touch);
            }
        }
        if (online && !local.active() && !in_menu)
            game::draw_library_feedback(*net);
        if (online && !local.active())
            game::draw_moderation_feedback(net->moderation(), in_menu);
        if (online && !in_menu && !chat_open)
            match_audio.draw_caption(!scores_open && net->buy_phase() && net->self_alive());
        imgui->end_frame();
        if (exit_results)
            leave_session();
#if !defined(__EMSCRIPTEN__)
        glEnable(GL_FRAMEBUFFER_SRGB);
#endif

        const bool last_frame = (args.run_seconds && clock.elapsed() >= *args.run_seconds) ||
                                (studying && study.final_frame());

#if !defined(__EMSCRIPTEN__)
        // Grab the finished frame from the back buffer before it is swapped
        // out; after the swap its contents are undefined.
        //
        // --screenshot-at moves the capture off the final frame, which is the
        // only frame --screenshot could ever reach. A transition -- sights
        // rising, a map rotating, a weapon coming up -- is over long before a
        // run ends, so the evidence for one could not be captured at all.
        //
        // "First frame at or after S", not "the frame at S", and it waits for
        // a non-degenerate framebuffer for the same reason the web smoke
        // signature does: capturing into a 0-high drawable reports a broken
        // client that is in fact about to come up fine.
        if (first_frame_elapsed < 0.0) {
            first_frame_elapsed = clock.elapsed();
        }
        const double render_seconds = clock.elapsed() - first_frame_elapsed;
        if (tutorial && args.tutorial_capture)
            walkthrough.save(*args.tutorial_capture, *tutorial, window->width_px(),
                             window->height_px());
        if (args.results_capture && results_phase() && !showing_highlight && net->summary())
            results_seconds += dt;
        // Consecutive back buffers from a single fight catch one-frame
        // glitches. Never charge the readbacks to a timing run.
        if (args.screenshot_burst && burst_frame < 8 && render_seconds >= *args.screenshot_at &&
            window->width_px() > 0 && window->height_px() > 0) {
            eng::save_framebuffer_png(std::format("{}-{}.png", *args.screenshot_burst, burst_frame),
                                      window->width_px(), window->height_px());
            ++burst_frame;
        }
        const bool screenshot_due =
            args.screenshot && !screenshot_written &&
            (args.results_capture
                 ? results_seconds >= 1.8
                 : (args.screenshot_at ? render_seconds >= *args.screenshot_at &&
                                             window->width_px() > 0 && window->height_px() > 0
                                       : last_frame));
        if (screenshot_due) {
            eng::save_framebuffer_png(*args.screenshot, window->width_px(), window->height_px());
            screenshot_written = true;
            if (args.screenshot_at) {
                eng::log::info(
                    "Screenshot written {:.3f} s into rendering (--screenshot-at {:.3f})",
                    render_seconds, *args.screenshot_at);
            }
        }
#else
        const char* screen = args.horde_benchmark                 ? "horde"
                             : mode == Mode::Editor               ? "editor"
                             : mode == Mode::Menu || session_menu ? menu.page_name(session_menu)
                             : connecting()                       ? "connecting"
                             : scores_open                        ? "scoreboard"
                             : chat_open                          ? "chat"
                             : online                             ? "match"
                             : tutorial                           ? "tutorial"
                             : mode == Mode::Offline              ? "practice"
                                                                  : "replay";
        fps_publish_smoke(web_frames, clock.elapsed(), web_distinct_colors, web_mean_luma, screen);
#endif

        window->swap();
        if (studying && study.present(clock.elapsed(), draw_calls))
            eng::log::info("FrameStudy {}", study.report(window->width_px(), window->height_px()));
        if (args.horde_benchmark) {
            ++horde_frames;
            if (horde_frames == 1) {
                const auto count =
                    args.zombie_baseline ? zombie_figures.size() : zombie_renderer->size();
                eng::log::info("Horde {} actors={}",
                               args.zombie_baseline ? "baseline" : "instanced", count);
                if (count != game::kMaxZombieViews)
                    eng::log::error("Incomplete horde benchmark");
            }
#if !defined(__EMSCRIPTEN__)
            constexpr unsigned warmup = 12;
            if (horde_frames == warmup)
                horde_start = clock.elapsed();
            if (last_frame && horde_frames > warmup)
                eng::log::info("Horde {} frames, {:.2f} ms/frame", horde_frames - warmup,
                               1000.0 * (clock.elapsed() - horde_start) / (horde_frames - warmup));
#endif
        }

#if defined(ENG_ENABLE_ASSERTS)
        eng::check_gl_errors("frame end");
#endif

        if (last_frame) {
            eng::log::info("--run-seconds elapsed; quitting (pos=({:.2f},{:.2f},{:.2f}))",
                           player.position.x, player.position.y, player.position.z);
            running = false;
        }
    };

#if defined(__EMSCRIPTEN__)
    // Browser drives frames; the call never returns and keeps main()'s stack
    // (and thus `frame`'s captures) alive. fps=0 -> requestAnimationFrame.
    static std::function<void()> web_frame = frame;
    emscripten_set_main_loop([] { web_frame(); }, 0, 1);
    (void)running;
#else
    while (running) {
        frame();
    }

    if (!args.frame_study && mode != Mode::MapPreview) {
        settings.name = menu_name[0] != '\0' ? menu_name : settings.name;
        settings.last_ip = menu_ip[0] != '\0' ? menu_ip : settings.last_ip;
        game::save_settings(settings);
    }
#endif
    eng::log::info("FPS client shutting down cleanly");
    return 0;
}
