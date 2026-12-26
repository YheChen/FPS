#include "game/client/zombie_tracks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <set>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/camera.h"
#include "engine/rendering/mesh_data.h"
#include "game/client/client_args.h"
#include "game/client/map_preview.h"
#include "game/client/zombie_audio.h"
#include "game/client/zombie_hazards.h"
#include "game/client/zombie_props.h"
#include "game/client/zombie_setup.h"
#include "game/client/zombies_hud.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/survival.h"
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

TEST_CASE("zero bot allies launches solo Zombies without hijacking joins or replays",
          "[zombies][client][setup]") {
    game::ClientArgs args;
    CHECK_FALSE(args.start_local_match());
    args.bot_mode = game::MatchMode::Zombies;
    CHECK(args.start_local_match());
    args.connect_host = "127.0.0.1";
    CHECK_FALSE(args.start_local_match());
    args.connect_host.reset();
    args.room = "ABCD";
    CHECK_FALSE(args.start_local_match());
    args.room.reset();
    args.replay_path = "coldstore.replay";
    CHECK_FALSE(args.start_local_match());
    args.replay_path.reset();
    args.bots = 3;
    CHECK(args.start_local_match());
}

TEST_CASE("private zombie allied bot choices reserve all occupied human seats",
          "[zombies][client][setup]") {
    using namespace game;
    CHECK(zombie_bot_limit(1) == 3);
    CHECK(zombie_bot_limit(5) == 3);
    CHECK(zombie_bot_limit(6) == 2);
    CHECK(zombie_bot_limit(7) == 1);
    CHECK(zombie_bot_limit(8) == 0);
    CHECK(zombie_bot_limit(kMaxPlayers) == 0);
    CHECK(zombie_bot_label(0, 1, true) == "Solo");
    CHECK(zombie_bot_label(1, 1, true) == "1 bot");
    CHECK(zombie_bot_label(3, 1, true) == "3 bots");
    CHECK(zombie_bot_label(2, 5, false).contains("1 seat open"));
    CHECK(zombie_bot_label(2, 6, false).contains("0 seats open"));
    CHECK(zombie_bot_label(0, 9, false) == "Team full");
}

TEST_CASE("arrivals watch the current round without changing the active horde count",
          "[zombies][client][setup]") {
    using namespace game::zombies_ui;
    CHECK(joining_next_round(false, false, 0));
    CHECK_FALSE(joining_next_round(true, false, 0));
    CHECK_FALSE(joining_next_round(false, true, 0));
    CHECK_FALSE(joining_next_round(false, false, 1));
    CHECK(out_line(true) == "JOINING NEXT ROUND");
    CHECK(out_line(false).contains("BACK NEXT ROUND"));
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
    const auto windups = tracks.take_sounds();
    CHECK(windups.size() == 1);
    CHECK(tracks.take_sounds().empty());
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
    CHECK(prompt(ZombieUse::WallGun).text == "[F]  Add smg for 500");
    CHECK(zombies_ui::use_prompt("X", map, {ZombieUse::WallGun, 0}, economy, 500, loadout, arsenal,
                                 0xff, true)
              .text == "Hold [X]  Add smg for 500");
    CHECK_FALSE(prompt(ZombieUse::WallGun).unavailable);
    CHECK(prompt(ZombieUse::WallGun, 1).unavailable);
    loadout.owned = 3;
    CHECK(prompt(ZombieUse::WallGun).text == "[F]  Refill smg ammo for 90");
    loadout.weapons[kSmgSlot].ammo = arsenal.at(kSmgSlot).magazine_size;
    CHECK(prompt(ZombieUse::WallGun).text.contains("full"));
    CHECK(prompt(ZombieUse::WallGun).unavailable);
    loadout.upgrades = 1u << kSmgSlot;
    CHECK(prompt(ZombieUse::WallGun).text.contains("ammo"));
    loadout.weapons[kSmgSlot].ammo = weapon_capacity(arsenal.at(kSmgSlot), true);
    CHECK(prompt(ZombieUse::WallGun).text.contains("full"));
    CHECK(prompt(ZombieUse::Barrier).text == "[F]  Open barrier for 1000 / Need 500 more");
    CHECK(prompt(ZombieUse::Barrier).unavailable);
    economy.boards[0] = 4;
    CHECK(prompt(ZombieUse::Window).text == "Hold [F]  Repair window / 4 of 6 boards");
    economy.boards[0] = kWindowBoards;
    CHECK(prompt(ZombieUse::Window).text.empty());
}

