#pragma once

#include <string_view>

#include <glm/vec3.hpp>

namespace game {

// Distances in metres, extinction and vertical falloff in inverse metres.
// Keep the first few metres clear so nearby opponents retain full contrast.
struct Atmosphere {
    float density = 0.011f;
    float start = 6.0f;
    float falloff = 0.17f;
    glm::vec3 horizon{0.38f, 0.44f, 0.54f};
    glm::vec3 zenith{0.09f, 0.18f, 0.40f};
};

inline Atmosphere atmosphere_for(std::string_view path) {
    const auto name = path.substr(path.find_last_of('/') + 1);
    if (name == "arena02.glb")
        return {0.009f, 7.0f, 0.14f, {0.50f, 0.41f, 0.34f}, {0.16f, 0.21f, 0.36f}};
    if (name == "arena03.glb")
        return {0.007f, 9.0f, 0.12f, {0.35f, 0.44f, 0.48f}, {0.07f, 0.21f, 0.34f}};
    if (name == "arena04.glb")
        return {0.0045f, 12.0f, 0.10f, {0.46f, 0.44f, 0.51f}, {0.17f, 0.17f, 0.39f}};
    return {};
}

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
