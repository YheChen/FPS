#include "game/client/tutorial.h"

#include <initializer_list>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "game/client/tutorial_range.h"
#include "game/shared/weapon.h"
#include "tests/game/arena_markers.h"

namespace {

using game::Button;
using game::Lesson;
using game::Tutorial;
using game::TutorialTick;

TEST_CASE("tutorial look ignores small motion and yaw wrapping", "[tutorial]") {
    Tutorial tutorial;
    TutorialTick tick;
    advance_tutorial(tutorial, tick);
    REQUIRE(tutorial.lesson == Lesson::Look);
    tick.command.yaw = -game::kTutorialYaw + 0.01f;
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Look);
    tick.command.yaw -= 0.2f;
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Move);
}

TEST_CASE("tutorial movement reaches the marked ledge on arena01", "[tutorial][movement]") {
    const auto arena = test::load_arena("arena01.glb");
    REQUIRE(arena);
    CHECK(arena->second.sites[1] == game::kTutorialSite);
    eng::PhysicsWorld world;
    for (const auto& [mesh, transform] : arena->first)
        world.add_static_mesh(mesh, transform);
    world.optimize();
    eng::CharacterController controller{world, game::kTutorialStart};
    Tutorial tutorial;
    TutorialTick tick;
    tick.after.position = game::kTutorialStart;
    const auto step = [&](std::initializer_list<Button> buttons) {
        tick.command.buttons = 0;
        for (const auto button : buttons)
            set_button(tick.command, button, true);
        tick.before = tick.after;
        advance_player(tick.after, tick.command, game::kTickSeconds, controller, world);
        advance_tutorial(tutorial, tick);
    };
    for (int i = 0; i < 30; ++i)
        step({});
    REQUIRE(tutorial.lesson == Lesson::Look);
    tick.command.pitch = -0.2f;
    step({});
    REQUIRE(tutorial.lesson == Lesson::Move);
    step({Button::Forward, Button::Sprint});
    REQUIRE(tutorial.lesson == Lesson::Sprint);  // At most one step per tick.
    step({Button::Forward, Button::Sprint});
    REQUIRE(tutorial.lesson == Lesson::Jump);
    step({Button::Jump});
    REQUIRE(tutorial.lesson == Lesson::Crouch);
    for (int i = 0; i < 60; ++i)
        step({});
    REQUIRE(tick.after.on_ground);
    step({Button::Crouch});
    REQUIRE(tutorial.lesson == Lesson::Slide);
    for (int i = 0; i < 30 && tick.after.velocity.z < game::kMove.max_speed; ++i)
        step({Button::Forward, Button::Sprint});
    step({Button::Crouch});
    REQUIRE(tutorial.lesson == Lesson::Mantle);
    for (int i = 0; i < 180 && tick.after.position.z < 11.7f; ++i)
        step({Button::Forward});
    step({Button::Jump});
    REQUIRE(tutorial.lesson == Lesson::Shoot);
    for (int i = 1; i < game::kMantleTicks; ++i)
        step({});
    CHECK(tick.after.on_ground);
    CHECK(tick.after.position.y == Catch::Approx(game::kTutorialLedge.y).margin(0.01f));
    const auto eye = tick.after.position + glm::vec3{0, eye_height_for(tick.after), 0};
    const auto to_target = game::kTutorialTarget - eye;
    CHECK_FALSE(world.raycast(eye, glm::normalize(to_target), glm::length(to_target)));
}

TEST_CASE("tutorial movement ignores drift, blocked actions and old moves", "[tutorial]") {
    const auto stays = [](Lesson lesson, const TutorialTick& tick) {
        CAPTURE(lesson);
        Tutorial tutorial{lesson};
        advance_tutorial(tutorial, tick);
        CHECK(tutorial.lesson == lesson);
    };
    TutorialTick tick;
    tick.after.position.x = 0.1f;  // Passive movement.
    stays(Lesson::Move, tick);
    set_button(tick.command, Button::Left, true);
    tick.before.position = tick.after.position;
    tick.after.position.y = 0.2f;
    stays(Lesson::Move, tick);
    set_button(tick.command, Button::Sprint, true);
    stays(Lesson::Sprint, tick);
    set_button(tick.command, Button::Jump, true);
    tick.after.velocity.y = 3.0f;
    stays(Lesson::Jump, tick);  // Already airborne.
    tick.before.on_ground = true;
    stays(Lesson::Mantle, tick);  // An ordinary jump.
    tick.after.velocity.y = 0.0f;
    tick.before.tech.mantle_ticks = 3;
    tick.after.tech.mantle_ticks = 2;
    stays(Lesson::Jump, tick);
    stays(Lesson::Mantle, tick);
    tick = {};
    tick.after.crouching = true;
    stays(Lesson::Crouch, tick);  // Forced under a low ceiling.
    set_button(tick.command, Button::Crouch, true);
    stays(Lesson::Slide, tick);
    tick.before.tech.slide_ticks = 3;
    tick.after.tech.slide_ticks = 2;
    stays(Lesson::Crouch, tick);
    stays(Lesson::Slide, tick);
}

