#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/rendering/light.h"
#include "engine/rendering/shader.h"

namespace game {

// Enable the comparison sampler even with the one-texel Off target.
// Per-cascade bias uses the tile resolution. PCF offsets use the whole atlas.
inline void bind_cascades(const eng::Shader& program, const eng::ShadowCascades& fit, int count,
                          int resolution) {
    constexpr std::array<std::string_view, 4> matrices{"u_sun_clip[0]", "u_sun_clip[1]",
                                                       "u_sun_clip[2]", "u_sun_clip[3]"};
    const float texel = count ? 1.0f / static_cast<float>(resolution) : 0.0f;
    glm::vec4 bias{0};
    for (int i = 0; i < count; ++i) {
        const auto index = static_cast<std::size_t>(i);
        program.set_mat4(matrices[index], fit.matrices[index]);
        bias[i] = eng::shadow_depth_scale(fit.matrices[index]) * (2.0f * texel);
    }
    program.set_vec4("u_shadow_bias", bias);
    program.set_vec4("u_splits", fit.splits);
    program.set_float("u_shadow_texel", texel);
    program.set_int("u_cascades", count);
    program.set_int("u_shadow_map", 1);
}

// Both presets rely on LINEAR comparison sampling in eng::ShadowMap.
inline constexpr std::string_view kShadowFilterGlsl = R"(
uniform sampler2DShadow u_shadow_map;
uniform mat4 u_sun_clip[4];
uniform vec4 u_splits;
uniform vec4 u_shadow_bias;
uniform int u_cascades;
uniform float u_shadow_texel;   // 1 / resolution, zero disables shadows


float shadow_row(vec3 x, vec3 weights, float y, float depth) {
    return dot(weights, vec3(texture(u_shadow_map, vec3(x.x, y, depth)),
                             texture(u_shadow_map, vec3(x.y, y, depth)),
                             texture(u_shadow_map, vec3(x.z, y, depth))));
}

float filter_cascade(int layer, vec3 world_pos, float slope) {
    // Orthographic projection, so w is always 1.
    vec3 proj = (u_sun_clip[layer] * vec4(world_pos, 1.0)).xyz * 0.5 + 0.5;
    if (any(lessThan(proj, vec3(0.0))) || any(greaterThan(proj, vec3(1.0)))) {
        return 1.0;
    }

    // Bias in texels of the fitted map. The wider filter reaches farther
    // along sloped receivers, so allow a little more depth variation.
    bool high_quality = u_cascades == 4;
    float bias = (0.5 + 2.0 * slope) * (high_quality ? 1.5 : 1.0);
    float depth = proj.z - bias * u_shadow_bias[layer];
    // Keep all six bilinear texel centres within this tile, including
    // the half-texel footprint of the outside comparison.
    vec2 origin = vec2(float(layer % 2), float(layer / 2)) * 0.5;
    vec2 edge = vec2((high_quality ? 3.5 : 1.5) * u_shadow_texel);
    proj.xy = origin + clamp(proj.xy * 0.5, edge, vec2(0.5) - edge);
    if (!high_quality) {
        // Four taps in a fixed rotated square soften axis-aligned steps.
        vec2 a = vec2(0.5, 0.25) * u_shadow_texel;
        vec2 b = vec2(-a.y, a.x);
        return 0.25 * (texture(u_shadow_map, vec3(proj.xy - a, depth)) +
                       texture(u_shadow_map, vec3(proj.xy + a, depth)) +
                       texture(u_shadow_map, vec3(proj.xy - b, depth)) +
                       texture(u_shadow_map, vec3(proj.xy + b, depth)));
    }

    // A separable [1 2 2 2 1] kernel in nine hardware lookups. Between
    // texel centres its six weights are [1-t, 2-t, 2, 2, 1+t, t].
    // Each adjacent pair is one bilinear sample at its weighted centre.
    vec2 t = fract(proj.xy / u_shadow_texel - 0.5);
    vec2 base = proj.xy - t * u_shadow_texel;
    vec2 left = 3.0 - 2.0 * t;
    vec2 right = 1.0 + 2.0 * t;
    vec2 lo = base + ((2.0 - t) / left - 2.0) * u_shadow_texel;
    vec2 mid = base + 0.5 * u_shadow_texel;
    vec2 hi = base + (2.0 + t / right) * u_shadow_texel;
    vec3 x = vec3(lo.x, mid.x, hi.x);
    vec3 weights = vec3(left.x, 4.0, right.x);
    return (left.y * shadow_row(x, weights, lo.y, depth) +
               4.0 * shadow_row(x, weights, mid.y, depth) +
           right.y * shadow_row(x, weights, hi.y, depth)) / 64.0;
}

float sun_visibility(vec3 world_pos, vec3 normal, vec3 to_light, float radius) {
    if (u_cascades == 0) return 1.0;
    int layer = radius < u_splits.x ? 0 : 1;
    if (u_cascades == 4 && radius >= u_splits.y)
        layer = radius < u_splits.z ? 2 : 3;
    float slope = clamp(1.0 - dot(normal, to_light), 0.0, 1.0);
    float current = filter_cascade(layer, world_pos, slope);
    // Camera-centred shells are unchanged by a turn in place.
    float end_radius = u_splits[layer];
    if (layer + 1 == u_cascades || radius <= 0.9 * end_radius)
        return current;
    float next_value = filter_cascade(layer + 1, world_pos, slope);
    return mix(current, next_value, smoothstep(0.9 * end_radius, end_radius, radius));
}
)";

}  // namespace game
