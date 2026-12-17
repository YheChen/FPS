#include "engine/audio/occlusion.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"

namespace {

using Catch::Approx;

constexpr glm::vec3 kEars{0.0f, 1.6f, 0.0f};
constexpr glm::vec3 kStep{8.0f, 0.0f, 0.0f};

TEST_CASE("a wall blocks sound but the floor beneath a footstep does not", "[audio]") {
    eng::PhysicsWorld world;
    world.add_static_box({0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f});
    world.add_static_box({4.0f, 1.5f, 0.0f}, {0.1f, 1.5f, 1.5f});
    world.optimize();

    CHECK(eng::sound_blocked(world, kEars, kStep));
    CHECK_FALSE(eng::sound_blocked(world, kEars, {2.0f, 0.0f, 0.0f}));
    CHECK_FALSE(eng::sound_blocked(world, kEars, {8.0f, 0.0f, 8.0f}));
    CHECK_FALSE(eng::sound_blocked(world, kEars, kEars));
}

TEST_CASE("occlusion starts immediately and rechecks the ray at 10 Hz", "[audio]") {
    eng::PhysicsWorld world;
    world.add_static_box({4.0f, 1.5f, 0.0f}, {0.1f, 1.5f, 1.5f});
    world.optimize();
    eng::SoundOcclusion state;
    eng::update_occlusion(state, world, kEars, kStep, 0.0f);
    CHECK(state.amount == 1.0f);

    constexpr glm::vec3 near{6.0f, 1.6f, 0.0f};
    eng::update_occlusion(state, world, near, kStep, 0.09f);
    CHECK(state.amount == 1.0f);
    eng::update_occlusion(state, world, near, kStep, 0.02f);
    CHECK_FALSE(state.blocked);
    CHECK(state.amount > 0.0f);
    CHECK(state.amount < 1.0f);
    const float previous = state.amount;
    eng::update_occlusion(state, world, kEars, kStep, 0.02f);
    CHECK(state.amount < previous);
    eng::update_occlusion(state, world, kEars, kStep, 0.08f);
    CHECK(state.blocked);
    CHECK(state.amount > previous);
    CHECK(state.amount < 1.0f);
}

TEST_CASE("occlusion smoothing and attenuation are independent of render rate", "[audio]") {
    eng::PhysicsWorld world;
    eng::SoundOcclusion once{.blocked = true, .sampled = true};
    auto twice = once;
    eng::update_occlusion(once, world, kEars, kStep, 0.04f);
    eng::update_occlusion(twice, world, kEars, kStep, 0.02f);
    eng::update_occlusion(twice, world, kEars, kStep, 0.02f);
    CHECK(once.amount == Approx(twice.amount));
    CHECK(eng::occlusion_gain(0.0f) == 1.0f);
    CHECK(eng::occlusion_gain(once.amount) < 1.0f);
    CHECK(eng::occlusion_gain(once.amount) > eng::occlusion_gain(1.0f));
    CHECK(eng::occlusion_gain(1.0f) > 0.0f);
    const float cutoff = eng::occlusion_cutoff(once.amount, 48000.0f);
    CHECK(cutoff < eng::occlusion_cutoff(0.0f, 48000.0f));
    CHECK(cutoff > eng::occlusion_cutoff(1.0f, 48000.0f));
    CHECK(eng::occlusion_cutoff(0.0f, 32000.0f) < 16000.0f);
}

}  // namespace
