#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <string>
#include "game/client/frame_study.h"

TEST_CASE("Frame study omits warmup and probes and uses nearest-rank p95", "[render]") {
    game::FrameStudy study;
    double time = 0;
    for (std::size_t i = 0; i < study.kWarmup; ++i)
        CHECK_FALSE(study.present(time += 10, 700));
    for (std::size_t n = study.kSamples; n > 0; --n)
        CHECK_FALSE(study.present(time += static_cast<double>(n) * 0.001, 24));
    CHECK(study.profiling());
    const auto pose = study.seconds();
    for (std::size_t i = 0; i < study.kProbes; ++i) {
        const bool last = i + 1 == study.kProbes;
        CHECK(study.final_frame() == last);
        study.begin_probe(time);
        study.mark(game::FrameStudy::Pass::Shadow, time + 0.005);
        CHECK(study.present(time += 20, 900) == last);
    }
    CHECK(study.complete());
    CHECK(study.seconds() == pose);
    CHECK_FALSE(study.profiling());
    CHECK_FALSE(study.present(time + 10, 0));
    CHECK(std::abs(study.times().median - 36.5) < 0.00001);
    CHECK(std::abs(study.times().p95 - 69.0) < 0.00001);
    CHECK(study.report(1280, 720).contains("\"draws\":24.00"));
    CHECK(study.report(1280, 720).contains("\"shadow_ms\":5.000"));
}