TEST_CASE("tutorial checks hits, manual reloads, raised sights and accepted switches",
          "[tutorial]") {
    Tutorial tutorial{Lesson::Shoot};
    TutorialTick tick;
    set_button(tick.command, Button::Fire, true);
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Shoot);
    tick.target_hit = true;
    advance_tutorial(tutorial, tick);
    REQUIRE(tutorial.lesson == Lesson::Reload);
    tick.target_hit = false;
    tick.reload_started = true;  // An empty magazine auto-reloaded.
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Reload);
    tick = {};
    set_button(tick.command, Button::Reload, true);
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Reload);
    tick.reload_started = true;
    advance_tutorial(tutorial, tick);
    REQUIRE(tutorial.lesson == Lesson::Aim);
    tick = {};
    tick.ads_fraction = 0.5f;
    set_button(tick.command, Button::Aim, true);
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Aim);
    tick.ads_fraction = 1.0f;
    tick.after.sprinting = true;
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Aim);
    tick.after.sprinting = false;
    advance_tutorial(tutorial, tick);
    REQUIRE(tutorial.lesson == Lesson::Switch);
    tick = {};
    tick.command.weapon_slot = game::kPistolSlot;
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Switch);
    tick.switched = true;
    advance_tutorial(tutorial, tick);
    CHECK(tutorial.lesson == Lesson::Frag);
}

TEST_CASE("tutorial lets a player retry an overcooked frag and counts the release", "[tutorial]") {
    const eng::PhysicsWorld world;
    game::TrainingFrag frag;
    Tutorial tutorial{Lesson::Frag};
    TutorialTick tick;
    int bursts = 0;
    const auto step = [&](bool held) {
        set_button(tick.command, Button::Grenade, held);
        tick.frag_thrown =
            frag.step(tutorial, tick.after, tick.command, world, [&](auto, auto) { ++bursts; });
        advance_tutorial(tutorial, tick);
    };
    for (int i = 0; i < 200; ++i)
        step(true);
    step(false);
    REQUIRE(bursts == 1);
    REQUIRE(tutorial.lesson == Lesson::Frag);
    step(true);
    CHECK(tutorial.lesson == Lesson::Frag);
    step(false);
    CHECK(tutorial.lesson == Lesson::Plant);
    REQUIRE(frag.grenade);
    CHECK_FALSE(frag.grenade->in_hand);
    CHECK(frag.grenade->velocity.z > 0.0f);
}

TEST_CASE("tutorial planting requires three uninterrupted seconds at the site", "[tutorial]") {
    Tutorial tutorial{Lesson::Plant};
    TutorialTick hold;
    hold.after.position = game::kTutorialSite;
    hold.after.position.x += game::kTutorialRadius;
    hold.after.on_ground = true;
    set_button(hold.command, Button::Use, true);
    const auto interrupted = [&](const TutorialTick& tick) {
        advance_tutorial(tutorial, hold);
        REQUIRE(plant_progress(tutorial) > 0.0f);
        advance_tutorial(tutorial, tick);
        CHECK(plant_progress(tutorial) == 0.0f);
    };
    auto tick = hold;
    tick.after.position.x += 0.01f;
    interrupted(tick);
    tick = hold;
    set_button(tick.command, Button::Use, false);
    interrupted(tick);
    tick = hold;
    tick.after.on_ground = false;
    interrupted(tick);
    tick = hold;
    tick.after.velocity.z = 0.2f;
    interrupted(tick);
    for (const auto button :
         {Button::Forward, Button::Back, Button::Left, Button::Right, Button::Jump}) {
        tick = hold;
        set_button(tick.command, button, true);
        interrupted(tick);
    }
    for (int i = 0; i < 179; ++i)
        advance_tutorial(tutorial, hold);
    REQUIRE(tutorial.lesson == Lesson::Plant);
    advance_tutorial(tutorial, hold);
    REQUIRE(tutorial.lesson == Lesson::Complete);
    advance_tutorial(tutorial, {.skip = true});
    CHECK_FALSE(tutorial.skipped);
    CHECK(plant_progress(tutorial) == 1.0f);
}

TEST_CASE("any tutorial lesson can be skipped and a new attempt starts fresh", "[tutorial]") {
    for (int i = 0; i < static_cast<int>(Lesson::Complete); ++i) {
        const auto lesson = static_cast<Lesson>(i);
        CAPTURE(lesson);
        Tutorial tutorial{lesson};
        TutorialTick tick;
        tick.command.buttons = game::kButtonMask;
        advance_tutorial(tutorial, tick);
        REQUIRE(tutorial.lesson == lesson);
        if (lesson == Lesson::Plant)
            tutorial.plant_ticks = 90;
        tick.skip = true;
        advance_tutorial(tutorial, tick);
        CHECK(tutorial.lesson == Lesson::Complete);
        CHECK(tutorial.skipped);
        CHECK(plant_progress(tutorial) == 0.0f);
        tutorial = {};
        CHECK(tutorial.lesson == Lesson::Look);
        CHECK_FALSE(tutorial.skipped);
    }
}

}  // namespace
