#include "game/client/zombie_animation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/client/horde_batch.h"
#include "game/client/horde_benchmark.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/box_map.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

namespace {
using namespace game;

TEST_CASE("the strike meets its target on the server transition for every kind",
          "[zombies][animation]") {
    for (const auto& actor : horde_preview()) {
        auto pose = actor;
        pose.state = ZombieState::WindUp;
        pose.flash = true;  // damage cannot hide a warning
        for (auto action : {BossAction::Slam, BossAction::Charge}) {
            pose.action = action;
            pose.state_age = windup_duration(pose) / 2.0;
            const auto warning = zombie_animation(pose, 10.0f);
            REQUIRE(warning.clip == "attack");
            CHECK(warning.phase == 0.25f);
            pose.state_age = windup_duration(pose);
            const auto strike = zombie_animation(pose, 0.0f);
            CHECK(strike.phase == 0.5f);
            auto recovery = pose;
            recovery.state = ZombieState::Recover;
            recovery.state_age = 0;
            CHECK(zombie_animation(recovery, 30.0f).phase == strike.phase);
            recovery.state_age = zombie_recovery_ticks(pose.kind);
            CHECK(zombie_animation(recovery, 0.0f).phase == 1.0f);
        }
    }
}

TEST_CASE("hits use their own snapshot time and a fall completes before fading out",
          "[zombies][animation]") {
    ZombieTracks track;
    ZombieView view;
    view.serial = 7;
    track.push(4, std::array{view});
    view.flash = true;
    track.push(7, std::array{view});
    track.push(10, std::array{view});
    view.state = ZombieState::Dying;
    track.push(13, std::array{view});
    const auto poses = track.sample(10.0);
    REQUIRE(poses.size() == 1);
    const auto hit = zombie_animation(poses.front(), 20.0f);
    CHECK(hit.clip == "hit");
    CHECK(hit.phase == 0.5f);
    const auto dying = track.sample(13.0);
    REQUIRE(dying.size() == 1);
    auto pose = dying.front();
    const auto fall = zombie_animation(pose, 0.0f);
    CHECK(fall.clip == "death");
    CHECK(fall.opacity == 1.0f);
    pose.state_age = kZombieDyingTicks - 5;
    const auto fading = zombie_animation(pose, 0.0f);
    CHECK(fading.phase == 1.0f);
    CHECK(fading.opacity < 1.0f);
    CHECK(fading.opacity > 0.0f);
    pose.state_age = kZombieDyingTicks;
    CHECK(zombie_animation(pose, 0.0f).opacity == 0.0f);
}

TEST_CASE("replay poses use window timing and walkers have stable variants",
          "[zombies][animation]") {
    Zombie z;
    z.state = ZombieState::Climb;
    z.state_ticks = kZombieClimbTicks / 2;
    auto pose = zombie_pose(z);
    CHECK(zombie_animation(pose, 1.0f).clip == "climb");
    CHECK(zombie_animation(pose, 1.0f).phase == 0.5f);
    pose.state = ZombieState::Tear;
    CHECK(zombie_animation(pose, 1.0f).clip == "attack");
    pose.state = ZombieState::Chasing;
    std::set<float> reds;
    for (std::uint16_t serial = 1; serial <= 8; ++serial) {
        pose.serial = serial;
        auto walk = zombie_animation(pose, 0.0f);
        CHECK(walk.clip == "walk");
        CHECK(walk.tint == zombie_animation(pose, 2.0f).tint);
        reds.insert(walk.tint.r);
    }
    CHECK(reds.size() == 3);
    pose.kind = ZombieKind::Runner;
    CHECK(zombie_animation(pose, 0.0f).clip == "run");
    pose.kind = ZombieKind::Boss;
    pose.state = ZombieState::Charging;
    CHECK(zombie_animation(pose, 0.0f).lean > 0.0f);
}

TEST_CASE("the stationary benchmark includes 48 visible actors and near and far rows",
          "[zombies][atlas]") {
    const auto camera = horde_camera();
    const auto actors = horde_preview();
    const auto projection = camera.view_projection();
    REQUIRE(validate_box_map(horde_stage()).empty());
    REQUIRE(actors.size() == 48);
    std::size_t near_count = 0;
    std::set<std::uint16_t> serials;
    std::set<ZombieKind> kinds;
    for (const auto& pose : actors) {
        for (const float height : {0.0f, zombie_height(pose.kind)}) {
            const auto p = projection * glm::vec4{pose.feet + glm::vec3{0, height, 0}, 1.0f};
            CHECK(p.w > 0.0f);
            CHECK(glm::all(glm::lessThan(glm::abs(glm::vec3{p}), glm::vec3{p.w})));
        }
        serials.insert(pose.serial);
        kinds.insert(pose.kind);
        if (detailed_zombie(pose.feet, camera.position))
            ++near_count;
    }
    CHECK(serials.size() == actors.size());
    CHECK(kinds.size() == 6);
    CHECK(near_count > 0);
    CHECK(near_count < actors.size());
}
}  // namespace
