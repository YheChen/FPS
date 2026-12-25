#include "game/client/weapon_preview.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/gl.h"
#include "game/shared/cosmetics.h"

namespace game {
namespace {

constexpr int kWidth = 848;
constexpr int kHeight = 320;
constexpr float kAspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);

constexpr std::string_view kVertex = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
uniform mat4 u_projection;
uniform mat4 u_model;
uniform mat3 u_normal_matrix;
out vec3 v_normal;
out vec2 v_uv;
void main() {
    gl_Position = u_projection * u_model * vec4(a_position, 1.0);
    v_normal = u_normal_matrix * a_normal;
    v_uv = a_uv;
}
)";

// Use fixed lighting, independent of the current arena. ImGui draws in
// display space, so encode the linear atlas and skin colours here.
constexpr std::string_view kFragment = R"(
in vec3 v_normal;
in vec2 v_uv;
uniform sampler2D u_base_color;
uniform vec3 u_tint;
uniform vec3 u_emissive;
out vec4 frag_color;
void main() {
    vec3 normal = normalize(v_normal);
    vec3 base = texture(u_base_color, v_uv).rgb * u_tint;
    float key = max(dot(normal, normalize(vec3(-0.55, 0.85, 0.65))), 0.0);
    float rim = max(dot(normal, normalize(vec3(0.65, 0.8, -0.5))), 0.0);
    vec3 lit = base * (0.48 + 1.05 * key) + vec3(0.20, 0.28, 0.36) * rim + u_emissive;
    frag_color = vec4(pow(lit, vec3(1.0 / 2.2)), 1.0);
}
)";

// RenderTarget creation changes bindings even on failure. Always hand back
// the caller's framebuffer, viewport and draw state before ImGui submits.
struct PreviewPass {
    GLint draw_fbo{}, read_fbo{}, viewport[4]{}, program{}, vao{}, active{}, texture{};
    GLboolean depth = glIsEnabled(GL_DEPTH_TEST);

    PreviewPass() {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fbo);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fbo);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glEnable(GL_DEPTH_TEST);
    }
    ~PreviewPass() {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_fbo));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(read_fbo));
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glUseProgram(static_cast<GLuint>(program));
        glBindVertexArray(static_cast<GLuint>(vao));
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
        glActiveTexture(static_cast<GLenum>(active));
        if (!depth)
            glDisable(GL_DEPTH_TEST);
    }
};

}  // namespace

std::uint32_t WeaponPreview::draw(std::uint8_t slot, Attachments parts, std::uint8_t skin,
                                  float yaw) {
    if (slot >= weapons_.size() || !weapons_[slot].loaded() || skin > kCosmeticCount ||
        !valid_attachments(slot, parts) || !std::isfinite(yaw))
        return 0;

    const View view{slot, parts, skin, yaw};
    if (last_ == view)
        return target_->color_id();

    const PreviewPass pass;
    if (!initialized_) {
        initialized_ = true;
        shader_ = eng::Shader::create("weapon preview", kVertex, kFragment);
        target_ = eng::RenderTarget::create(kWidth, kHeight, false, true);
    }
    if (!shader_ || !target_)
        return 0;

    const auto& weapon = weapons_[slot];
    const auto bounds = attachments_.fitted_bounds(slot, parts, weapon.bounds);
    if (bounds.empty())
        return 0;

    // Frame the whole sweep around Y so a long suppressor stays in view
    // without the camera zooming in and out as the player turns the gun.
    constexpr float tilt = 0.09f;
    const auto size = bounds.extent();
    const float radius = 0.5f * glm::length(glm::vec2{size.x, size.z});
    const float half_height = 1.08f * std::max(radius / kAspect, 0.5f * size.y + tilt * radius);
    const float half_width = half_height * kAspect;
    const float depth = radius + half_height;
    const auto pitch = glm::rotate(glm::mat4{1.0f}, tilt, glm::vec3{1, 0, 0});
    const auto spin = glm::rotate(pitch, yaw - glm::half_pi<float>(), glm::vec3{0, 1, 0});
    const auto grip = glm::translate(spin, -bounds.center());

    target_->bind();
    constexpr GLfloat clear[4]{};
    constexpr GLfloat far_depth = 1.0f;
    glClearBufferfv(GL_COLOR, 0, clear);
    glClearBufferfv(GL_DEPTH, 0, &far_depth);
    shader_->bind();
    shader_->set_mat4("u_projection", glm::ortho(-half_width, half_width, -half_height, half_height,
                                                 -depth, depth));
    shader_->set_int("u_base_color", 0);
    shader_->set_vec3("u_emissive", glm::vec3{0.0f});
    weapon.texture(skin, white_).bind(0);
    for (const auto& part : weapon.parts) {
        const auto model = grip * part.local;
        shader_->set_mat4("u_model", model);
        shader_->set_mat3("u_normal_matrix", glm::mat3(glm::transpose(glm::inverse(model))));
        const auto& primitive = weapon.primitives[static_cast<std::size_t>(part.primitive)];
        shader_->set_vec3("u_tint", primitive.colors[skin]);
        primitive.gpu.draw();
    }
    white_.bind(0);
    attachments_.draw(*shader_, grip, slot, parts);
    last_ = view;
    return target_->color_id();
}

}  // namespace game
