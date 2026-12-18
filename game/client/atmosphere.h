#pragma once

#include <string_view>

namespace game {

// The map stores distances in metres and the two rates in inverse metres.
constexpr std::string_view kFogGlsl = R"(
uniform int u_fog_quality;
uniform vec3 u_fog_color;
uniform vec3 u_fog_params; // sea-level density, clear distance, height falloff

float height_density(float y) {
    return exp(-max(0.0, y) * u_fog_params.z);
}

vec3 apply_fog(vec3 color, vec3 eye, vec3 world) {
    if (u_fog_quality == 0) return color;
    float distance_m = length(world - eye);
    if (distance_m <= u_fog_params.y) return color;
    float start_y = mix(eye.y, world.y, u_fog_params.y / distance_m);
    // One midpoint estimate on low, Simpson's rule on high. Sampling the
    // segment avoids a hard band when the camera moves above a ledge.
    float density = height_density((start_y + world.y) * 0.5);
    if (u_fog_quality == 2) {
        density = (height_density(start_y) + 4.0 * density + height_density(world.y)) / 6.0;
    }
    float depth = (distance_m - u_fog_params.y) * u_fog_params.x * density;
    return mix(color, u_fog_color, min(0.48, 1.0 - exp(-depth)));
}
)";

}  // namespace game
