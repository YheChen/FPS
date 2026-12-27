#include "game/client/highlight_timeline.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>

#include "game/shared/protocol.h"

namespace {

game::HighlightMsg late_join_clip() {
    game::HighlightMsg clip;
    clip.hero = 1;
    clip.duration_ticks = 90;
    clip.score = 100;
    clip.tracks = {{1, "Echo", game::Team::A, {{30}, {90}}},
                   {2, "Foxtrot", game::Team::B, {{0}, {90}}}};
    clip.events = {{15, 2}, {30, 1}, {90, 1, 2}};
    return clip;
}

}  // namespace

TEST_CASE("Play of the Game replays after a skip or finish without repeating old events",
          "[highlight][results]") {
    game::HighlightTimeline timeline;
    timeline.advance(late_join_clip(), true, 20, 0, true);
    CHECK_FALSE(timeline.active());
    CHECK(timeline.events().empty());
    for (int pass = 0; pass < 2; ++pass) {
        REQUIRE(timeline.can_replay());
        timeline.request_replay();
        CHECK_FALSE(timeline.active());
        // Input is also a skip when the player presses Replay on touch.
        timeline.advance(std::nullopt, true, 9, 0.5f, true);
        REQUIRE(timeline.replaying());
        CHECK(timeline.tick() == 30.0f);
        CHECK(timeline.eliminations() == 0);
        REQUIRE(timeline.events().size() == 1);
        CHECK(timeline.events().front().tick == 30);
        CHECK_FALSE(timeline.can_replay());
        timeline.advance(std::nullopt, true, 8, 1.01f, false);
        REQUIRE(timeline.events().size() == 1);
        CHECK(timeline.events().front().victim == 2);
        CHECK(timeline.last_kill() == 90.0f);
        CHECK(timeline.eliminations() == 1);
        timeline.advance(std::nullopt, true, 8, 0.1f, false);
        CHECK(timeline.events().empty());
        CHECK(timeline.active());
        timeline.advance(std::nullopt, true, 7, 0.4f, false);
        CHECK_FALSE(timeline.active());
        CHECK(timeline.events().empty());
        CHECK(timeline.clip().score == 100);
    }
}

TEST_CASE("Automatic highlights reserve voting time and a manual replay can be skipped",
          "[highlight][results]") {
    game::HighlightTimeline timeline;
    timeline.advance(late_join_clip(), true, 11, 0, false);
    CHECK(timeline.active());
    CHECK_FALSE(timeline.replaying());
    timeline.advance(std::nullopt, true, 10, 0.1f, false);
    REQUIRE(timeline.can_replay());
    timeline.request_replay();
    timeline.advance(std::nullopt, true, 10, 0, false);
    CHECK(timeline.replaying());
    timeline.advance(std::nullopt, true, 10, 0.1f, true);
    CHECK_FALSE(timeline.active());
    CHECK(timeline.can_replay());
    CHECK(timeline.events().empty());
}

TEST_CASE("A highlight cannot cross a map change or match restart", "[highlight][results]") {
    game::HighlightTimeline timeline;
    timeline.advance(late_join_clip(), true, 8, 0, false);
    REQUIRE(timeline.can_replay());
    timeline.request_replay();
    SECTION("Map changes between button press and first frame") {
        timeline.advance(std::nullopt, false, 8, 0, false);
    }
    SECTION("Server ends the vote mid replay") {
        timeline.advance(std::nullopt, true, 1, 0, false);
        REQUIRE(timeline.active());
        timeline.advance(std::nullopt, true, 0, 0, false);
    }
    CHECK_FALSE(timeline.active());
    CHECK_FALSE(timeline.can_replay());
    CHECK(timeline.events().empty());
    timeline.request_replay();
    timeline.advance(std::nullopt, true, 20, 0, false);
    CHECK_FALSE(timeline.active());
    CHECK_FALSE(timeline.can_replay());
}
