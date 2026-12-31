#include "game/client/surf_ghost_renderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "engine/rendering/gl.h"
#include "engine/rendering/joint_texture.h"
#include "game/client/character_mesh.h"
#include "game/client/surf_records.h"
#include "game/shared/map_chunks.h"
#include "game/shared/move_config.h"
#include "game/shared/player_movement.h"
#include "game/shared/surf_ghost.h"

namespace game {
namespace {

constexpr auto kVertex = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
uniform mat4 u_model;
uniform mat4 u_view_projection;
out vec3 v_world;
out vec3 v_normal;
out float v_height;
void main() {
    mat4 skin = skin_matrix();
    vec4 local = skin * vec4(a_position, 1.0);
    vec4 world = u_model * local;
    v_world = world.xyz;
    v_normal = mat3(u_model) * (mat3(skin) * a_normal);
    v_height = local.y;
    gl_Position = u_view_projection * world;
}
)";

// The moving band follows the rider, even on a long drop. The bright
// edge keeps the silhouette distinct from both bank colours and green pads.
constexpr auto kFragment = R"(
in vec3 v_world;
in vec3 v_normal;
in float v_height;
uniform vec3 u_camera;
uniform float u_time;
uniform float u_fade;
out vec4 frag_color;
void main() {
    if (!gl_FrontFacing) discard;
    vec3 eye = normalize(u_camera - v_world);
    float rim = 1.0 - abs(dot(normalize(v_normal), eye));
    float band = 1.0 - smoothstep(0.0, 0.06, abs(fract(v_height * 0.5 - u_time * 0.6) - 0.5));
    vec3 violet = vec3(0.56, 0.09, 1.4);
    vec3 light = vec3(2.0, 0.9, 2.8);
    float glow = max(rim * rim, 0.6 * band);
    frag_color = vec4(mix(violet, light, glow), u_fade * (0.40 + 0.42 * glow));
}
)";

float visibility(glm::vec3 feet, glm::vec3 camera, glm::vec3 rider) {
    // Measure to the entire body so the camera can pass through safely
    // even while crouching or when looking up at a crossing flight path.
    auto nearest = feet;
    nearest.y += std::clamp(camera.y - feet.y, 0.0f, kSurfMove.stand_height);
    const auto separation = std::min(glm::distance(camera, nearest), glm::distance(rider, feet));
    return glm::smoothstep(0.7f, 2.0f, separation);
}

}  // namespace

SurfGhostRenderer::SurfGhostRenderer(eng::Shader shader) : shader_(std::move(shader)) {
    matrices_.reserve(kMaxCharacterJoints);
}

std::optional<SurfGhostRenderer> SurfGhostRenderer::create(std::string_view skinning) {
    auto shader = eng::Shader::create("surf_ghost", std::string{skinning} + kVertex, kFragment);
    if (!shader)
        return std::nullopt;
    return SurfGhostRenderer{std::move(*shader)};
}

int SurfGhostRenderer::draw(const SurfRecords& records, std::uint32_t elapsed_ticks, float alpha,
                            const glm::mat4& view_projection, glm::vec3 camera, glm::vec3 rider,
                            const CharacterMesh& mesh, CharacterAnimator& animator,
                            const eng::JointTexture& joints) {
    const auto pose = records.sample(alpha);
    if (!pose) {
        last_tick_ = -1.0f;
        return 0;
    }
    const auto feet = pose->position;
    const float fade = visibility(feet, camera, rider);
    if (fade == 0.0f ||
        !in_view(view_projection, {feet - glm::vec3{1, 0.5f, 1}, feet + glm::vec3{1, 2.2f, 1}}))
        return 0;

    // Infer a visual stride from adjacent recorded positions. Running the
    // animation on race time also freezes the rig and the band on pause.
    const float tick = static_cast<float>(elapsed_ticks) - 1.0f + alpha;
    const auto previous = sample_surf_ghost(*records.best(), std::max(0.0f, tick - 1.0f));
    const auto velocity = previous ? (feet - previous->position) / kTickSeconds : glm::vec3{};
    const bool grounded = std::abs(velocity.y) < 0.6f;
    const bool sprint = grounded && glm::length(velocity) > kSurfMove.max_speed;
    const CharacterMotion motion{.position = feet,
                                 .velocity = velocity,
                                 .yaw = pose->yaw,
                                 .on_ground = grounded,
                                 .sprinting = sprint};
    float dt = (tick - last_tick_) * kTickSeconds;
    if (last_tick_ < 0.0f || dt < 0.0f || dt > 0.2f) {
        animation_ = {};
        dt = 0.2f;
    }
    last_tick_ = tick;
    update_character_animation(animation_, motion, kSurfMove.max_speed, dt);
    matrices_.clear();
    glm::mat4 hand{1.0f};
    animator(animation_, matrices_, hand);

    const auto model =
        glm::rotate(glm::translate(glm::mat4{1}, feet), -pose->yaw, glm::vec3{0, 1, 0});
    shader_.bind();
    shader_.set_mat4("u_view_projection", view_projection);
    shader_.set_mat4("u_model", model);
    shader_.set_vec3("u_camera", camera);
    shader_.set_float("u_time", tick * kTickSeconds);
    shader_.set_float("u_fade", fade);
    shader_.set_int("u_skinned", 1);
    shader_.set_int("u_joint_texture", 2);
    joints.upload_and_bind(matrices_, 2);

    // Reuse the untextured mesh draw. Test against opaque scene depth
    // without writing into it or hiding later glass and particle passes.
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    const int calls = mesh.depth();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    return calls;
}

}  // namespace game
