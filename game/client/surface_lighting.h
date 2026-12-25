#pragma once

#include <string_view>

namespace game {

// The map's sun and lamp strengths are calibrated for unit Lambert response.
// Express the Cook-Torrance BRDF in the same units (the pi terms cancel).
inline constexpr std::string_view kSurfaceLightingGlsl = R"(
uniform vec2 u_metallic_roughness;

vec3 direct_surface(vec3 n, vec3 v, vec3 l, vec3 albedo, float metal, float rough) {
    float nl = max(dot(n, l), 0.0);
    if (nl <= 0.0) return vec3(0.0);
    float nv = max(dot(n, v), 0.001);
    vec3 sum = l + v;
    vec3 h = sum * inversesqrt(max(dot(sum, sum), 1e-8));
    float nh = clamp(dot(n, h), 0.0, 1.0);
    float vh = clamp(dot(v, h), 0.0, 1.0);

    // Trowbridge-Reitz distribution with height-correlated Smith masking.
    float alpha = rough * rough;
    float a2 = alpha * alpha;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float ggx = a2 / max(d * d, 1e-8);
    float gv = nl * sqrt(nv * nv * (1.0 - a2) + a2);
    float gl = nv * sqrt(nl * nl * (1.0 - a2) + a2);
    float visibility = 0.5 / max(gv + gl, 1e-5);

    vec3 f0 = mix(vec3(0.04), albedo, metal);
    float f = 1.0 - vh;
    vec3 fresnel = f0 + (1.0 - f0) * (f * f * f * f * f);
    vec3 diffuse = (1.0 - fresnel) * (1.0 - metal) * albedo;
    return nl * (diffuse + fresnel * (ggx * visibility));
}
)";
}  // namespace game
