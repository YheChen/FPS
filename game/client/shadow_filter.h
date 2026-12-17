#pragma once

#include <string_view>

namespace game {

// Both presets rely on LINEAR comparison sampling in eng::ShadowMap.
inline constexpr std::string_view kShadowFilterGlsl = R"(
uniform sampler2DShadow u_shadow_map;
uniform mat4 u_light_view_projection;
uniform float u_shadow_texel;   // 1 / resolution, zero disables shadows
uniform float u_shadow_depth_scale;
uniform bool u_soft_shadows;

float shadow_row(vec3 x, vec3 weights, float y, float depth) {
    return dot(weights, vec3(texture(u_shadow_map, vec3(x.x, y, depth)),
                             texture(u_shadow_map, vec3(x.y, y, depth)),
                             texture(u_shadow_map, vec3(x.z, y, depth))));
}

float sun_visibility(vec3 world_pos, vec3 normal, vec3 to_light) {
    if (u_shadow_texel == 0.0) {
        return 1.0;
    }
    // Orthographic projection, so w is always 1.
    vec3 proj = (u_light_view_projection * vec4(world_pos, 1.0)).xyz * 0.5 + 0.5;
    if (any(lessThan(proj, vec3(0.0))) || any(greaterThan(proj, vec3(1.0)))) {
        return 1.0;
    }

    // Bias in texels of the fitted map. The wider filter reaches farther
    // along sloped receivers, so allow a little more depth variation.
    float slope = clamp(1.0 - dot(normal, to_light), 0.0, 1.0);
    float bias = (0.5 + 2.0 * slope) * (u_soft_shadows ? 1.5 : 1.0);
    float depth = proj.z - bias * u_shadow_texel * u_shadow_depth_scale;
    if (!u_soft_shadows) {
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
)";

}  // namespace game