TEST_CASE("Revive prompts take priority over nearby purchases only for a free helper",
          "[client][zombies][survival][interaction]") {
    using namespace game;
    SurvivalView wave;
    zombies_ui::Casualties down{};
    down[1] = glm::vec3{kReviveRadius, 0, 0};
    down[2] = glm::vec3{1, 0, 0};
    const auto target = [&](bool moving = false) {
        return zombies_ui::revive_target(down, wave, {}, moving, ZombieUse::WallGun);
    };
    CHECK(target() == 1);
    CHECK(target(true) == kNoPlayer);
    CHECK(zombies_ui::revive_target(down, wave, {}, true, ZombieUse::None) == 1);
    wave.revive_ticks[1] = kReviveTicks / 2;
    CHECK(target() == 2);  // Someone else is reviving the first casualty.
    down[2] = glm::vec3{0, kReviveRadius + 0.1f, 0};
    CHECK(target() == kNoPlayer);
    wave.reviving = 1;
    wave.bleed_ticks[1] = 241;
    CHECK(target() == 1);
    const auto prompt = [&](bool held, bool moving = false) {
        return zombies_ui::revive_prompt("E", "Ali", wave, 1, true, held, moving);
    };
    CHECK(prompt(true).text.contains("Hold [E]  Revive Ali"));
    CHECK(prompt(true).text.contains("1.5s"));
    CHECK(prompt(true).text.contains("5s left"));
    CHECK(prompt(true).progress == 0.5f);
    CHECK(prompt(false).progress == 0.0f);
    CHECK(prompt(true, true).unavailable);
    CHECK(prompt(true, true).progress == 0.0f);
    wave.reviving = kNoPlayer;
    CHECK(prompt(true).progress == 0.0f);
}

TEST_CASE("Repair progress clears on release and on an overlapping purchase",
          "[client][zombies][interaction]") {
    using namespace game;
    MapMarkers map;
    map.windows.push_back({{0, 0, -1}, {0, 0, 1}, 0});
    map.power = glm::vec3{0, 1.3f, -2};
    ZombieEconomy economy;
    economy.boards[0] = 4;
    const auto prompt = [&](bool held) {
        const auto item = zombie_target(map, economy, {}, {0, 0, -1}, 1.3f);
        return zombies_ui::use_prompt("USE", map, item, economy, 0, {}, {}, 0xff, false, 1, held,
                                      15);
    };
    CHECK(prompt(true).text.contains("Hold [USE]"));
    CHECK(prompt(true).progress == 15.0f / kRepairTicks);
    CHECK(prompt(false).progress == 0.0f);
    economy.boards[0] = kWindowBoards;
    CHECK(prompt(true).text.contains("Turn on power"));
    CHECK(prompt(true).progress < 0.0f);
}

