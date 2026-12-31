#include "game/shared/surf_run.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>

#include <glm/glm.hpp>

#include "game/shared/player_movement.h"

namespace {

using game::SurfAction;

game::PlayerState rider(float x, float y = 0.0f, float z = 0.0f) {
    game::PlayerState player;
    player.position = {x, y, z};
    player.on_ground = true;
    return player;
}

struct Course {
    game::SurfRun run;
    game::MapMarkers map;
    const glm::vec3 spawn{-12.0f, 0.1f, 0.0f};

    Course() {
        map.surf_gates = {{0, 0, 0}, {20, 0, 0}, {40, 0, 0}};
        map.objectives.kill_height = -5.0f;
    }

    std::optional<glm::vec3> step(const game::PlayerState& before, const game::PlayerState& after,
                                  SurfAction action = SurfAction::None, bool paused = false) {
        return game::advance_surf_run(run, map, spawn, before, after, action, paused);
    }
};

TEST_CASE("Surf times movement in fixed ticks, excluding idle starts and pauses", "[surf][run]") {
    Course course;
    auto& run = course.run;
    const auto start = rider(-12);
    course.step(rider(-12, 0.1f), start);
    course.step(start, start);
    CHECK(run.elapsed_ticks == 0);

    auto jumping = start;
    jumping.velocity = {0, 4, 0};
    jumping.on_ground = false;
    CHECK(game::surf_speed(jumping) == 0.0f);
    course.step(start, jumping);
    CHECK(run.elapsed_ticks == 1);
    jumping.velocity = {-3, -20, 4};
    CHECK(game::surf_speed(jumping) == 5.0f);
    course.step(jumping, rider(-8));
    for (int tick = 0; tick < 58; ++tick)
        course.step(rider(-8), rider(-8));
    CHECK(run.elapsed_ticks == 60);

    CHECK_FALSE(course.step(rider(-8), rider(0), SurfAction::None, true));
    CHECK_FALSE(course.step(rider(-8), rider(0, -6), SurfAction::Retry, true));
    CHECK(run.elapsed_ticks == 60);
    CHECK(run.next_gate == 0);
    CHECK_FALSE(run.assisted);
    course.step(rider(-8), rider(0));
    CHECK(run.splits[0] == 61);
}

TEST_CASE("Surf sweeps the grounded part of a gate without awarding flyovers", "[surf][run]") {
    Course course;
    const auto left = rider(-0.3f, 0, 4.999f);
    const auto right = rider(0.3f, 0, 4.999f);
    REQUIRE_FALSE(game::on_surf_gate(left.position, course.map.surf_gates.front()));
    REQUIRE_FALSE(game::on_surf_gate(right.position, course.map.surf_gates.front()));
    course.step(rider(-1, 0, 5.01f), rider(1, 0, 5.01f));
    course.step(rider(-1, 1.1f), rider(1, 1.1f));
    course.step(rider(-1, -1.1f), rider(1, -1.1f));
    auto flying = left;
    flying.on_ground = false;
    course.step(flying, right);
    course.step(right, flying);
    CHECK(course.run.next_gate == 0);
    course.step(left, right);
    CHECK(course.run.next_gate == 1);

    // The middle of this slope is above the ring, but the grounded
    // segment enters at its low end. Reversing direction must also work.
    const auto low = rider(-6, 0);
    const auto high = rider(6, 3);
    Course uphill;
    uphill.step(low, high);
    CHECK(uphill.run.next_gate == 1);
    Course downhill;
    downhill.step(high, low);
    CHECK(downhill.run.next_gate == 1);
}

TEST_CASE("Surf banks ordered splits once and freezes a clean finish", "[surf][run]") {
    Course course;
    auto& run = course.run;
    course.step(rider(19), rider(20));
    course.step(rider(39), rider(40));
    CHECK(run.next_gate == 0);
    CHECK_FALSE(run.finished);
    auto airborne = rider(-3, 2);
    airborne.on_ground = false;
    course.step(airborne, rider(0));
    course.step(rider(0), rider(1));
    course.step(rider(1), rider(0));
    CHECK(run.next_gate == 1);
    CHECK(run.splits[0] == 3);
    course.step(rider(0), rider(20));
    course.step(rider(20), rider(40));
    REQUIRE(run.finished);
    CHECK_FALSE(run.assisted);
    CHECK(run.next_gate == 3);
    CHECK(run.elapsed_ticks == 7);
    CHECK(run.splits[1] == 6);
    CHECK(run.splits[2] == 7);
    const auto splits = run.splits;
    course.step(rider(40), rider(39));
    const auto recovery = course.step(rider(39), rider(39, -6));
    REQUIRE(recovery);
    CHECK(*recovery == glm::vec3(40, 0.1f, 0));
    CHECK(run.elapsed_ticks == 7);
    CHECK(run.splits == splits);
    CHECK(run.finished);
    CHECK_FALSE(run.assisted);
}

TEST_CASE("A Surf fall or retry rewinds one stage and marks the entire run assisted",
          "[surf][run]") {
    for (const bool fell : {false, true}) {
        CAPTURE(fell);
        Course course;
        auto& run = course.run;
        const auto action = fell ? SurfAction::None : SurfAction::Retry;
        const auto miss = fell ? rider(20, -6) : rider(20);
        course.step(rider(-12), rider(0));
        course.step(rider(0), rider(8));
        const auto recovery = course.step(rider(8), miss, action);
        REQUIRE(recovery);
        CHECK(*recovery == glm::vec3(0, 0.1f, 0));
        CHECK(run.elapsed_ticks == 1);
        CHECK(run.splits[0] == 1);
        CHECK(run.splits[1] == 0);
        CHECK(run.next_gate == 1);
        CHECK(run.assisted);
        course.step(rider(0), rider(20));
        course.step(rider(20), rider(40));
        CHECK(run.finished);
        CHECK(run.elapsed_ticks == 3);
        CHECK(run.assisted);

        const auto last_stage = course.step(rider(40), rider(40), SurfAction::Retry);
        REQUIRE(last_stage);
        CHECK(*last_stage == glm::vec3(20, 0.1f, 0));
        CHECK_FALSE(run.finished);
        CHECK(run.assisted);
        CHECK(run.next_gate == 2);
        CHECK(run.elapsed_ticks == 2);
        CHECK(run.splits[2] == 0);
        course.step(rider(20), rider(40));
        REQUIRE(run.finished);

        const auto restart = course.step(rider(40), miss, SurfAction::Restart);
        REQUIRE(restart);
        CHECK(*restart == course.spawn);
        CHECK_FALSE(run.assisted);
        CHECK_FALSE(run.finished);
        CHECK(run.elapsed_ticks == 0);
        CHECK(run.next_gate == 0);
        CHECK(run.splits == game::SurfRun{}.splits);
    }
}

TEST_CASE("Surf recovers before gate one and keeps practice without gates untimed", "[surf][run]") {
    Course course;
    const auto fall = course.step(rider(-12), rider(-10, -6));
    REQUIRE(fall);
    CHECK(*fall == course.spawn);
    CHECK(course.run.assisted);
    CHECK(course.run.elapsed_ticks == 0);
    course.step(rider(-12), rider(0));
    CHECK(course.run.assisted);

    Course lab;
    lab.map.surf_gates.clear();
    lab.step(rider(-12), rider(0));
    CHECK(lab.run.elapsed_ticks == 0);
    CHECK_FALSE(lab.run.finished);
    CHECK(lab.step(rider(0), rider(0), SurfAction::Retry) == lab.spawn);
    CHECK(lab.step(rider(0), rider(0, -6)) == lab.spawn);
}

TEST_CASE("Surf discards stale progress when checkpoint indices become invalid", "[surf][run]") {
    Course course;
    course.step(rider(-12), rider(0));
    course.step(rider(0), rider(20));
    REQUIRE(course.run.next_gate == 2);
    course.map.surf_gates.resize(1);
    CHECK(course.step(rider(20), rider(21), SurfAction::Retry) == course.spawn);
    CHECK(course.run.next_gate == 0);
    CHECK(course.run.elapsed_ticks == 0);
    course.step(rider(-12), rider(0));
    REQUIRE(course.run.finished);

    course.map.surf_gates.resize(game::kMaxSurfGates + 1);
    CHECK_FALSE(course.step(rider(-12), rider(0)));
    CHECK_FALSE(course.run.finished);
    CHECK(course.run.next_gate == 0);
    CHECK(course.run.elapsed_ticks == 0);
}

}  // namespace
