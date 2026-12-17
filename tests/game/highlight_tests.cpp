#include "game/shared/highlight.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

#include "game/shared/protocol.h"

namespace {
void record(game::HighlightRecorder& h, std::uint32_t tick) {
    game::HighlightSample pose;
    pose.position.x = static_cast<float>(tick);
    pose.flags = game::kFlagAlive;
    h.sample(tick, 0, "alpha", game::Team::A, pose);
    h.sample(tick, 1, "bravo", game::Team::B, pose);
    h.finish_tick(tick);
}
}  // namespace

TEST_CASE("highlight credits only the killer's recent kills and objectives", "[highlight]") {
    game::HighlightRecorder h;
    h.objective(1, 0);
    h.objective(2, 1);
    record(h, 2);
    CHECK_FALSE(h.best());
    h.kill(100, 0, 1, true);
    record(h, 100);
    REQUIRE(h.best());
    CHECK(h.best()->score == 275);
    h.kill(280, 0, 1, false);
    record(h, 280);
    CHECK(h.best()->score == 425);
    h.kill(461, 0, 1, false);
    record(h, 461);
    CHECK(h.best()->score == 525);
    h.kill(580, 0, 1, true);
    record(h, 580);
    // First kill is now 480 ticks old. Its bonus and the objective expired.
    CHECK(h.best()->score == 525);
    CHECK(h.best()->tracks.front().samples.back().position.x == 461.0f);
}

TEST_CASE("tied highlights keep the earlier hero across slot reuse", "[highlight]") {
    game::HighlightRecorder h;
    h.kill(3, 0, 1, false);
    record(h, 3);
    h.forget(0);
    h.kill(6, 1, 0, false);
    record(h, 6);
    REQUIRE(h.best());
    CHECK(h.best()->hero == 0);
    CHECK(h.best()->tracks.front().name == "alpha");
    h.kill(9, 0, 1, false);
    record(h, 9);
    CHECK(h.best()->score == 100);
    h.clear();
    CHECK_FALSE(h.best());
}

TEST_CASE("a wrapped highlight freezes eight seconds and keeps the finishing event",
          "[highlight]") {
    game::HighlightRecorder h;
    game::FireEventMsg fire;
    fire.rays.push_back({{2, 3, 4}, 1});
    for (std::uint32_t tick = 3; tick <= 900; tick += 3) {
        h.fire(tick, fire);
        if (tick == 900)
            h.kill(tick, 0, 1, false);
        record(h, tick);
    }
    REQUIRE(h.best());
    const auto& clip = *h.best();
    REQUIRE(clip.tracks.size() == 2);
    CHECK(clip.duration_ticks == 480);
    for (const auto& track : clip.tracks) {
        REQUIRE(track.samples.size() == 160);
        CHECK(track.samples.front().position.x == 423.0f);
        CHECK(track.samples.front().tick == 3);
        CHECK(track.samples.back().tick == 480);
    }
    REQUIRE(clip.events.size() == 64);
    CHECK(clip.events.front().victim == game::kNoPlayer);
    CHECK(clip.events.back().victim == 1);
    CHECK(clip.events.back().tick == 480);
    for (std::uint32_t tick = 903; tick <= 1602; tick += 3)
        record(h, tick);
    CHECK(clip.tracks.front().samples.back().position.x == 900.0f);
}
