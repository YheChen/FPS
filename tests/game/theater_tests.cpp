#include "game/client/theater_controls.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>

#include "engine/platform/input.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"

TEST_CASE("Recent matches accepts the archive and keeps unplayable rows", "[theater]") {
    const auto rows = game::parse_recent_matches(R"([
        {"id":"1780000000000","map":"maps/arena01.glb","mode":"ctf","ticks":36000,"playable":true},
        {"id":"1779999999999","map":"","mode":"","ticks":0,"playable":false}
    ])");
    REQUIRE(rows);
    REQUIRE(rows->size() == 2);
    CHECK(rows->front().id == "1780000000000");
    CHECK(rows->front().mode == game::MatchMode::Ctf);
    CHECK(rows->front().ticks == 36000);
    CHECK(rows->front().playable);
    CHECK_FALSE(rows->back().playable);
    CHECK(game::parse_recent_matches("[]"));
}

TEST_CASE("Recent matches does not turn arbitrary strings into download paths", "[theater]") {
    CHECK_FALSE(game::parse_recent_matches("["));
    CHECK_FALSE(game::parse_recent_matches(R"([{"id":"../../../root","playable":true}])"));
    CHECK_FALSE(game::parse_recent_matches(R"([{"id":"1780000000000","playable":0}])"));
    CHECK_FALSE(game::parse_recent_matches(R"([
        {"id":"1780000000000","playable":false},{"id":"1780000000000","playable":false}
    ])"));
    CHECK_FALSE(game::parse_recent_matches(std::string(game::kMaxListingBytes + 1, ' ')));
    const auto rows = game::parse_recent_matches(
        R"([{"id":"1780000000000","map":"../x","mode":"ctf","ticks":-1,"playable":true}])");
    REQUIRE(rows);
    REQUIRE(rows->size() == 1);
    CHECK_FALSE(rows->front().playable);
}

TEST_CASE("Theater scrub and skip stay within a match with a nonzero start tick", "[theater]") {
    game::Replay replay;
    replay.end_tick = std::numeric_limits<std::uint32_t>::max();
    replay.start_tick = replay.end_tick - 600;
    CHECK(game::timeline_tick(replay, -0.1f) == replay.start_tick);
    CHECK(game::timeline_tick(replay, 0.5f) == replay.start_tick + 300);
    CHECK(game::timeline_tick(replay, 1.1f) == replay.end_tick);
    game::TheaterControls controls;
    eng::InputState input;
    input.apply_key(eng::Key::Right, true);
    controls.update(replay, replay.end_tick - 10, {}, input);
    CHECK(controls.seek == replay.end_tick);
    input.begin_frame();
    input.apply_key(eng::Key::Left, true);
    controls.update(replay, replay.start_tick, {}, input);
    CHECK(controls.seek == replay.end_tick - 300);
    controls.reset();
    controls.toggle(replay, replay.end_tick);
    CHECK(controls.seek == replay.start_tick);
    CHECK_FALSE(controls.paused);
}

TEST_CASE("Replay cameras skip vacant slots and remember who to follow after free flight",
          "[theater]") {
    game::ReplayNames names;
    names[3] = "Ada";
    names[15] = "Lee";
    game::TheaterControls controls;
    controls.update({}, 0, names, {});
    CHECK(controls.follow == 3);
    controls.cycle(names, -1);
    CHECK(controls.follow == 15);
    eng::InputState input;
    input.apply_key(eng::Key::Num3, true);
    input.apply_key(eng::Key::E, true);
    controls.update({}, 0, names, input);
    CHECK(controls.view == game::ReplayView::Free);
    CHECK(controls.follow == 15);
    input.begin_frame();
    input.apply_key(eng::Key::Num2, true);
    controls.update({}, 0, names, input);
    CHECK(controls.view == game::ReplayView::Third);
    CHECK(controls.follow == 15);
}
