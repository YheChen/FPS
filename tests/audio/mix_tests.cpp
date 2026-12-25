#include "engine/audio/mix.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace {

using Catch::Approx;

TEST_CASE("The final limiter catches a single over and keeps left and right linked",
          "[audio][mix]") {
    eng::MixLimiter limiter;
    std::array<float, 8> samples{0.75f, -0.4f, -3.0f, 1.5f, 0.5f, -0.5f, -2.0f, 4.0f};
    limiter.process(samples, 2, 48000);
    CHECK(samples[0] == 0.75f);
    CHECK(samples[1] == -0.4f);
    CHECK(samples[2] == Approx(-0.98f));
    CHECK(samples[3] == Approx(0.49f));
    CHECK(samples[4] > 0.0f);
    CHECK(samples[4] < 0.2f);
    CHECK(samples[5] == -samples[4]);
    CHECK(samples[6] == Approx(-0.49f));
    CHECK(samples[7] == Approx(0.98f));
}

TEST_CASE("Limiter release follows real time and survives mixer block boundaries", "[audio][mix]") {
    std::array<float, 4801> levels{};
    levels.fill(0.5f);
    levels.front() = 1.96f;
    auto split = levels;
    auto slower = levels;
    eng::MixLimiter whole;
    eng::MixLimiter parts;
    eng::MixLimiter reduced_rate;
    whole.process(levels, 1, 48000);
    parts.process(std::span{split}.first(512), 1, 48000);
    parts.process(std::span{split}.subspan(512), 1, 48000);
    reduced_rate.process(slower, 1, 24000);
    CHECK(levels == split);
    CHECK(levels[4800] == Approx(slower[2400]).margin(0.0001f));
    CHECK(levels[4800] == Approx(0.5f - 0.25f * std::exp(-0.1f / 0.08f)).margin(0.0001f));
}

TEST_CASE("An invalid channel cannot poison the mix or its release envelope", "[audio][mix]") {
    eng::MixLimiter limiter;
    std::array<float, 4> levels{std::numeric_limits<float>::infinity(),
                                std::numeric_limits<float>::quiet_NaN(), 0.25f, 0.5f};
    limiter.process(levels, 2, 44100);
    CHECK(levels[0] == 0.0f);
    CHECK(levels[1] == 0.0f);
    CHECK(levels[2] == 0.25f);
    CHECK(levels[3] == 0.5f);
}

TEST_CASE("Music dips once for overlapping speech and recovers after a short pause",
          "[audio][mix]") {
    eng::MusicDuck duck;
    CHECK_FALSE(duck.update(false, false, 1.0f));
    const auto attack = duck.update(true, false, 0.01f);
    REQUIRE(attack);
    CHECK(attack->target == 0.28f);
    CHECK(attack->milliseconds == 25);
    CHECK_FALSE(duck.update(true, true, 0.5f));
    CHECK_FALSE(duck.update(false, true, 0.5f));
    CHECK_FALSE(duck.update(false, false, 0.09f));
    CHECK_FALSE(duck.update(false, true, 0.01f));
    CHECK_FALSE(duck.update(false, false, 0.1f));
    const auto release = duck.update(false, false, 0.03f);
    REQUIRE(release);
    CHECK(release->target == 1.0f);
    CHECK(release->milliseconds == 260);
    CHECK_FALSE(duck.update(false, false, 1.0f));
    REQUIRE(duck.update(false, true, 0.01f));
}

}  // namespace
