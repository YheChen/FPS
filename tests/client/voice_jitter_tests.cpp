#include "game/client/voice_jitter.h"

#include <cstdint>

#include <catch2/catch_test_macros.hpp>

namespace {
game::VoiceFrameMsg frame(std::uint16_t sequence) {
    return {1, sequence, {42}};
}

TEST_CASE("voice prebuffer reorders a burst and rejects late and duplicate frames", "[voice]") {
    game::VoiceJitter jitter;
    REQUIRE(jitter.push(frame(4), 0));
    CHECK_FALSE(jitter.push(frame(4), 0.01));
    CHECK(jitter.push(frame(3), 0.02));
    CHECK(jitter.push(frame(5), 0.04));
    CHECK_FALSE(jitter.pop(0.059));
    REQUIRE(jitter.pop(0.061).value().sequence == 3);
    CHECK_FALSE(jitter.push(frame(3), 0.07));
    CHECK_FALSE(jitter.pop(0.079));
    REQUIRE(jitter.pop(0.081).value().sequence == 4);
    REQUIRE(jitter.pop(0.101).value().sequence == 5);
    CHECK_FALSE(jitter.pop(0.14));
}

TEST_CASE("voice conceals only known holes across sequence wrap", "[voice]") {
    game::VoiceJitter jitter;
    jitter.push(frame(65535), 0);
    jitter.push(frame(1), 0.04);
    REQUIRE(jitter.pop(0.061).value().sequence == 65535);
    const auto gap = jitter.pop(0.081);
    REQUIRE(gap);
    CHECK(gap->sequence == 0);
    CHECK(gap->opus.empty());
    CHECK_FALSE(jitter.push(frame(0), 0.09));
    CHECK(jitter.pop(0.101).value().opus.size() == 1);
    CHECK_FALSE(jitter.pop(0.18));
}

TEST_CASE("voice drops a stale backlog and bounds the cost of a sequence jump", "[voice]") {
    game::VoiceJitter jitter;
    jitter.push(frame(0), 0);
    jitter.push(frame(9000), 0.01);
    CHECK_FALSE(jitter.pop(0.062));
    CHECK(jitter.pop(0.071).value().sequence == 9000);
    jitter.push(frame(9001), 0.08);
    CHECK_FALSE(jitter.pop(1));
    CHECK(jitter.push(frame(2), 1.01));
    CHECK_FALSE(jitter.pop(1.03));
    CHECK(jitter.pop(1.071).value().sequence == 2);
}
}  // namespace
