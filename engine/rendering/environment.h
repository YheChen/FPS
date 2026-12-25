#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

#include "engine/rendering/sky.h"

namespace eng {

// The sky gradient is rotationally symmetric around up. Its diffuse
// convolution therefore needs only the m=0 harmonic of each of three
// bands. Columns multiply 1, y and (3y^2 - 1)/2, where y is normal.y.
struct SkyEnvironment {
    glm::mat3 diffuse{0.0f};

    // One horizontal profile per roughness. RGB stores sky radiance
    // divided by peak, indexed by reflected elevation. A stores the
    // solar halo, indexed by angular distance to the sun. These axes
    // rotate independently so even a small halo gets enough samples.
    static constexpr std::size_t width = 129;
    static constexpr std::size_t levels = 9;
    glm::vec3 peak{};
    std::array<std::uint8_t, width * levels * 4> pixels{};
};

SkyEnvironment bake_sky_environment(const Sky::Params& sky);

}  // namespace eng
