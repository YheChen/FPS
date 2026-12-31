#include "game/client/surf_records.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <fstream>
#include <string>

#include "engine/assets/paths.h"
#include "game/client/user_data.h"
#include "game/shared/map_geometry.h"
#include "game/shared/player_movement.h"
#include "game/shared/surf_run.h"
#include "tests/game/arena_markers.h"
#include "tests/game/skyline.h"
#include "tests/server/temp_dir.h"

namespace {

TEST_CASE("A Skyline ghost reloads in a fresh client and never steers the rider",
          "[client][surf][ghost]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const std::string path = "maps/surf_skyline.glb";
    const auto course = test::load_arena("surf_skyline.glb");
    REQUIRE(course);
    const auto& map = course->second;
    REQUIRE_FALSE(map.spawns.empty());
    eng::PhysicsWorld world;
    game::add_map_collision(world, course->first);
    test::TempDir dir;
    game::UserData profile{dir.path(), {}};
    const auto ride = [&](game::SurfRecords& records) {
        game::SurfRun run;
        game::PlayerState rider;
        rider.position = map.spawns.front();
        eng::CharacterController controller{world, rider.position};
        records.tick(run, rider, 0.0f);
        for (std::uint32_t tick = 1; tick <= 1400 && !run.finished; ++tick) {
            const auto before = rider;
            const auto command = test::skyline_line(rider, tick);
            game::advance_player(rider, command, game::kTickSeconds, controller, world,
                                 game::kSurfMove, map.traversal, tick);
            REQUIRE_FALSE(game::advance_surf_run(run, map, map.spawns.front(), before, rider));
            records.tick(run, rider, command.yaw);
            if (run.elapsed_ticks == 60 && records.best()) {
                REQUIRE(records.sample(0.5f));
                records.toggle();
                CHECK_FALSE(records.sample(0.5f));
                records.toggle();
                CHECK(records.sample(0.5f));
            }
        }
        REQUIRE(run.finished);
        return run;
    };
    game::SurfRecords first{profile};
    first.begin(*root / path, path, map);
    CHECK_FALSE(first.best());
    const auto clean = ride(first);
    CHECK(first.new_best());
    REQUIRE(first.saved());

    // Remaining on the finish deck must neither replace the comparison
    // nor re-save the record. A full restart activates the new opponent.
    first.tick(clean, {}, 0.0f);
    CHECK_FALSE(first.best());
    first.tick({}, {}, 0.0f);
    REQUIRE(first.best());
    CHECK_FALSE(first.new_best());
    CHECK_FALSE(first.sample(0.0f));

    game::SurfRecords next{profile};
    next.begin(*root / path, path, map);
    REQUIRE(next.best());
    REQUIRE(next.best()->splits.size() == clean.next_gate);
    CHECK(next.best()->elapsed_ticks == clean.elapsed_ticks);
    CHECK(next.best()->splits.front() == clean.splits.front());
    const auto shown = next.visible();
    next.toggle();
    CHECK(next.visible() != shown);
    next.toggle();
    CHECK(ride(next).splits == clean.splits);
    CHECK_FALSE(next.new_best());

    next.begin(*root / path, "maps/other.glb", map);
    CHECK_FALSE(next.best());
    const auto changed = dir.file("changed.glb");
    std::ofstream(changed, std::ios::binary) << "different course";
    next.begin(changed, path, map);
    CHECK_FALSE(next.best());
}

TEST_CASE("Local ghost files respect profile isolation and size limits", "[client][surf][ghost]") {
    test::TempDir dir;
    const game::UserData data{dir.file("prefs"), dir.path(), dir.file("redirected")};
    const game::UserData profile{dir.file("prefs"), dir.path()};
    const std::string payload{"a\0b", 3};
    REQUIRE(data.write_surf(42, payload));
    CHECK_FALSE(data.read_surf(42, 2));
    CHECK_FALSE(data.read_surf(43, 3));
    CHECK_FALSE(profile.read_surf(42, 3));
    CHECK(data.read_surf(42, 3) == payload);
    CHECK_FALSE(data.write_surf(42, ""));
    CHECK(data.read_surf(42, 3) == payload);
    const game::UserData unavailable{{}, {}};
    CHECK_FALSE(unavailable.write_surf(42, payload));
}

}  // namespace
