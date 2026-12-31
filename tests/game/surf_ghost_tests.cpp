#include "game/shared/surf_ghost.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>

#include "game/shared/surf_run.h"

namespace {

constexpr std::array<std::uint8_t, 4> kCourse{1, 2, 0, 4};

game::SurfGhostKey course_key() {
    return game::surf_ghost_key("maps/course.glb", kCourse, 2);
}

game::SurfGhostPose pose(std::uint32_t tick) {
    return {{static_cast<float>(tick), 4, -3}, tick == 0 ? 3.0f : -3.0f};
}

game::SurfGhost ride(std::uint32_t finish, bool assisted = false) {
    const auto key = course_key();
    game::SurfGhost ghost;
    game::SurfRun run;
    for (std::uint32_t tick = 1; tick <= finish; ++tick) {
        run.elapsed_ticks = tick;
        if (tick == 5)
            run.splits[run.next_gate++] = tick;
        if (tick == finish) {
            run.assisted = assisted;
            run.finished = true;
            run.splits[run.next_gate++] = tick;
        }
        game::record_surf_ghost(ghost, key, run, pose(tick - 1), pose(tick));
    }
    return ghost;
}

TEST_CASE("Only a faster clean Surf finish can replace a personal best", "[surf][ghost]") {
    const auto best = ride(13);
    CHECK(game::faster_surf_ghost(best, nullptr));
    CHECK_FALSE(game::faster_surf_ghost(ride(13), &best));
    CHECK_FALSE(game::faster_surf_ghost(ride(14), &best));
    CHECK(game::faster_surf_ghost(ride(12), &best));
    CHECK_FALSE(game::faster_surf_ghost(ride(12, true), &best));
    CHECK(game::encode_surf_ghost(ride(12, true)).empty());
    auto different = ride(12);
    ++different.key.course;
    CHECK_FALSE(game::faster_surf_ghost(different, &best));
}

TEST_CASE("Surf recording discards a gap, an interruption and a restart", "[surf][ghost]") {
    game::SurfGhost attempt;
    game::SurfRun run;
    const auto key = course_key();
    for (std::uint32_t tick = 1; tick <= 6; ++tick) {
        run.elapsed_ticks = tick;
        game::record_surf_ghost(attempt, key, run, pose(tick - 1), pose(tick));
    }
    CHECK_FALSE(game::faster_surf_ghost(attempt, nullptr));
    CHECK_FALSE(game::sample_surf_ghost(attempt, 3));
    CHECK(game::encode_surf_ghost(attempt).empty());
    SECTION("missing movement tick") {
        run.elapsed_ticks = 8;
        run.splits = {5, 8};
        run.next_gate = 2;
        run.finished = true;
    }
    SECTION("practice retry") {
        run.assisted = true;
    }
    SECTION("full restart") {
        run = {};
    }
    game::record_surf_ghost(attempt, key, run, pose(7), pose(8));
    CHECK(attempt.poses.empty());
    CHECK_FALSE(game::faster_surf_ghost(attempt, nullptr));
    run = {};
    run.elapsed_ticks = 1;
    game::record_surf_ghost(attempt, key, run, pose(42), pose(43));
    REQUIRE(attempt.poses.size() == 1);
    CHECK(attempt.poses.front().position.x == 42.0f);
}

TEST_CASE("Surf playback takes the short turn and lands at the exact finish tick",
          "[surf][ghost]") {
    const auto best = ride(10);
    REQUIRE(best.poses.size() == 3);
    const auto middle = game::sample_surf_ghost(best, 3);
    REQUIRE(middle);
    CHECK(middle->position.x == 3.0f);
    CHECK(std::abs(middle->yaw) == Catch::Approx(std::numbers::pi_v<float>));
    const auto last = game::sample_surf_ghost(best, 8.5f);
    REQUIRE(last);
    CHECK(last->position.x == Catch::Approx(8.5f));
    const auto finish = game::sample_surf_ghost(best, 10);
    REQUIRE(finish);
    CHECK(finish->position == pose(10).position);
    CHECK_FALSE(game::sample_surf_ghost(best, -0.1f));
    CHECK_FALSE(game::sample_surf_ghost(best, 10.1f));
    CHECK_FALSE(game::sample_surf_ghost(best, std::numeric_limits<float>::quiet_NaN()));
}

TEST_CASE("Surf comparisons use signed cumulative ticks only at earned gates", "[surf][ghost]") {
    const auto best = ride(10);
    game::SurfRun run;
    run.next_gate = 1;
    run.splits = {3, 12};
    CHECK(game::surf_split_delta(run, best, 0) == -2);
    CHECK_FALSE(game::surf_split_delta(run, best, 1));
    run.next_gate = 2;
    CHECK(game::surf_split_delta(run, best, 1) == 2);
    run.splits[1] = 10;
    CHECK(game::surf_split_delta(run, best, 1) == 0);
    CHECK_FALSE(game::surf_split_delta(run, best, game::kMaxSurfGates));
}

TEST_CASE("Surf saves belong to one path, layout, gate count and movement version",
          "[surf][ghost]") {
    const auto best = ride(12);
    const auto bytes = game::encode_surf_ghost(best);
    const auto restored = game::decode_surf_ghost(bytes, course_key());
    REQUIRE(restored);
    CHECK(restored->key == best.key);
    CHECK(restored->splits == best.splits);
    CHECK(game::encode_surf_ghost(*restored) == bytes);

    auto revised = kCourse;
    ++revised.back();
    const auto path = game::surf_ghost_key("maps/other.glb", kCourse, 2);
    const auto layout = game::surf_ghost_key("maps/course.glb", revised, 2);
    const auto gates = game::surf_ghost_key("maps/course.glb", kCourse, 1);
    auto movement = course_key();
    ++movement.movement;
    for (const auto& key : {path, layout, gates, movement})
        CHECK_FALSE(game::decode_surf_ghost(bytes, key));
}

TEST_CASE("Surf rejects corrupt, truncated and oversized saves", "[surf][ghost]") {
    const auto best = ride(12);
    auto bytes = game::encode_surf_ghost(best);
    REQUIRE_FALSE(bytes.empty());
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        CAPTURE(i);
        CHECK_FALSE(game::decode_surf_ghost(std::span{bytes}.first(i), best.key));
        bytes[i] ^= 1;
        CHECK_FALSE(game::decode_surf_ghost(bytes, best.key));
        bytes[i] ^= 1;
    }
    bytes.push_back(0);
    CHECK_FALSE(game::decode_surf_ghost(bytes, best.key));
    bytes.resize(game::kMaxSurfGhostBytes + 1);
    CHECK_FALSE(game::decode_surf_ghost(bytes, best.key));
}

TEST_CASE("Surf records bound the sample count and validate every split and pose",
          "[surf][ghost]") {
    const auto longest = ride(game::kMaxSurfGhostTicks);
    const auto bytes = game::encode_surf_ghost(longest);
    REQUIRE_FALSE(bytes.empty());
    CHECK(bytes.size() <= game::kMaxSurfGhostBytes);
    CHECK(game::decode_surf_ghost(bytes, longest.key));
    CHECK(game::encode_surf_ghost(ride(game::kMaxSurfGhostTicks + 1)).empty());

    auto invalid = ride(12);
    SECTION("repeated split") {
        invalid.splits[0] = invalid.splits[1];
    }
    SECTION("wrong finish") {
        invalid.splits[1] = 11;
    }
    SECTION("missing sample") {
        invalid.poses.pop_back();
    }
    SECTION("unbounded pose") {
        invalid.poses[1].position.z = 1.0e20f;
    }
    SECTION("nonfinite yaw") {
        invalid.poses[0].yaw = std::numeric_limits<float>::infinity();
    }
    CHECK_FALSE(game::faster_surf_ghost(invalid, nullptr));
    CHECK(game::encode_surf_ghost(invalid).empty());
}

}  // namespace