TEST_CASE("Machine prompts respect the team switch, individual limits and the active crate",
          "[zombies][client]") {
    using namespace game;
    MapMarkers map;
    map.power = glm::vec3{1, 0, 0};
    map.bench = glm::vec3{2, 0, 0};
    map.perk_machines.push_back({{}, ZombiePerk::Hull});
    map.random_crates = {{3, 0, 0}, {4, 0, 0}};
    map.crate_rooms = {"Sorter", "Freight"};
    ZombieEconomy economy;
    Loadout loadout;
    Arsenal arsenal;
    arsenal.weapons.resize(kMaxWeapons);
    arsenal.weapons[kKnifeSlot].melee = true;
    const auto prompt = [&](ZombieUse kind, std::uint32_t points = 1000,
                            std::uint8_t allowed = 0xff) {
        return zombies_ui::use_prompt("F", map, {kind, 0}, economy, points, loadout, arsenal,
                                      allowed);
    };
    CHECK(prompt(ZombieUse::Power).text.contains("Turn on power"));
    CHECK(prompt(ZombieUse::Perk).unavailable);
    CHECK(prompt(ZombieUse::Bench).unavailable);
    CHECK(prompt(ZombieUse::Crate).text.contains("Refill a random gun for 650"));
    loadout.owned = 1;
    CHECK(prompt(ZombieUse::Crate).text.contains("Draw a new gun for 650"));
    CHECK(prompt(ZombieUse::Crate, 650, 1).text.contains("Refill"));
    CHECK(prompt(ZombieUse::Crate, 649).text.contains("Need 1 more"));
    CHECK_FALSE(prompt(ZombieUse::Crate).unavailable);
    CHECK(prompt(ZombieUse::Crate, 649).unavailable);
    CHECK(prompt(ZombieUse::Crate, 650, 1u << kKnifeSlot).unavailable);
    CHECK(zombies_ui::machine_line(map, economy).contains("CRATE Sorter  4/4"));
    economy.crate = 1;
    economy.crate_uses = 2;
    economy.power = true;
    CHECK(zombies_ui::machine_line(map, economy) == "POWER ON   /   CRATE Freight  2/4");
    CHECK(prompt(ZombieUse::Crate).text.empty());
    CHECK(prompt(ZombieUse::Power).text.empty());
    CHECK(prompt(ZombieUse::Perk).text.contains("Hull for 1000"));
    CHECK_FALSE(prompt(ZombieUse::Perk).unavailable);
    CHECK(prompt(ZombieUse::Perk, 999).unavailable);
    loadout.zombie_perks = 0b11110;
    CHECK(prompt(ZombieUse::Perk).unavailable);
    loadout.zombie_perks = 1;
    CHECK(prompt(ZombieUse::Perk).text.contains("Already owned"));
    CHECK(prompt(ZombieUse::Bench).text.contains("2500"));
    CHECK(prompt(ZombieUse::Bench).unavailable);
    CHECK_FALSE(prompt(ZombieUse::Bench, kZombieBenchPrice).unavailable);
    loadout.slot = kKnifeSlot;
    CHECK(prompt(ZombieUse::Bench, kZombieBenchPrice).unavailable);
    loadout.slot = kRifleSlot;
    loadout.upgrades = 1;
    CHECK(prompt(ZombieUse::Bench, kZombieBenchPrice).unavailable);
    CHECK(zombies_ui::perk_line(loadout) == "Hull   /   UPGRADED");
}

TEST_CASE("Cabinet lamps and the moving crate follow the confirmed economy", "[zombies][client]") {
    using namespace game;
    MapMarkers map;
    map.power = glm::vec3{0, 1, 0};
    map.random_crates = {{-10, 1, 0}, {10, 1, 0}};
    ZombieEconomy economy;
    const auto draw = [&] {
        int parts = 0;
        zombies_ui::submit_machines(map, economy, [&](const glm::mat4& model, glm::vec3 tint) {
            const float x = model[3].x;
            if (x == 0.0f)
                CHECK((tint.g > tint.r) == economy.power);
            else {
                CHECK((x > 0.0f) == (economy.crate == 1));
                ++parts;
            }
        });
        return parts;
    };
    const auto full = draw();
    CHECK(full > kCrateUses);
    economy.power = true;
    economy.crate_uses = 1;
    CHECK(draw() == full - 1);
    economy.crate = 1;
    economy.crate_uses = 0;
    CHECK(draw() == full);
    const glm::vec3 base{0.3f};
    CHECK(zombies_ui::weapon_finish(base, false) == base);
    CHECK(zombies_ui::weapon_finish(base, true).b > base.b);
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

TEST_CASE("a wall stencil outlines projected weapon triangles", "[zombies][client]") {
    eng::GltfModel model;
    model.nodes.emplace_back().mesh = 0;
    auto& mesh = model.meshes.emplace_back().primitives.emplace_back().mesh;
    mesh = eng::MeshData::unit_cube();
    using namespace game::zombies_ui;
    constexpr auto center =
        static_cast<std::size_t>(4 * (kSignHeight / 2 * kSignWidth + kSignWidth / 2));
    const auto plate = wall_stencil(model);
    REQUIRE(plate.size() == 4 * kSignWidth * kSignHeight);
    // A unit cube becomes a centered 96-pixel square. The edge is brighter
    // than the weapon or its backing, even after the stencil is mipmapped.
    CHECK(plate[center + 49 * 4] > plate[center]);
    CHECK(plate[center + 49 * 4] > plate[center + 53 * 4]);

    // A sloped silhouette must leave the opposite corner empty.
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0, -0.5f, 0.5f};
    mesh.vertices[1].position = {0, -0.5f, -0.5f};
    mesh.vertices[2].position = {0, 0.5f, 0.5f};
    mesh.indices = {0, 1, 2};
    const auto triangle = wall_stencil(model);
    constexpr auto offset = 4 * 20 * (kSignWidth + 1);
    CHECK(triangle[center - offset] == plate[center]);
    CHECK(triangle[center + offset] == plate[center + 53 * 4]);
}

