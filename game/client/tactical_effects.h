#pragma once

#include <imgui.h>
#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "engine/rendering/gl.h"
#include "engine/rendering/shader.h"
#include "game/shared/grenade.h"

namespace game {

// Draw into the world depth buffer before particles and the viewmodel. Every
// ray intersecting the server's sphere is opaque. A soft, turbulent fringe
// extends a little beyond it. With the eye inside, every ray starts in smoke.
class SmokeRenderer {
public:
    SmokeRenderer() : shader_(eng::Shader::create("smoke", vertex, fragment)) {
        glGenVertexArrays(1, &vao_);
    }
    ~SmokeRenderer() { glDeleteVertexArrays(1, &vao_); }
    SmokeRenderer(const SmokeRenderer&) = delete;
    SmokeRenderer& operator=(const SmokeRenderer&) = delete;

    bool ready() const { return shader_.has_value() && vao_ != 0; }

    int draw(std::span<const SmokeCloud> clouds, std::uint32_t tick,
             const glm::mat4& view_projection, glm::vec3 eye, float seconds) const {
        if (clouds.empty())
            return 0;

        shader_->bind();
        shader_->set_mat4("u_vp", view_projection);
        shader_->set_mat4("u_inverse", glm::inverse(view_projection));
        shader_->set_vec3("u_eye", eye);
        shader_->set_float("u_time", seconds);
        glBindVertexArray(vao_);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        int count = 0;
        for (const auto& cloud : clouds) {
            const float radius = smoke_radius(cloud, tick);
            if (radius <= 0)
                continue;
            shader_->set_vec3("u_center", cloud.position);
            shader_->set_float("u_radius", radius);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            ++count;
        }
        glDisable(GL_BLEND);
        glBindVertexArray(0);
        return count;
    }

private:
    std::optional<eng::Shader> shader_;
    std::uint32_t vao_ = 0;

    static constexpr std::string_view vertex = R"(
uniform mat4 u_inverse;
uniform vec3 u_eye;
out vec3 v_ray;
void main() {
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 1.0, 1.0);
    vec4 farPoint = u_inverse * gl_Position;
    v_ray = farPoint.xyz / farPoint.w - u_eye;
}
)";

    static constexpr std::string_view fragment = R"(
in vec3 v_ray;
uniform mat4 u_vp;
uniform vec3 u_eye;
uniform vec3 u_center;
uniform float u_radius;
uniform float u_time;
out vec4 o_color;

float hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

float cloudNoise(vec3 p) {
    vec3 i = floor(p);
    vec3 t = fract(p);
    t = t*t*(3.0-2.0*t);
    vec3 x = vec3(1,0,0), y = vec3(0,1,0), z = vec3(0,0,1);
    return mix(mix(mix(hash(i), hash(i+x), t.x),
                   mix(hash(i+y), hash(i+x+y), t.x), t.y),
               mix(mix(hash(i+z), hash(i+x+z), t.x),
                   mix(hash(i+y+z), hash(i+x+y+z), t.x), t.y), t.z);
}

void main() {
    vec3 ray = normalize(v_ray);
    vec3 offset = u_center - u_eye;
    float along = dot(ray, offset);
    float radial = length(offset - ray * max(0.0, along)) / u_radius;
    if (radial >= 1.09) discard;

    // The nearer intersection supplies true surface depth. A wall or a
    // player closer than that point still shows in front of the cloud.
    float chord = sqrt(max(0.0, u_radius*u_radius - dot(offset, offset) + along*along));
    float entry = max(0.0, along - chord);
    vec4 clip = u_vp * vec4(u_eye + ray * entry, 1.0);
    gl_FragDepth = clip.w > 0.0 ? max(0.0, 0.5 + 0.5 * clip.z / clip.w) : 0.0;

    vec3 p = ray * (entry + 0.75) - offset - vec3(0.07,0.22,0.03)*u_time;
    float billow = 0.55 * cloudNoise(p * 0.85) + 0.28 * cloudNoise(p * 2.4)
                 + 0.12 * cloudNoise(p * 5.6) + 0.05 * cloudNoise(p * 13.0);
    float alpha = 1.0 - smoothstep(1.0, 1.01 + 0.08 * billow, radial);
    if (alpha <= 0.0) discard;
    float height = clamp(0.15 + (ray.y * entry - offset.y) / u_radius, 0.0, 1.0);
    vec3 haze = mix(vec3(0.085,0.095,0.11), vec3(0.36,0.38,0.39), billow);
    o_color = vec4(haze * (0.7 + 0.6 * height), alpha);
}
)";
};

inline void draw_flash(float strength) {
    if (strength > 0) {
        ImGui::GetForegroundDrawList()->AddRectFilled(
            {0, 0}, ImGui::GetIO().DisplaySize,
            IM_COL32(255, 255, 255, static_cast<int>(255.0f * strength)));
    }
}

}  // namespace game
