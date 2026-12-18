#include "game/shared/nav.h"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <iostream>
#include <ratio>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/shared/protocol.h"
#include "tests/game/arena_markers.h"

namespace {

void check_arena(const std::string& name, const auto& check_routes) {
    INFO(name);
    const auto arena = test::load_arena(name);
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    REQUIRE(markers.spawns.size() == game::kMaxPlayers);

    // Time the builder alone. Log elapsed time for release measurements;
    // only retained memory has a hard limit across slow and instrumented CI.
    const auto start = std::chrono::steady_clock::now();
    const auto grid = game::build_nav_grid(meshes);
    const std::chrono::duration<double, std::milli> elapsed =
        std::chrono::steady_clock::now() - start;
    const auto bytes = grid.storage_bytes();
    std::cout << name << " nav " << grid.width() << "x" << grid.depth() << ", " << elapsed.count()
              << " ms, " << bytes << " bytes retained\n";
    CHECK(bytes <= 4 * 1024 * 1024);

    const auto route = [&](glm::vec3 goal, std::initializer_list<glm::vec3> expected) {
        CAPTURE(goal.x, goal.y, goal.z);
        const auto path = game::find_path(grid, markers.spawns.front(), goal);
        REQUIRE(path.size() == expected.size());
        std::size_t i = 0;
        for (const auto& point : expected) {
            CAPTURE(i);
            CHECK(path[i].x == point.x);
            CHECK(path[i].z == point.z);
            CHECK(std::lround(path[i].y * 100.0f) == std::lround(point.y * 100.0f));
            ++i;
        }
    };
    check_routes(markers, route);
}

// M106 (153a3af), from spawn 0. These paths matched with and without fused
// multiply-add, even where other equal-cost routes changed their tie-break.
// Cell centres are exact quarter metres. Round ramp heights to centimetres.
TEST_CASE("shipped arenas keep their M106 routes and fit the grid budget",
          "[nav][arena][assets][regression]") {
    check_arena("arena01.glb", [](const auto& markers, const auto& route) {
        route(markers.spawns[5],
              {{8.75f, 0, 5.25f}, {4.75f, 0, -7.75f}, {3.25f, 0, -14.25f}, {0.25f, 0, -15.75f}});
        route(markers.objectives.points[1],
              {{8.75f, 0, 5.25f}, {6.75f, 0.25f, 1.25f}, {0.25f, 1.5f, 0.25f}});
        route(markers.pickups.at(2).position,
              {{-5.25f, 0, 9.75f}, {-9.75f, 0, 9.75f}, {-13.75f, 0, 8.25f}});
    });
    check_arena("arena02.glb", [](const auto& markers, const auto& route) {
        route(markers.spawns[5],
              {{14.25f, 1.5f, 4.75f}, {8.75f, 0, 8.25f}, {8.75f, 0, 9.25f}, {0.25f, 0, 14.25f}});
        route(markers.objectives.bases[0], {{-14.25f, 1.5f, -4.75f}, {-19.75f, 1.5f, 0.25f}});
        route(markers.pickups.at(0).position, {{9.75f, 0, -4.75f},
                                               {0.25f, 0, 3.75f},
                                               {-13.25f, 1.16f, 4.75f},
                                               {-16.75f, 1.5f, 6.25f}});
    });
    check_arena("arena03.glb", [](const auto& markers, const auto& route) {
        route(
            markers.spawns[7],
            {{-18.75f, 0, -2.75f}, {6.75f, 0.25f, 1.25f}, {11.75f, 0, 1.75f}, {28.25f, 0, 4.25f}});
        route(markers.objectives.bases[1], {{-11.75f, 0, -1.75f},
                                            {-1.75f, 1.5f, -1.25f},
                                            {17.75f, 0, -1.75f},
                                            {19.25f, 0, -2.75f},
                                            {21.25f, 0, -2.75f},
                                            {24.25f, 0, 0.25f}});
        route(markers.objectives.points[2], {{-20.25f, 0, 3.25f},
                                             {-6.25f, 0, 7.75f},
                                             {14.75f, 0, 8.75f},
                                             {15.25f, 0, 11.25f},
                                             {16.25f, 0, 12.25f}});
    });
    check_arena("arena04.glb", [](const auto& markers, const auto& route) {
        route(markers.spawns[6], {{4.75f, 0, 40.25f},
                                  {3.25f, 0, 19.75f},
                                  {1.75f, 0, 7.75f},
                                  {-2.75f, 0, -26.25f},
                                  {-2.75f, 0, -53.75f}});
        route(markers.sites[0], {{-27.25f, 0, 17.75f},
                                 {-40.75f, 0, -12.75f},
                                 {-40.75f, 0, -17.75f},
                                 {-35.25f, 0, -31.75f},
                                 {-35.25f, 0, -36.75f},
                                 {-39.75f, 0, -42.75f},
                                 {-39.75f, 0, -53.75f}});
        route(markers.sites[1], {{27.75f, 0, 17.25f},
                                 {40.75f, 0, -12.75f},
                                 {40.75f, 0, -17.75f},
                                 {35.25f, 0, -31.75f},
                                 {35.25f, 0, -36.75f},
                                 {40.25f, 0, -43.25f},
                                 {40.25f, 0, -53.75f}});
    });
    check_arena("breakwater.glb", [](const auto& markers, const auto& route) {
        route(markers.spawns[7], {{-21.75f, 0, 11.75f},
                                  {-9.25f, 0, 11.75f},
                                  {8.25f, 0, 6.25f},
                                  {10.25f, 0, 4.75f},
                                  {28.25f, 0, -3.75f}});
        route(markers.objectives.points[1], {{-22.25f, 0, 12.25f},
                                             {-15.75f, 0, 5.75f},
                                             {-13.25f, 0.39f, 1.25f},
                                             {0.25f, 4.2f, 0.25f}});
        route(markers.pickups.at(4).position, {{-21.75f, 0, 11.75f},
                                               {-15.75f, 0, 5.75f},
                                               {-13.75f, 0.13f, 1.75f},
                                               {-3.75f, 4.2f, 1.75f},
                                               {0.25f, 4.2f, 4.25f}});
    });
}

}  // namespace