TEST_CASE("the special previews use distinct cues and the authoritative hit dimensions",
          "[zombies][client]") {
    const eng::Camera camera{};
    std::set<std::string_view> sounds;
    std::vector<glm::vec3> colors;
    for (const auto name : {"walker", "runner", "brute", "bloater", "spitter", "boss"}) {
        const auto kind = game::preview_kind(name);
        REQUIRE(kind);
        const auto pose = game::preview_zombie(camera, *kind);
        const auto color = game::zombie_tint(pose);
        for (auto previous : colors)
            CHECK(glm::distance(previous, color) > 0.1f);
        colors.push_back(color);
        const auto size = game::zombie_scale(*kind);
        CHECK(std::abs(size.x * game::kZombieRadius - game::zombie_radius(*kind)) < 0.001f);
        CHECK(std::abs(size.y * game::kZombieHeight - game::zombie_height(*kind)) < 0.001f);
        CHECK(sounds.insert(game::zombie_warning(*kind, pose.action)).second);
    }
    CHECK_FALSE(game::preview_kind("unknown"));
}

TEST_CASE("a boss attack has one sound and keeps its warning across interpolation",
          "[zombies][client]") {
    game::ZombieTracks tracks;
    auto view = view_at(1, 0, 0, 0, game::ZombieState::WindUp);
    view.kind = game::ZombieKind::Boss;
    game::ZombieBossView boss{1, 670, game::BossAction::Slam, 48};
    tracks.push(30, std::array{view}, boss);
    tracks.push(33, std::array{view}, boss);
    auto warnings = tracks.take_sounds();
    REQUIRE(warnings.size() == 1);
    CHECK(std::string_view(warnings.front().file) == "zombie_slam.wav");
    const auto slam = game::zombies_ui::boss_bar(boss);
    CHECK_FALSE(slam.open);
    CHECK(slam.fill == 0.67f);
    CHECK(slam.warning.starts_with("SLAM"));
    view.state = game::ZombieState::Recover;
    boss.action = game::BossAction::Open;
    tracks.push(78, std::array{view}, boss);
    REQUIRE(tracks.sample(74).size() == 1);
    CHECK(tracks.sample(74).front().action == game::BossAction::Slam);
    REQUIRE(tracks.sample(78).size() == 1);
    CHECK(tracks.sample(78).front().action == game::BossAction::Open);
    CHECK(game::zombies_ui::boss_bar(boss).open);
    CHECK(game::zombies_ui::boss_bar({}).warning.empty());
    view.state = game::ZombieState::WindUp;
    boss.action = game::BossAction::Charge;
    tracks.push(210, std::array{view}, boss);
    warnings = tracks.take_sounds();
    REQUIRE(warnings.size() == 1);
    CHECK(std::string_view(warnings.front().file) == "zombie_charge.wav");
    CHECK(game::zombies_ui::boss_bar(boss).warning.starts_with("CHARGE"));
}

