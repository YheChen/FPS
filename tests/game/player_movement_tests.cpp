#include "game/shared/player_movement.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "engine/assets/surface.h"
#include "game/shared/door_collision.h"
#include "game/shared/input_command.h"
#include "game/shared/lift_motion.h"
#include "game/shared/map_geometry.h"
#include "game/shared/protocol.h"
#include "game/shared/traversal.h"
#include "game/shared/visibility.h"
#include "game/shared/weapon.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

namespace {

using Catch::Approx;

// Flat 40x40 m floor with its top surface at y = 0.
struct TestArena {
    eng::PhysicsWorld world;

    TestArena() {
        world.add_static_box({0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f});
        world.optimize();
    }
};

game::InputCommand command_with(std::uint8_t buttons, float yaw = 0.0f) {
    game::InputCommand command;
    command.buttons = buttons;
    command.yaw = yaw;
    return command;
}

constexpr std::uint8_t kForward = static_cast<std::uint8_t>(game::Button::Forward);
constexpr std::uint8_t kJump = static_cast<std::uint8_t>(game::Button::Jump);

game::PlayerState simulate(TestArena& arena, const std::vector<game::InputCommand>& commands,
                           const glm::vec3& start) {
    eng::CharacterController controller{arena.world, start};
    game::PlayerState state;
    state.position = start;
    for (const game::InputCommand& command : commands) {
        game::advance_player(state, command, game::kTickSeconds, controller, arena.world);
    }
    return state;
}

TEST_CASE("player falls to the floor and lands", "[movement]") {
    TestArena arena;
    const std::vector<game::InputCommand> idle(120);
    const game::PlayerState state = simulate(arena, idle, {0.0f, 3.0f, 0.0f});
    CHECK(state.on_ground);
    CHECK(state.position.y == Approx(0.0f).margin(0.02f));
}

TEST_CASE("input command button helpers round-trip", "[movement]") {
    game::InputCommand command;
    game::set_button(command, game::Button::Jump, true);
    game::set_button(command, game::Button::Fire, true);
    CHECK(game::has_button(command, game::Button::Jump));
    CHECK(game::has_button(command, game::Button::Fire));
    CHECK_FALSE(game::has_button(command, game::Button::Forward));
    game::set_button(command, game::Button::Jump, false);
    CHECK_FALSE(game::has_button(command, game::Button::Jump));
}

TEST_CASE("Carrying the LMG reduces top speed by ten percent", "[movement][weapon]") {
    TestArena arena;
    auto command = command_with(kForward);
    command.weapon_slot = game::kLmgSlot;
    const auto state =
        simulate(arena, std::vector<game::InputCommand>(90, command), {0.0f, 0.1f, 0.0f});
    CHECK(std::hypot(state.velocity.x, state.velocity.z) ==
          Approx(game::kMove.max_speed * 0.9f).margin(0.01f));
}

TEST_CASE("horizontal speed is capped at max_speed", "[movement]") {
    TestArena arena;
    std::vector<game::InputCommand> commands(30);  // settle
    for (int i = 0; i < 180; ++i) {
        commands.push_back(command_with(kForward));  // 3 s of full throttle
    }
    const game::PlayerState state = simulate(arena, commands, {0.0f, 0.1f, 0.0f});
    const float horizontal = std::hypot(state.velocity.x, state.velocity.z);
    CHECK(horizontal <= game::kMove.max_speed + 0.01f);
    CHECK(horizontal >= game::kMove.max_speed * 0.95f);
    // yaw=0 faces -Z: forward motion decreases z.
    CHECK(state.position.z < -1.0f);
}

TEST_CASE("jump reaches the configured apex height", "[movement]") {
    TestArena arena;
    eng::CharacterController controller{arena.world, {0.0f, 0.1f, 0.0f}};
    game::PlayerState state;
    state.position = {0.0f, 0.1f, 0.0f};

    // Settle onto the floor first.
    for (int i = 0; i < 30; ++i) {
        game::advance_player(state, {}, game::kTickSeconds, controller, arena.world);
    }
    REQUIRE(state.on_ground);

    float max_height = 0.0f;
    bool jumped = false;
    for (int i = 0; i < 120; ++i) {
        const game::InputCommand command = command_with(i == 0 ? kJump : 0);
        game::advance_player(state, command, game::kTickSeconds, controller, arena.world);
        if (!state.on_ground) {
            jumped = true;
        }
        max_height = std::max(max_height, state.position.y);
    }
    REQUIRE(jumped);
    // Discrete integration: apex = v^2/2g plus up to one tick of drift.
    const float expected =
        game::kMove.jump_speed * game::kMove.jump_speed / (2.0f * game::kMove.gravity);
    CHECK(max_height == Approx(expected).margin(0.15f));
    CHECK(state.on_ground);  // landed again
}

TEST_CASE("movement simulation is deterministic across runs", "[movement]") {
    // A varied input script: run, turn, jump, stop.
    std::vector<game::InputCommand> script;
    for (int i = 0; i < 240; ++i) {
        game::InputCommand command;
        command.yaw = 0.01f * static_cast<float>(i % 100);
        if (i % 3 != 0) {
            game::set_button(command, game::Button::Forward, true);
        }
        if (i % 50 == 10) {
            game::set_button(command, game::Button::Jump, true);
        }
        if (i % 7 == 0) {
            game::set_button(command, game::Button::Right, true);
        }
        script.push_back(command);
    }

    TestArena arena_a;
    TestArena arena_b;
    const game::PlayerState a = simulate(arena_a, script, {1.0f, 0.5f, 2.0f});
    const game::PlayerState b = simulate(arena_b, script, {1.0f, 0.5f, 2.0f});

    // Bit-exact equality: prediction replay (M7) depends on this.
    CHECK(std::memcmp(&a.position, &b.position, sizeof(a.position)) == 0);
    CHECK(std::memcmp(&a.velocity, &b.velocity, sizeof(a.velocity)) == 0);
    CHECK(a.on_ground == b.on_ground);
}

TEST_CASE("sprinting raises top speed, crouching lowers it", "[movement]") {
    constexpr std::uint8_t kSprint = static_cast<std::uint8_t>(game::Button::Sprint);
    constexpr std::uint16_t kCrouch = static_cast<std::uint16_t>(game::Button::Crouch);

    const auto settle_and_run = [](std::uint16_t extra_buttons) {
        TestArena arena;
        std::vector<game::InputCommand> commands(30);  // settle onto the floor
        // 60 ticks is long enough to reach top speed but short enough to stay
        // on the 40 m test floor (running off the edge would make the player
        // airborne, which disables sprint).
        for (int i = 0; i < 60; ++i) {
            game::InputCommand c;
            c.buttons = static_cast<std::uint16_t>(kForward | extra_buttons);
            commands.push_back(c);
        }
        const game::PlayerState state = simulate(arena, commands, {0.0f, 0.1f, 0.0f});
        return state;
    };

    const game::PlayerState walk = settle_and_run(0);
    const game::PlayerState sprint = settle_and_run(kSprint);
    const game::PlayerState crouch = settle_and_run(kCrouch);

    const auto speed = [](const game::PlayerState& s) {
        return std::hypot(s.velocity.x, s.velocity.z);
    };
    CHECK(speed(walk) == Approx(game::kMove.max_speed).margin(0.2f));
    CHECK(speed(sprint) ==
          Approx(game::kMove.max_speed * game::kMove.sprint_multiplier).margin(0.3f));
    CHECK(speed(crouch) ==
          Approx(game::kMove.max_speed * game::kMove.crouch_multiplier).margin(0.2f));
    CHECK(speed(sprint) > speed(walk));
    CHECK(speed(crouch) < speed(walk));
    CHECK(crouch.crouching);
    CHECK(sprint.sprinting);
    CHECK_FALSE(walk.crouching);
}

TEST_CASE("sprint requires being grounded and pushing forward", "[movement]") {
    TestArena arena;
    eng::CharacterController controller{arena.world, {0.0f, 0.1f, 0.0f}};
    game::PlayerState state;
    state.position = {0.0f, 0.1f, 0.0f};
    for (int i = 0; i < 30; ++i) {
        game::advance_player(state, {}, game::kTickSeconds, controller, arena.world);
    }
    REQUIRE(state.on_ground);

    // Sprint held but walking backwards: not sprinting.
    game::InputCommand backward;
    backward.buttons = static_cast<std::uint16_t>(static_cast<std::uint16_t>(game::Button::Back) |
                                                  static_cast<std::uint16_t>(game::Button::Sprint));
    game::advance_player(state, backward, game::kTickSeconds, controller, arena.world);
    CHECK_FALSE(state.sprinting);

    // Sprint + forward on the ground: sprinting.
    game::InputCommand forward;
    forward.buttons = static_cast<std::uint16_t>(static_cast<std::uint16_t>(game::Button::Forward) |
                                                 static_cast<std::uint16_t>(game::Button::Sprint));
    game::advance_player(state, forward, game::kTickSeconds, controller, arena.world);
    CHECK(state.sprinting);
}

TEST_CASE("a player cannot stand up under a low ceiling", "[movement]") {
    TestArena arena;
    // Slab 1.4 m above the floor: enough for a crouched player, not a
    // standing one.
    SECTION("solid ceiling") {
        arena.world.add_static_box({0.0f, 1.55f, 0.0f}, {2.0f, 0.15f, 2.0f});
    }
    SECTION("player clip") {
        const auto slab = test::box({0, 1.55f, 0}, {4, 0.3f, 4});
        arena.world.add_static_mesh(slab.mesh, slab.transform, 0, true);
    }
    arena.world.optimize();

    eng::CharacterController controller{arena.world, {0.0f, 0.1f, 0.0f}};
    game::PlayerState state;
    state.position = {0.0f, 0.1f, 0.0f};

    game::InputCommand crouch;
    game::set_button(crouch, game::Button::Crouch, true);
    for (int i = 0; i < 30; ++i) {
        game::advance_player(state, crouch, game::kTickSeconds, controller, arena.world);
    }
    REQUIRE(state.crouching);
    CHECK_FALSE(game::has_standing_headroom(state.position, arena.world));

    // Releasing crouch under the slab must NOT stand the player up.
    for (int i = 0; i < 30; ++i) {
        game::advance_player(state, {}, game::kTickSeconds, controller, arena.world);
    }
    CHECK(state.crouching);

    // Step out from under it and the player stands.
    state.position = {8.0f, 0.1f, 0.0f};
    CHECK(game::has_standing_headroom(state.position, arena.world));
    for (int i = 0; i < 5; ++i) {
        game::advance_player(state, {}, game::kTickSeconds, controller, arena.world);
    }
    CHECK_FALSE(state.crouching);
}

TEST_CASE("eye height follows the stance", "[movement]") {
    game::PlayerState standing;
    game::PlayerState crouched;
    crouched.crouching = true;
    CHECK(game::eye_height_for(standing) == Approx(game::kMove.eye_height));
    CHECK(game::eye_height_for(crouched) == Approx(game::kMove.crouch_eye_height));
    CHECK(game::eye_height_for(crouched) < game::eye_height_for(standing));
}

TEST_CASE("raycast hits the floor with an upward normal", "[physics]") {
    TestArena arena;
    const auto hit = arena.world.raycast({0.0f, 5.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
    REQUIRE(hit.has_value());
    CHECK(hit->distance == Approx(5.0f).margin(1e-3f));
    CHECK(hit->normal.y == Approx(1.0f).margin(1e-3f));
    CHECK_FALSE(arena.world.raycast({0.0f, 5.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 20.0f).has_value());
}

TEST_CASE("a sprint slide boosts once, slows down and cannot restart on cooldown",
          "[movement][slide]") {
    TestArena arena;
    game::PlayerState state;
    state.position.z = 14.0f;
    state.on_ground = true;
    eng::CharacterController controller{arena.world, state.position};
    auto sprint = command_with(kForward);
    game::set_button(sprint, game::Button::Sprint, true);
    auto crouch = sprint;
    game::set_button(crouch, game::Button::Crouch, true);
    const auto tick = [&](const game::InputCommand& cmd) {
        game::advance_player(state, cmd, game::kTickSeconds, controller, arena.world);
        return -state.velocity.z;
    };
    for (int i = 0; i < 30; ++i) {
        tick(sprint);
    }
    const float running = -state.velocity.z;
    REQUIRE(state.sprinting);
    float speed = tick(crouch);
    REQUIRE(speed > running);
    REQUIRE(state.crouching);
    REQUIRE(state.tech.slide_cooldown == game::kSlideCooldownTicks);
    for (int i = 1; i < game::kSlideTicks; ++i) {
        REQUIRE(state.tech.slide_ticks > 0);
        const float next = tick(crouch);
        CHECK(next < speed);
        speed = next;
    }
    CHECK(state.tech.slide_ticks == 0);
    CHECK(speed < running);
    for (int i = 0; i < 15; ++i) {
        tick(sprint);
    }
    REQUIRE(state.sprinting);
    REQUIRE(-state.velocity.z > game::kMove.max_speed);
    CHECK(tick(crouch) < running);
    CHECK(state.tech.slide_ticks == 0);
    REQUIRE(state.tech.slide_cooldown > 0);
    for (int i = 0; i < 45; ++i) {
        tick(sprint);
    }
    REQUIRE(state.tech.slide_cooldown == 0);
    CHECK(tick(crouch) > running);
}

TEST_CASE("a downhill slide carries more speed than a level one", "[movement][slide]") {
    const auto speed = [](float tilt, bool player_clip = false) {
        TestArena arena;
        const auto ramp = test::box({0, 4, 0}, {12, 0.4f, 6}, tilt);
        arena.world.add_static_mesh(ramp.mesh, ramp.transform, 0, player_clip);
        arena.world.optimize();
        game::PlayerState state;
        state.position.y = 4.5f;
        eng::CharacterController controller{arena.world, state.position};
        for (int tick = 0; tick < 30; ++tick) {
            game::advance_player(state, {}, game::kTickSeconds, controller, arena.world);
        }
        REQUIRE(state.on_ground);
        state.sprinting = true;
        state.velocity = {8, 0, 0};
        game::InputCommand command;
        game::set_button(command, game::Button::Crouch, true);
        game::advance_player(state, command, game::kTickSeconds, controller, arena.world);
        REQUIRE(state.tech.slide_ticks > 0);
        return state.velocity.x;
    };
    const auto flat = speed(0.0f);
    const auto downhill = speed(-16.0f);
    CHECK(downhill > flat);
    CHECK(speed(-16.0f, true) == Approx(downhill));
}

TEST_CASE("a mantle lifts then crosses a ledge in a fixed number of ticks", "[movement][mantle]") {
    TestArena arena;
    arena.world.add_static_box({0, 0.65f, -1.6f}, {2, 0.65f, 1});
    arena.world.optimize();
    game::PlayerState state;
    state.on_ground = true;
    eng::CharacterController controller{arena.world, state.position};
    game::advance_player(state, command_with(kJump), game::kTickSeconds, controller, arena.world);
    REQUIRE(state.tech.mantle_ticks == game::kMantleTicks - 1);
    CHECK(state.position.y > 0.0f);
    CHECK(state.position.y < 1.3f);
    CHECK_FALSE(state.on_ground);
    const auto target = state.tech.mantle_target;
    for (int i = 1; i < game::kMantleTicks; ++i) {
        game::advance_player(state, {}, game::kTickSeconds, controller, arena.world);
    }
    CHECK(state.tech.mantle_ticks == 0);
    CHECK(state.position == target);
    CHECK(state.position.y == Approx(1.3f).margin(0.01f));
    CHECK(state.position.z < -0.6f);
    CHECK(state.on_ground);
    CHECK(controller.position() == state.position);
}

TEST_CASE("mantling checks the jump edge, step height, reach and capsule clearance",
          "[movement][mantle]") {
    TestArena arena;
    float height = 1.0f;
    game::PlayerState state;
    state.on_ground = true;
    SECTION("step") {
        height = 0.3f;
    }
    SECTION("wall above reach") {
        height = 1.45f;
    }
    SECTION("held jump") {
        state.tech.jump_held = true;
    }
    SECTION("ledge too far away") {
        state.position.z = 1.0f;
    }
    SECTION("overhang clips a shoulder, missing the centre ray") {
        arena.world.add_static_box({0.4f, 2.3f, -1.0f}, {0.2f, 0.15f, 0.3f});
    }
    SECTION("ceiling blocks the initial lift") {
        arena.world.add_static_box({0.0f, 2.3f, 0.0f}, {1.0f, 0.15f, 0.2f});
    }
    arena.world.add_static_box({0, height * 0.5f, -1.6f}, {2, height * 0.5f, 1});
    arena.world.optimize();
    eng::CharacterController controller{arena.world, state.position};
    game::advance_player(state, command_with(kJump), game::kTickSeconds, controller, arena.world);
    CHECK(state.tech.mantle_ticks == 0);
    CHECK(state.velocity.y > 0.0f);
}

TEST_CASE("air strafing adds speed across the current heading but remains bounded",
          "[movement][air]") {
    TestArena arena;
    game::PlayerState state;
    state.position.y = 20.0f;
    state.velocity.z = -9.0f;
    eng::CharacterController controller{arena.world, state.position};
    game::InputCommand command;
    game::set_button(command, game::Button::Right, true);
    for (int i = 0; i < 24; ++i) {
        game::advance_player(state, command, game::kTickSeconds, controller, arena.world);
    }
    CHECK(state.velocity.x > 4.0f);
    CHECK(state.velocity.z == Approx(-9.0f));
    CHECK(glm::length(glm::vec2{state.velocity.x, state.velocity.z}) > 9.0f);
    state.velocity = {0.0f, 0.0f, -game::kMove.max_air_speed};
    game::advance_player(state, command, game::kTickSeconds, controller, arena.world);
    CHECK(state.velocity.x > 0.0f);
    CHECK(std::hypot(state.velocity.x, state.velocity.z) == Approx(game::kMove.max_air_speed));
}

TEST_CASE("both arena03 pads clear the walls and land on target from the centre or rim",
          "[movement][traversal]") {
    const auto arena = test::load_arena("arena03.glb");
    REQUIRE(arena);
    eng::PhysicsWorld world;
    game::add_map_collision(world, arena->first);
    const auto& traversal = arena->second.traversal;
    REQUIRE(traversal.pads.size() == 2);
    for (const auto& pad : traversal.pads) {
        for (float offset : {-0.85f, 0.0f, 0.85f}) {
            CAPTURE(pad.position.z, offset);
            game::PlayerState player;
            player.position = pad.position + glm::vec3{0.0f, 0.0f, offset};
            player.on_ground = true;
            eng::CharacterController controller{world, player.position};
            game::InputCommand command;
            command.weapon_slot = game::kLmgSlot;  // lowest air speed cap
            const auto step = [&] {
                return game::advance_player(player, command, game::kTickSeconds, controller, world,
                                            game::kMove, traversal);
            };
            REQUIRE(step().launched);
            REQUIRE_FALSE(player.on_ground);
            for (int tick = 0; tick < 150 && !player.on_ground; ++tick) {
                REQUIRE_FALSE(step().launched);
            }
            REQUIRE(player.on_ground);
            CHECK(glm::distance(player.position, pad.target) < 0.5f);
        }
    }
}

TEST_CASE("opening a solid door clears the path and reveals an opponent",
          "[movement][door][visibility]") {
    TestArena arena;
    const game::Door leaves[] = {{{0, 1.75f, -1}, {1.8f, 3.5f, 0.1f}},
                                 {{4, 1.75f, -1}, {1.8f, 3.5f, 0.1f}, true}};
    game::DoorCollision doors;
    doors.install(arena.world, leaves);
    game::VisibilityQuery query;
    query.viewer.flags = query.target.flags = game::kFlagAlive | game::kFlagOnGround;
    query.target.player_id = 1;
    query.target.position.z = -5.0f;
    std::uint32_t rays = 0;
    const std::vector<game::InputCommand> walk(40, command_with(kForward));
    const auto wood = arena.world.raycast({0, 1, 0}, {0, 0, -1}, 2.0f);
    REQUIRE(wood);
    CHECK(wood->material == static_cast<std::uint32_t>(eng::Surface::Wood));
    CHECK_FALSE(game::should_replicate(query, arena.world, {}, rays));
    CHECK(simulate(arena, walk, {}).position.z > -0.6f);
    doors.apply(arena.world, 1);
    CHECK(game::should_replicate(query, arena.world, {}, rays));
    CHECK(simulate(arena, walk, {}).position.z < -2.0f);
    const auto metal = arena.world.raycast({4, 1, 0}, {0, 0, -1}, 2.0f);
    REQUIRE(metal);
    CHECK(metal->material == static_cast<std::uint32_t>(eng::Surface::Metal));
    doors.apply(arena.world, 2);
    CHECK_FALSE(game::should_replicate(query, arena.world, {}, rays));
    CHECK_FALSE(arena.world.raycast({4, 1, 0}, {0, 0, -1}, 2.0f));
}

TEST_CASE("ladder movement requires facing the rungs and jump lets go", "[movement][ladder]") {
    TestArena arena;
    game::Traversal traversal;
    traversal.ladders.push_back({{0, 2, 0}, {1.5f, 4, 1}});
    game::PlayerState player;
    player.on_ground = true;
    eng::CharacterController controller{arena.world, player.position};
    const auto move = [&](game::InputCommand command, int ticks) {
        for (int i = 0; i < ticks; ++i)
            game::advance_player(player, command, game::kTickSeconds, controller, arena.world,
                                 game::kMove, traversal);
    };
    SECTION("facing away walks normally") {
        move(command_with(kForward, glm::radians(180.0f)), 20);
        CHECK(player.position.y == Approx(0.0f).margin(0.02f));
        CHECK(player.position.z > 1.0f);
    }
    SECTION("climb, hold, descend, let go") {
        move(command_with(kForward), 40);
        CHECK(player.position.y == Approx(2.0f).margin(0.02f));
        CHECK_FALSE(player.on_ground);
        move({}, 12);
        CHECK(player.position.y == Approx(2.0f).margin(0.02f));
        move(command_with(static_cast<std::uint8_t>(game::Button::Back)), 20);
        CHECK(player.position.y == Approx(1.0f).margin(0.02f));
        move(command_with(kJump), 1);
        CHECK(player.velocity.z > 0.0f);
        move({}, 70);
        CHECK(player.on_ground);
        CHECK(player.position.z > 0.5f);
    }
    SECTION("a blocked landing cannot pull the player through a ceiling") {
        arena.world.add_static_box({0, 3.9f, -2}, {2, 0.1f, 1.5f});
        arena.world.add_static_box({0, 5.5f, -2}, {2, 0.1f, 1.5f});
        move(command_with(kForward), 100);
        CHECK(player.position.y == Approx(4.0f).margin(0.02f));
        CHECK(player.position.z == Approx(0.0f).margin(0.02f));
        CHECK(player.tech.mantle_ticks == 0);
        CHECK_FALSE(player.on_ground);
    }
}

TEST_CASE("both Twinspan ladders mantle onto the upper floor", "[movement][ladder]") {
    const auto arena = test::load_arena("twinspan.glb");
    REQUIRE(arena);
    eng::PhysicsWorld world;
    game::add_map_collision(world, arena->first);
    const auto& traversal = arena->second.traversal;
    REQUIRE(traversal.ladders.size() == 2);
    for (const auto& ladder : traversal.ladders) {
        CAPTURE(ladder.center.x);
        game::PlayerState player;
        player.position = ladder.center + ladder.outward * 1.5f;
        player.position.y -= ladder.size.y * 0.5f;
        player.on_ground = true;
        eng::CharacterController controller{world, player.position};
        int mantle_ticks = 0;
        for (std::uint32_t tick = 1; tick <= 110; ++tick) {
            game::advance_player(player, command_with(kForward), game::kTickSeconds, controller,
                                 world, game::kMove, traversal, tick);
            if (player.tech.mantle_ticks > 0)
                ++mantle_ticks;
            if (mantle_ticks > 0 && player.on_ground)
                break;
        }
        CHECK(mantle_ticks == game::kMantleTicks - 1);
        CHECK(player.on_ground);
        CHECK(player.position.y == Approx(4.2f).margin(0.02f));
        CHECK(player.position.z < 6.0f);
        const auto back = command_with(static_cast<std::uint8_t>(game::Button::Back));
        bool descended = false;
        for (int tick = 0; tick < 115; ++tick) {
            game::advance_player(player, back, game::kTickSeconds, controller, world, game::kMove,
                                 traversal);
            if (player.velocity.y == -game::kLadderSpeed)
                descended = true;
        }
        CHECK(descended);
        CHECK(player.position.y == Approx(0.0f).margin(0.02f));
        CHECK(player.on_ground);
    }
}

TEST_CASE("a lift carries a grounded rider up and down and moves ray collision",
          "[movement][lift]") {
    TestArena arena;
    game::Traversal traversal;
    const game::Lift lift{{0, -0.12f, 0}, {2.4f, 0.24f, 2.4f}, {0, 4.08f, 0}};
    traversal.lifts.push_back(lift);
    game::install_lifts(arena.world, traversal);
    game::PlayerState player;
    player.position.x = 0.5f;
    eng::CharacterController controller{arena.world, player.position};
    for (std::uint32_t tick = 1; tick <= game::kLiftCycleTicks; ++tick) {
        CAPTURE(tick);
        game::advance_player(player, {}, game::kTickSeconds, controller, arena.world, game::kMove,
                             traversal, tick);
        const float deck = game::lift_position(lift, tick).y + lift.size.y * 0.5f;
        REQUIRE(player.on_ground);
        REQUIRE(player.position.y == Approx(deck).margin(0.02f));
        REQUIRE(player.position.x == Approx(0.5f).margin(0.01f));
        const auto hit = arena.world.raycast({0, 6, 0}, {0, -1, 0}, 7.0f);
        REQUIRE(hit);
        REQUIRE(hit->position.y == Approx(deck).margin(0.001f));
    }
    CHECK(arena.world.body_count() == 2);
}

TEST_CASE("teleporting redirects speed and facing and blocks the return gate for half a second",
          "[movement][traversal]") {
    TestArena arena;
    const glm::vec3 entry{0.0f};
    const glm::vec3 exit{10.0f, 0.0f, 0.0f};
    const float facing = glm::radians(90.0f);
    game::Traversal traversal;
    traversal.teleporters = {{entry, exit, facing}, {exit, entry, 0.0f}};
    game::PlayerState state{entry, {0.0f, 0.0f, -game::kMove.max_speed}, true};
    eng::CharacterController controller{arena.world, entry};
    auto command = command_with(kForward);
    const auto step = [&] {
        return game::advance_player(state, command, game::kTickSeconds, controller, arena.world,
                                    game::kMove, traversal);
    };
    auto walking = state;
    game::advance_player(walking, command, game::kTickSeconds, controller, arena.world);
    REQUIRE(step().exit_yaw == facing);
    CHECK(state.position == exit);
    CHECK(controller.position() == exit);
    CHECK(glm::length(state.velocity) == Approx(glm::length(walking.velocity)));
    CHECK(state.velocity.x == Approx(game::kMove.max_speed));
    CHECK(state.velocity.z == Approx(0.0f).margin(1e-5f));
    CHECK(state.tech.teleport_cooldown == game::kTeleportCooldownTicks);

    // Stop on top of the second gate. The tick on which the timer
    // expires should be the first one that can send us back.
    command = {};
    for (int i = 1; i < game::kTeleportCooldownTicks; ++i) {
        REQUIRE_FALSE(step().exit_yaw);
        CHECK(state.tech.teleport_cooldown == game::kTeleportCooldownTicks - i);
    }
    REQUIRE(step().exit_yaw == 0.0f);
    CHECK(state.position == entry);
}

}  // namespace

TEST_CASE("An infected player's movement cap is fifteen percent faster", "[movement][party]") {
    TestArena arena;
    game::PlayerState state;
    state.infected = true;
    state.position = {0, 0.1f, 0};
    eng::CharacterController controller{arena.world, state.position};
    auto forward = command_with(kForward);
    forward.weapon_slot = game::kKnifeSlot;
    for (int i = 0; i < 90; ++i)
        game::advance_player(state, forward, game::kTickSeconds, controller, arena.world);
    CHECK(-state.velocity.z == Approx(game::kMove.max_speed * 1.15f).margin(0.01f));
}
