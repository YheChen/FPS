#include "game/client/minimap_contacts.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "engine/rendering/camera.h"
#include "game/shared/attachments.h"
#include "game/shared/grenade.h"
#include "game/shared/protocol.h"

TEST_CASE("Minimap hides replicated enemies outside the nameplate view", "[minimap]") {
    eng::PhysicsWorld world;
    eng::Camera camera;
    camera.position = {0, 1.6f, 0};
    const auto head = game::nameplate_head({0, 0, -12}, false);
    const game::MinimapSight view{world, camera, {}, 150};
    REQUIRE(view.show_player(head, false, false));
    CHECK_FALSE(view.show_player({0, 1, 12}, false, false));
    CHECK_FALSE(view.show_player({20, 1, -2}, false, false));
    std::array<game::SmokeCloud, 1> smoke{{{{0, 1.6f, -6}, 20}}};
    const game::MinimapSight obscured{world, camera, smoke, 150};
    CHECK_FALSE(obscured.show_player(head, false, false));
    CHECK(obscured.show_player(head, false, true));
    world.add_static_box({0, 2, -5}, {6, 2, 0.25f});
    CHECK_FALSE(view.show_player(head, false, false));
    CHECK(view.show_player(head, true, false));
    CHECK(view.show_player(head, false, true));
    CHECK_FALSE(view.show_player(head, false, false));
}

TEST_CASE("Only brief enemy gunfire in range at the time of the shot leaves a mark", "[minimap]") {
    game::MinimapShots shots;
    constexpr glm::vec3 ear{0.0f};
    shots.listen(0);
    shots.hear(0, false, ear, ear, 100);
    shots.hear(1, true, ear, ear, 100);
    shots.hear(2, false, {60, 1, 0}, ear, 100);
    shots.hear(game::kNoPlayer, false, ear, ear, 100);
    CHECK(shots.active(100).empty());
    shots.hear(2, false, {26, 0, 0}, ear, 100, game::kSuppressedRange);
    CHECK(shots.active(100).empty());
    shots.hear(2, false, {25, 0, 0}, ear, 100, game::kSuppressedRange);
    REQUIRE(shots.active(100).size() == 1);
    CHECK(shots.active(100)[0].x == 25.0f);
    shots.hear(2, false, {60, 0, 0}, ear, 100);
    REQUIRE(shots.active(100).size() == 1);
    shots.hear(2, false, {50, 0, 0}, ear, 101);
    REQUIRE(shots.active(136).size() == 1);
    CHECK(shots.active(136)[0].x == 50.0f);
    CHECK(shots.active(137).empty());
    shots.hear(2, false, ear, ear, 140);
    shots.listen(1);
    CHECK(shots.active(141).empty());
    shots.listen(game::kNoPlayer);
    shots.hear(2, false, ear, ear, 150);
    CHECK(shots.active(150).empty());
}