TEST_CASE("windup marks the boss attack radius or charge corridor, recovery clears both",
          "[zombies][client]") {
    using game::zombies_ui::Hazard;
    game::ZombiePose pose;
    pose.kind = game::ZombieKind::Boss;
    pose.state = game::ZombieState::WindUp;
    pose.action = game::BossAction::Slam;
    const auto mesh = game::zombies_ui::hazard_disc(true);
    REQUIRE_FALSE(mesh.vertices.empty());
    for (const auto index : mesh.indices)
        REQUIRE(index < mesh.vertices.size());
    int rings = 0;
    int boxes = 0;
    const auto count = [&](Hazard type, const glm::mat4& model, glm::vec3) {
        if (type == Hazard::Ring) {
            if (rings++ == 0)
                CHECK(model[0].x == game::kBossSlamRadius);
        } else if (type == Hazard::Box) {
            if (boxes++ == 0)
                CHECK(std::abs(model[3].x) == game::kBossChargeRadius);
        }
    };
    game::zombies_ui::submit_boss_warning(pose, count);
    CHECK(rings == 2);
    CHECK(boxes == 0);
    pose.action = game::BossAction::Charge;
    game::zombies_ui::submit_boss_warning(pose, count);
    CHECK(boxes == 4);
    pose.state = game::ZombieState::Recover;
    game::zombies_ui::submit_boss_warning(pose, count);
    CHECK(boxes == 4);
    CHECK(rings == 2);
}

TEST_CASE("acid changes from a projectile to a floor patch and rotating radar blip",
          "[zombies][client]") {
    using game::zombies_ui::Hazard;
    game::AcidView spit{{3, 0, 0}, 25, false};
    int pools = 0;
    int boxes = 0;
    const auto check = [&](Hazard type, const glm::mat4& matrix, glm::vec3) {
        if (type == Hazard::Pool) {
            ++pools;
            CHECK(matrix[0].x == game::kAcidRadius);
            CHECK(matrix[2].z == game::kAcidRadius);
        } else if (type == Hazard::Box)
            ++boxes;
    };
    game::zombies_ui::submit_acid(std::array{spit}, check);
    CHECK(boxes == 1);
    CHECK(pools == 0);
    CHECK_FALSE(game::zombies_ui::acid_blip(spit, {}, 0));
    spit.landed = true;
    spit.ticks = game::kAcidTicks;
    game::zombies_ui::submit_acid(std::array{spit}, check);
    CHECK(pools == 1);
    const auto ahead = game::zombies_ui::acid_blip(spit, {}, std::numbers::pi_v<float> / 2);
    REQUIRE(ahead);
    CHECK(std::abs(ahead->x) < 0.001f);
    CHECK(ahead->y == -3.0f);
    CHECK_FALSE(game::zombies_ui::acid_blip(spit, {0, 4.2f, 0}, 0));
    CHECK_FALSE(game::zombies_ui::acid_blip(spit, {0, 0, 30}, 0));
}

TEST_CASE("Arc handles price the risk and the beacon unlocks even with no power",
          "[zombies][client][traps]") {
    using namespace game;
    MapMarkers map;
    map.traps.push_back({{0, 1.5f, 0}, {5, 3.4f, 4}, {4, 1.2f, 0}});
    map.beacon = glm::vec3{2, 1, 4};
    map.exfil = ZombieZone{{0, 1.5f, 0}, {6, 3.4f, 6}};
    ZombieEconomy economy;
    const auto prompt = [&](ZombieUse use, std::uint32_t points, std::uint16_t round = 15) {
        return zombies_ui::use_prompt("X", map, {use, 0}, economy, points, {}, {}, 0xff, true,
                                      round);
    };
    CHECK(prompt(ZombieUse::Trap, kZombieTrapPrice).text.contains("Power required"));
    CHECK(prompt(ZombieUse::Beacon, kZombieBeaconPrice, 14).unavailable);
    CHECK(prompt(ZombieUse::Beacon, kZombieBeaconPrice - 1).unavailable);
    CHECK_FALSE(prompt(ZombieUse::Beacon, kZombieBeaconPrice).unavailable);
    CHECK(prompt(ZombieUse::Beacon, kZombieBeaconPrice).text.contains("Hold [X]"));
    economy.exfil_ticks = 1;
    CHECK(prompt(ZombieUse::Beacon, kZombieBeaconPrice).text.empty());
    economy.power = true;
    CHECK(prompt(ZombieUse::Trap, kZombieTrapPrice - 1).unavailable);
    CHECK_FALSE(prompt(ZombieUse::Trap, kZombieTrapPrice).unavailable);
    economy.traps[0].active_ticks = 1;
    CHECK(prompt(ZombieUse::Trap, kZombieTrapPrice).text.contains("1s"));
    economy.traps[0].active_ticks = 0;
    economy.traps[0].cooldown_ticks = 61;
    CHECK(prompt(ZombieUse::Trap, kZombieTrapPrice).text.contains("Ready in 2s"));
}

