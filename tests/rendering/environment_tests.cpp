#include "engine/rendering/environment.h"

#include <cstddef>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {

glm::vec3 diffuse(const eng::SkyEnvironment& env, float y) {
    return env.diffuse * glm::vec3{1.0f, y, 1.5f * y * y - 0.5f};
}

glm::vec3 sample(const eng::SkyEnvironment& env, std::size_t x, std::size_t row) {
    const auto i = 4 * (row * env.width + x);
    return env.peak * glm::vec3{env.pixels[i], env.pixels[i + 1], env.pixels[i + 2]} / 255.0f;
}

TEST_CASE("a uniform sky stays flat in the harmonics and at all roughnesses", "[environment]") {
    eng::Sky::Params sky;
    sky.horizon_color = sky.ground_color = sky.zenith_color = {0.25f, 0.0f, 1.5f};
    sky.sun_intensity = 0.0f;
    const auto env = eng::bake_sky_environment(sky);
    CHECK(glm::distance(env.diffuse[0], sky.horizon_color) < 1e-5f);
    CHECK(glm::length(env.diffuse[1]) < 1e-5f);
    CHECK(glm::length(env.diffuse[2]) < 1e-5f);
    for (std::size_t row = 0; row < env.levels; ++row) {
        for (std::size_t x = 0; x < env.width; ++x) {
            REQUIRE(glm::distance(sample(env, x, row), sky.horizon_color) < 1e-5f);
            REQUIRE(env.pixels[4 * (row * env.width + x) + 3] == 0);
        }
    }
}

TEST_CASE("the Lambert convolution looks up, across and down at a linear sky", "[environment]") {
    eng::Sky::Params sky;
    sky.horizon_color = sky.ground_color = glm::vec3{0.0f};
    sky.zenith_color = glm::vec3{1.0f};
    sky.horizon_falloff = 1.0f;
    sky.sun_intensity = 0.0f;
    const auto env = eng::bake_sky_environment(sky);
    // For radiance max(0,y) the cosine-weighted hemisphere integral
    // divided by pi is 2/3 at the zenith, 2/(3*pi) sideways, 0 below.
    CHECK(diffuse(env, 1.0f).x == Catch::Approx(2.0f / 3.0f).margin(0.01f));
    CHECK(diffuse(env, 0.0f).x == Catch::Approx(0.2122f).margin(0.01f));
    CHECK(diffuse(env, -1.0f).x == Catch::Approx(0.0f).margin(0.01f));
    CHECK(sample(env, env.width - 1, 0).x == Catch::Approx(1.0f));
    CHECK(sample(env, env.width - 1, env.levels - 1).x == Catch::Approx(2.0f / 3.0f).margin(0.01f));
}

TEST_CASE("sharp reflections preserve the horizon and a rough surface spreads the halo",
          "[environment]") {
    eng::Sky::Params sky;
    const auto env = eng::bake_sky_environment(sky);
    const auto middle = env.width / 2;
    CHECK(glm::distance(sample(env, 0, 0), sky.ground_color) < 0.004f);
    CHECK(glm::distance(sample(env, middle, 0), sky.horizon_color) < 0.004f);
    CHECK(glm::distance(sample(env, env.width - 1, 0), sky.zenith_color) < 0.004f);
    CHECK(sample(env, middle, env.levels - 1).r < sky.horizon_color.r);
    const std::size_t halfway = 4 * env.width * (env.levels / 2);
    CHECK(env.pixels[3] == 255);
    CHECK(env.pixels[halfway + 3] < env.pixels[3]);
    // At chord length 1/4 (~14 degrees), a hard surface scarcely sees the halo.
    const auto offset = 4 * (env.width / 8) + 3;
    CHECK(env.pixels[halfway + offset] > env.pixels[offset]);
    for (std::size_t row = 0; row < env.levels; ++row) {
        for (std::size_t x = 1; x < env.width; ++x) {
            const auto i = 4 * (row * env.width + x) + 3;
            REQUIRE(env.pixels[i] <= env.pixels[i - 4]);
        }
    }
}

}  // namespace
