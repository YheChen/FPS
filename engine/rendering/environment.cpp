#include "engine/rendering/environment.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace eng {
namespace {

// Match the procedural background. The directional light already supplies
// the solar disc for both diffuse lighting and the sharp specular lobe.
glm::vec3 sky_gradient(const Sky::Params& sky, float y) {
    const float t = std::pow(std::clamp(y, 0.0f, 1.0f), sky.horizon_falloff);
    const auto above = glm::mix(sky.horizon_color, sky.zenith_color, t);
    return glm::mix(above, sky.ground_color, std::clamp(-8.0f * y, 0.0f, 1.0f));
}

glm::mat3 diffuse_harmonics(const Sky::Params& sky) {
    // A ring at fixed y has area 2*pi*dy. Integrate over y with Simpson's
    // rule, then apply the cosine convolution factors 1, 2/3 and 1/4.
    constexpr int intervals = 512;
    glm::mat3 bands{0.0f};
    for (int i = 0; i <= intervals; ++i) {
        const float y = 2.0f * static_cast<float>(i) / intervals - 1.0f;
        const float weight = i == 0 || i == intervals ? 1.0f : (i % 2 ? 4.0f : 2.0f);
        const auto value = sky_gradient(sky, y) * weight;
        bands[0] += value;
        bands[1] += value * (2.0f * y);
        bands[2] += value * (1.25f * (1.5f * y * y - 0.5f));
    }
    return bands / (3.0f * intervals);
}

struct ReflectionRay {
    float axial;
    float radial;
};

// Sample a GGX half-vector around the reflection axis with V=N. Only
// rays above the local tangent plane contribute, so truncate the inverse
// CDF at N.H = sqrt(1/2). Reuse the same directions for every texel on
// this row. One radial component suffices by rotational symmetry.
auto reflection_rays(float roughness) {
    std::array<ReflectionRay, 256> rays{};
    const float a = roughness * roughness;
    const float limit = 1.0f / (1.0f + a * a);
    for (std::size_t i = 0; i < rays.size(); ++i) {
        const float u = (static_cast<float>(i) + 0.5f) * limit / static_cast<float>(rays.size());
        const float nh2 = (1.0f - u) / (1.0f + (a * a - 1.0f) * u);
        const float axial = 2.0f * nh2 - 1.0f;
        constexpr float golden_angle =
            2.0f * std::numbers::pi_v<float> * (2.0f - std::numbers::phi_v<float>);
        rays[i] = {axial, std::sqrt(std::max(0.0f, 1.0f - axial * axial)) *
                              std::cos(static_cast<float>(i) * golden_angle)};
    }
    return rays;
}

std::uint8_t quantize(float value) {
    return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

}  // namespace

SkyEnvironment bake_sky_environment(const Sky::Params& sky) {
    SkyEnvironment result;
    result.diffuse = diffuse_harmonics(sky);
    result.peak = glm::max(glm::max(sky.horizon_color, sky.zenith_color), sky.ground_color);
    const auto scale = glm::max(result.peak, glm::vec3{1e-6f});
    const bool halo =
        sky.sun_intensity > 0.0f && sky.halo_intensity > 0.0f && sky.sun_color != glm::vec3{0.0f};
    for (std::size_t row = 0; row < result.levels; ++row) {
        const auto rays = reflection_rays(static_cast<float>(row) / (result.levels - 1));
        std::uint8_t previous_halo = 255;
        for (std::size_t x = 0; x < result.width; ++x) {
            const float u = static_cast<float>(x) / (result.width - 1);
            const float y = 2.0f * u - 1.0f;
            const float horizontal = std::sqrt(std::max(0.0f, 1.0f - y * y));
            // Use chord distance for more samples close to the sun.
            const float mu = 1.0f - 2.0f * u * u;
            const float side = std::sqrt(std::max(0.0f, 1.0f - mu * mu));
            glm::vec3 sky_sum{};
            float halo_sum = 0.0f;
            float weight = 0.0f;
            for (const auto ray : rays) {
                const auto color = sky_gradient(sky, ray.axial * y + ray.radial * horizontal);
                const float cosine = std::min(1.0f, ray.axial * mu + ray.radial * side);
                sky_sum += color * ray.axial;
                halo_sum += std::exp((cosine - 1.0f) * sky.halo_falloff) * ray.axial;
                weight += ray.axial;
            }
            const auto rgb = sky_sum / (weight * scale);
            const auto index = 4 * (row * result.width + x);
            result.pixels[index] = quantize(rgb.r);
            result.pixels[index + 1] = quantize(rgb.g);
            result.pixels[index + 2] = quantize(rgb.b);
            // Both lobes fall off away from the sun. Keep that property
            // despite sampling noise, which otherwise produces faint rings.
            const auto alpha = quantize(halo ? std::sqrt(halo_sum / weight) : 0.0f);
            previous_halo = std::min(previous_halo, alpha);
            result.pixels[index + 3] = previous_halo;
        }
    }
    return result;
}

}  // namespace eng
