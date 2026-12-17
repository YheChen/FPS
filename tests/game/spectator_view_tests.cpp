#include "game/client/spectator_view.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <map>

#include "engine/physics/physics_world.h"
#include "engine/platform/input.h"
#include "engine/rendering/camera.h"
#include "game/client/net_client.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace {
using Catch::Approx;
using eng::Key;
using namespace game;

struct Viewer {
    SpectatorView view;
    eng::Camera camera;
    eng::PhysicsWorld world;
    std::map<std::uint8_t, NetPlayer> players;

    void add(std::uint8_t id, std::uint8_t flags = kFlagAlive) {
        auto& player = players[id];
        player.seen_in_snapshot = true;
        player.alive = (flags & kFlagAlive) != 0;
        player.history.push({3, {0, 0, 0}, 0, 0, flags});
    }

    std::uint8_t frame(const eng::InputState& input = {}, bool enabled = true, double tick = 3) {
        return view.update(players, tick, world, input, 0.1, enabled, true, camera);
    }

    std::uint8_t press(Key key, bool shift = false) {
        eng::InputState input;
        input.apply_key(Key::RightShift, shift);
        input.apply_key(key, true);
        return frame(input);
    }
};

TEST_CASE("Spectator shortcuts follow all 16 slots, including bots on either team",
          "[spectator][client]") {
    Viewer viewer;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        viewer.add(id);
        viewer.players[id].team = id >= 8 ? Team::B : Team::A;
        viewer.players[id].bot = id % 2 == 0;
    }
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto key = static_cast<Key>(static_cast<int>(Key::Num1) + id % 8);
        CHECK(viewer.press(key, id >= 8) == id);
        CHECK(viewer.view.follow() == id);
    }
}

TEST_CASE("Spectators wait for a pose and skip missing or departed players when cycling",
          "[spectator][client]") {
    Viewer viewer;
    viewer.camera.position.y = 7;
    viewer.players[0].seen_in_snapshot = true;
    CHECK(viewer.frame() == kNoPlayer);
    CHECK(viewer.camera.position.y == 7.0f);
    viewer.add(3);
    viewer.add(7);
    viewer.players[7].seen_in_snapshot = false;
    viewer.add(15);
    CHECK(viewer.frame() == 3);
    CHECK(viewer.press(Key::Num8) == 3);
    CHECK(viewer.press(Key::Q) == 15);
    CHECK(viewer.press(Key::E) == 3);
    viewer.players.erase(3);
    CHECK(viewer.frame() == 15);
    viewer.players.erase(15);
    CHECK(viewer.press(Key::E) == kNoPlayer);
    CHECK(viewer.view.follow() == kNoPlayer);
}

TEST_CASE("A spectator sees the interpolated stance, follows through death and returns on respawn",
          "[spectator][client]") {
    Viewer viewer;
    viewer.add(0, 0);
    viewer.add(1);
    auto& history = viewer.players[1].history;
    history.push({6, {4, 2, 0}, 1, 0.5f, kFlagAlive | kFlagCrouching});
    history.push({9, {4, 2, 0}, 1, 0.5f, 0});
    history.push({12, {0, 0, 0}, 0, 0, kFlagAlive});
    REQUIRE(viewer.frame({}, true, 5.25) == 1);
    CHECK(viewer.camera.position.x == Approx(3.0f));
    CHECK(viewer.camera.position.y == Approx(1.5f + kMove.crouch_eye_height));
    CHECK(viewer.camera.yaw == Approx(0.75f));
    CHECK(viewer.camera.pitch == Approx(0.375f));
    CHECK(viewer.frame({}, true, 9) == kNoPlayer);
    CHECK(viewer.view.follow() == 1);
    CHECK_FALSE(viewer.view.first_person());
    CHECK(viewer.frame({}, true, 12) == 1);
    CHECK(viewer.camera.position.y == Approx(kMove.eye_height));
}

TEST_CASE("The spectator chase camera stays on the player's side of a wall",
          "[spectator][client]") {
    Viewer viewer;
    viewer.add(5);
    viewer.world.add_static_box({0, 2, 2}, {4, 3, 0.1f});
    CHECK(viewer.press(Key::V) == kNoPlayer);
    CHECK(viewer.view.follow() == 5);
    CHECK(viewer.camera.position.z > 1.0f);
    CHECK(viewer.camera.position.z < 1.9f);
    CHECK(viewer.press(Key::V) == 5);
}

TEST_CASE("Free flight leaves the followed body, ignores typing and resumes by number",
          "[spectator][client]") {
    Viewer viewer;
    viewer.add(0);
    viewer.add(1);
    CHECK(viewer.frame() == 0);
    CHECK(viewer.press(Key::F) == kNoPlayer);
    REQUIRE(viewer.view.free());
    CHECK(viewer.view.follow() == kNoPlayer);
    const auto start = viewer.camera;
    CHECK(start.position.z > 0.0f);
    eng::InputState input;
    input.apply_key(Key::W, true);
    input.apply_mouse_delta(80, 20);
    viewer.frame(input);
    CHECK(viewer.camera.position.z < start.position.z);
    CHECK(viewer.camera.yaw > start.yaw);
    const auto moved = viewer.camera;
    input.apply_key(Key::Num2, true);
    viewer.frame(input, false);
    CHECK(viewer.view.free());
    CHECK(viewer.camera.position == moved.position);
    CHECK(viewer.camera.yaw == moved.yaw);
    CHECK(viewer.press(Key::F) == 0);
    viewer.press(Key::F);
    CHECK(viewer.press(Key::Num2) == 1);
}
}  // namespace
