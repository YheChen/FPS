#include "game/client/zombie_tracks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/client/zombie_props.h"
#include "game/client/zombies_hud.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

namespace {

game::ZombieView view_at(std::uint16_t serial, float x, float z, std::uint8_t yaw = 0,
                         game::ZombieState state = game::ZombieState::Chasing) {
    game::ZombieView view;
    view.serial = serial;
    view.state = state;
    view.position = {static_cast<std::int16_t>(x * game::kZombieUnitsPerMetre), 0,
                     static_cast<std::int16_t>(z * game::kZombieUnitsPerMetre)};
    view.yaw = yaw;
    return view;
}

TEST_CASE("zombies are drawn between snapshots at the render tick", "[zombies][client]") {
    game::ZombieTracks tracks;
    const std::array first{view_at(3, 0.0f, 0.0f), view_at(8, 5.0f, 5.0f)};
    const std::array second{view_at(3, 0.3f, 0.0f), view_at(8, 5.0f, 4.7f)};
    tracks.push(100, first);
    tracks.push(103, second);
    // Not yet visible before its first snapshot.
    CHECK(tracks.sample(99.0).empty());
    const auto poses = tracks.sample(101.5);
    REQUIRE(poses.size() == 2);
    CHECK(poses[0].serial == 3);
    CHECK(std::abs(poses[0].feet.x - 0.15f) < 0.01f);
    CHECK(std::abs(poses[1].feet.z - 4.85f) < 0.01f);
    // 0.3 m over three ticks is 6 m/s.
    CHECK(std::abs(poses[0].velocity.x - 6.0f) < 0.1f);
    // Past the newest snapshot it holds the last pose.
    const auto held = tracks.sample(114.0);
    REQUIRE(held.size() == 2);
    CHECK(std::abs(held[0].feet.x - 0.3f) < 0.01f);
    // A stale or repeated snapshot changes nothing.
    tracks.push(102, first);
    CHECK(std::abs(tracks.sample(103.0)[0].feet.x - 0.3f) < 0.01f);
}

TEST_CASE("a zombie that leaves the snapshot fades out after the render tick passes it",
          "[zombies][client]") {
    game::ZombieTracks tracks;
    const std::array both{view_at(1, 0.0f, 0.0f), view_at(2, 1.0f, 0.0f)};
    const std::array one{view_at(1, 0.0f, 0.0f)};
    tracks.push(10, both);
    tracks.push(13, one);
    tracks.push(16, one);
    // The render tick trails the snapshots: serial 2 is drawn until it
    // passes the last snapshot that held it.
    CHECK(tracks.sample(10.5).size() == 2);
    CHECK(tracks.sample(12.0).size() == 1);
    CHECK(tracks.sample(15.5).size() == 1);
    // Its track is dropped once it has been gone long enough.
    for (std::uint32_t tick = 19; tick < 60; tick += 3)
        tracks.push(tick, one);
    CHECK(tracks.size() == 1);
    tracks.clear();
    CHECK(tracks.size() == 0);
}

TEST_CASE("the heading turns the short way and a swing is announced once", "[zombies][client]") {
    game::ZombieTracks tracks;
    // 250/256 of a turn to 6/256: twelve steps across zero, not 244 back.
    tracks.push(30, std::array{view_at(4, 0.0f, 0.0f, 250)});
    tracks.push(33, std::array{view_at(4, 0.0f, 0.0f, 6, game::ZombieState::WindUp)});
    tracks.push(36, std::array{view_at(4, 0.0f, 0.0f, 6, game::ZombieState::WindUp)});
    const auto mid = tracks.sample(31.5);
    REQUIRE(mid.size() == 1);
    constexpr float tau = 2.0f * std::numbers::pi_v<float>;
    CHECK(std::abs(std::remainder(mid[0].yaw, tau)) < tau / 256.0f + 1e-4f);
    const auto windups = tracks.take_windups();
    CHECK(windups.size() == 1);
    CHECK(tracks.take_windups().empty());
    // The swing's age counts from the snapshot that began it.
    const auto swinging = tracks.sample(36.0);
    REQUIRE(swinging.size() == 1);
    CHECK(swinging[0].state == game::ZombieState::WindUp);
    CHECK(swinging[0].state_age == 3.0);
    CHECK(game::zombie_lean(swinging[0]) < game::zombie_lean(mid[0]));

    // The render tick still shows the swing after the server has sent its recovery.
    tracks.push(69, std::array{view_at(4, 0.0f, 0.0f, 6, game::ZombieState::Recover)});
    const auto late = tracks.sample(66.0);
    REQUIRE(late.size() == 1);
    CHECK(late[0].state == game::ZombieState::WindUp);
    CHECK(late[0].state_age == 33.0);
    CHECK(game::zombie_lean(late[0]) < game::zombie_lean(swinging[0]));
}

TEST_CASE("the Zombies bar counts down the break and the zombies left", "[zombies][client]") {
    game::SurvivalView view;
    view.wave = 4;
    view.remaining = 3;
    auto bar = game::zombies_ui::top_bar(4, view, 1);
    CHECK(bar.round == "ROUND 4");
    CHECK(bar.detail == "190 HEALTH");
    CHECK(game::zombies_ui::top_bar(12, view, 1).detail == "424 HEALTH");  // 423.6 rounds up
    CHECK(bar.left == "3 LEFT");
    CHECK(bar.alert);
    CHECK(bar.fill == static_cast<float>(3) / static_cast<float>(game::zombie_round_total(4, 1)));
    view.remaining = game::zombie_round_total(4, 2);
    bar = game::zombies_ui::top_bar(4, view, 2);
    CHECK(bar.fill == 1.0f);
    CHECK_FALSE(bar.alert);
    view.remaining = 0;
    view.break_ticks = game::kZombieBreakTicks / 2;
    bar = game::zombies_ui::top_bar(4, view, 2);
    CHECK(bar.status == "ROUND 4 CLEARED");
    CHECK(bar.detail == "NEXT IN 5s");
    CHECK(bar.left.empty());
    CHECK(bar.fill == 0.5f);
}

TEST_CASE("the Use prompt prices guns, holstered magazines, barriers and boards",
          "[zombies][client]") {
    using namespace game;
    MapMarkers map;
    map.wallguns.push_back({{0, 1, 0}, kSmgSlot, 500, 90});
    map.barriers.push_back({{0, 1, 0}, {1, 2, 1}, 1000});
    ZombieEconomy economy;
    Loadout loadout;
    loadout.owned = 1;
    Arsenal arsenal;
    arsenal.weapons.resize(kMaxWeapons);
    const auto prompt = [&](ZombieUse kind, std::uint8_t allowed = 0xff) {
        return zombies_ui::use_prompt("F", map, {kind, 0}, economy, 500, loadout, arsenal, allowed);
    };
    CHECK(prompt(ZombieUse::None).text.empty());
    CHECK(prompt(ZombieUse::WallGun).text == "F: buy smg for 500");
    CHECK(zombies_ui::use_prompt("X", map, {ZombieUse::WallGun, 0}, economy, 500, loadout, arsenal,
                                 0xff, true)
              .text == "Hold X to buy smg for 500");
    CHECK_FALSE(prompt(ZombieUse::WallGun).unavailable);
    CHECK(prompt(ZombieUse::WallGun, 1).unavailable);
    loadout.owned = 3;
    CHECK(prompt(ZombieUse::WallGun).text == "F: buy smg ammo for 90");
    loadout.weapons[kSmgSlot].ammo = arsenal.at(kSmgSlot).magazine_size;
    CHECK(prompt(ZombieUse::WallGun).text.contains("full"));
    CHECK(prompt(ZombieUse::Barrier).text == "F: open barrier for 1000");
    CHECK(prompt(ZombieUse::Barrier).unavailable);
    economy.boards[0] = 4;
    CHECK(prompt(ZombieUse::Window).text == "Hold F to repair window   /   4 of 6 boards");
    economy.boards[0] = kWindowBoards;
    CHECK(prompt(ZombieUse::Window).text.empty());
}

TEST_CASE("Cold Store draws a rail clipping the edge and skips it outside the view",
          "[zombies][client][coldstore]") {
    const glm::mat4 view{1.0f};
    glm::mat4 rail{1.0f};
    rail[0] = {3, 0.1f, 0, 0};
    rail[3] = {2, 0, 0, 1};
    CHECK(game::zombies_ui::prop_in_view(view, rail));
    rail[3].x = 3.0f;
    CHECK_FALSE(game::zombies_ui::prop_in_view(view, rail));
}

TEST_CASE("opening a barrier and tearing boards remove the corresponding geometry",
          "[zombies][client]") {
    using namespace game;
    MapMarkers map;
    map.wallguns.push_back({{2, 1, 0}, kSmgSlot, 500, 90, {1, 0, 0}});
    map.windows.push_back({{0, 0, 0}, {0, 0, 1}, 0});
    map.barriers.push_back({{3, 1, 0}, {1, 2, 1}, 1000});
    ZombieEconomy economy;
    const auto draw = [&] {
        int objects = 0;
        int signs = 0;
        zombies_ui::submit_props(
            map, economy, [&](const glm::mat4&, glm::vec3) { ++objects; },
            [&](const glm::mat4& matrix, std::uint8_t slot) {
                ++signs;
                CHECK(slot == kSmgSlot);
                CHECK(matrix[2].x > 0.0f);
                CHECK(matrix[3].x == 2.0f);
            });
        CHECK(signs == 1);
        return objects;
    };
    const int gate = draw();
    CHECK(gate > 0);
    economy.boards[0] = kWindowBoards;
    CHECK(draw() == gate + kWindowBoards);
    economy.opened = 1;
    CHECK(draw() == kWindowBoards);
    --economy.boards[0];
    CHECK(draw() == kWindowBoards - 1);
    economy.boards[0] = 0;
    CHECK(draw() == 0);
}

TEST_CASE("a wall stencil outlines projected weapon boxes", "[zombies][client]") {
    struct Box {
        glm::mat4 local{1};
    };
    using namespace game::zombies_ui;
    constexpr auto center =
        static_cast<std::size_t>(4 * (kSignHeight / 2 * kSignWidth + kSignWidth / 2));
    const auto plate = wall_stencil(std::array{Box{}});
    REQUIRE(plate.size() == 4 * kSignWidth * kSignHeight);
    // A unit cube becomes a centered 96-pixel square. The edge is brighter
    // than the weapon or its backing, even after the stencil is mipmapped.
    CHECK(plate[center + 49 * 4] > plate[center]);
    CHECK(plate[center + 49 * 4] > plate[center + 53 * 4]);
}

}  // namespace