TEST_CASE("The escape call points at the pad and names only individual winners",
          "[zombies][client][exfil]") {
    using namespace game;
    MapMarkers map;
    map.exfil = ZombieZone{{0, 1.5f, 0}, {6, 3.4f, 6}};
    const auto hud = [&](std::uint16_t ticks, glm::vec3 feet, bool alive = true) {
        return zombies_ui::escape_bar(15, ticks, map, feet, {0, 0, -1}, alive);
    };
    const auto call = hud(kZombieExfilTicks, {-8, 0, 0});
    CHECK(call.status == "ESCAPE CALLED");
    CHECK(call.left == "01:30");
    CHECK(call.fill == 1.0f);
    CHECK(call.detail == "PAD RIGHT 8m");
    CHECK(hud(601, {0, 0, -8}).detail.contains("BEHIND"));
    CHECK(hud(601, {8, 0, 0}).detail.contains("LEFT"));
    CHECK(hud(601, {0, 0, 8}).detail.contains("AHEAD"));
    CHECK(hud(1, {3, 0, 0}).detail == "ON PAD / HOLD");
    CHECK(hud(1, {3, 0, 0}).left == "00:01");
    CHECK(hud(1, {3, 0, 0}).alert);
    CHECK(hud(1, {3, 0, 0}, false).detail == "LANDING PAD");
    MatchSummaryMsg summary;
    CHECK(zombies_ui::escape_result(summary, 2) == "RUN OVER");
    summary.exfil_complete = true;
    CHECK(zombies_ui::escape_result(summary, 2) == "LEFT BEHIND");
    CHECK(zombies_ui::escape_result(summary, kNoPlayer) == "NO ESCAPES");
    summary.escaped_mask = 1u << 2;
    CHECK(zombies_ui::escape_result(summary, 2) == "YOU ESCAPED");
    CHECK(zombies_ui::escape_result(summary, 1) == "LEFT BEHIND");
}

TEST_CASE("Live traps mark their bounds and lift cables deploy only in the last five seconds",
          "[zombies][client][traps][exfil]") {
    using namespace game;
    MapMarkers map;
    map.traps.push_back({{0, 1.5f, 0}, {4, 3.4f, 6}, {4, 1.2f, 0}});
    map.exfil = ZombieZone{{0, 1.5f, 0}, {6, 3.4f, 6}};
    ZombieEconomy economy;
    std::vector<glm::vec3> positions;
    const auto hit = [&](zombies_ui::Hazard, const glm::mat4& model, glm::vec3) {
        positions.emplace_back(model[3]);
    };
    zombies_ui::submit_traps(map, economy, hit);
    CHECK(positions.empty());
    economy.power = true;
    zombies_ui::submit_traps(map, economy, hit);
    CHECK(positions.size() == 1);
    positions.clear();
    economy.traps[0].active_ticks = 60;
    zombies_ui::submit_traps(map, economy, hit);
    bool x = false, z = false;
    for (const auto& point : positions) {
        x |= std::abs(point.x) == 2.0f;
        z |= std::abs(point.z) == 3.0f;
        CHECK(point.y > 0.0f);
    }
    CHECK(x);
    CHECK(z);
    positions.clear();
    std::vector<float> solids;
    const auto cube = [&](const glm::mat4& model, glm::vec3) { solids.push_back(model[3].y); };
    zombies_ui::submit_landing(map, economy, hit, cube);
    CHECK(positions.empty());
    economy.exfil_ticks = 301;
    zombies_ui::submit_landing(map, economy, hit, cube);
    CHECK_FALSE(positions.empty());
    CHECK(solids.empty());
    economy.exfil_ticks = 300;
    zombies_ui::submit_landing(map, economy, hit, cube);
    REQUIRE_FALSE(solids.empty());
    CHECK(solids.back() > 3.0f);
    economy.exfil_ticks = 0;
    economy.exfil_complete = true;
    zombies_ui::submit_landing(map, economy, hit, cube);
    CHECK(solids.back() < 0.5f);
}

}  // namespace
