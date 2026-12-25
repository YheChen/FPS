#include "game/shared/prediction.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "game/shared/door_collision.h"
#include "game/shared/footsteps.h"
#include "game/shared/house_rules.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/traversal.h"

namespace {

using Catch::Approx;

struct TestArena {
    eng::PhysicsWorld world;
    TestArena() {
        world.add_static_box({0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f});
        world.optimize();
    }
};

game::InputCommand forward_command(std::uint32_t seq) {
    game::InputCommand c;
    c.sequence = seq;
    game::set_button(c, game::Button::Forward, true);
    return c;
}

// An authoritative "server" running the same shared movement code.
struct FakeServer {
    eng::CharacterController controller;
    game::PlayerState state;
    std::uint32_t last_processed = 0;
    game::MoveConfig movement;

    FakeServer(eng::PhysicsWorld& world, const glm::vec3& spawn, const game::HouseRules& rules = {})
        : controller(world, spawn), movement(game::move_config(rules)) {
        state.position = spawn;
    }

    void process(eng::PhysicsWorld& world, const game::InputCommand& command,
                 const game::Traversal& traversal = {}) {
        game::advance_player(state, command, game::kTickSeconds, controller, world, movement,
                             traversal);
        last_processed = command.sequence;
    }
};

TEST_CASE("prediction matches the server exactly on a clean network", "[prediction]") {
    TestArena arena;
    const glm::vec3 spawn{0.0f, 0.1f, 0.0f};
    game::Prediction prediction{arena.world, spawn};
    FakeServer server{arena.world, spawn};

    // Client predicts and the server processes the same inputs with a
    // 5-tick delay; every reconcile must produce ~zero error.
    std::vector<game::InputCommand> sent;
    float max_error = 0.0f;
    for (std::uint32_t seq = 1; seq <= 120; ++seq) {
        const auto command = forward_command(seq);
        prediction.tick(command);
        sent.push_back(command);

        if (seq >= 5) {
            server.process(arena.world, sent[seq - 5]);
            const auto result = prediction.reconcile(server.state.position, server.state.velocity,
                                                     server.state.on_ground, server.last_processed);
            max_error = std::max(max_error, result.error_meters);
        }
    }
    CHECK(max_error == Approx(0.0f).margin(1e-5f));
    CHECK(prediction.pending().size() == 4);  // the in-flight tail
}

TEST_CASE("Use predicts one door edge and an authoritative refusal survives replay",
          "[prediction][door]") {
    TestArena local;
    game::Traversal traversal;
    traversal.doors.push_back({{0, 1.75f, -1.5f}, {1.8f, 3.5f, 0.1f}});
    game::DoorCollision doors;
    doors.install(local.world, traversal.doors);
    game::Prediction prediction{local.world, {}, traversal};
    prediction.track_doors(doors, 0);
    const auto start = prediction.state();
    game::InputCommand command{};
    command.sequence = 1;
    game::set_button(command, game::Button::Use, true);
    prediction.tick(command);
    REQUIRE(prediction.open_doors() == 1);
    const auto acknowledged = prediction.state();
    ++command.sequence;
    prediction.tick(command);
    CHECK(prediction.open_doors() == 1);
    prediction.track_doors(doors, 0);
    CHECK(prediction.reconcile(start, 0, std::nullopt, 10).replayed == 2);
    CHECK(prediction.open_doors() == 1);
    CHECK_FALSE(local.world.raycast({0, 1, 0}, {0, 0, -1}, 2.0f));
    prediction.track_doors(doors, 0);
    CHECK(prediction.reconcile(acknowledged, 1, std::nullopt, 11).replayed == 1);
    CHECK(prediction.open_doors() == 0);
    CHECK(local.world.raycast({0, 1, 0}, {0, 0, -1}, 2.0f));
    ++command.sequence;
    prediction.tick(command);
    CHECK(prediction.open_doors() == 0);
}

TEST_CASE("replaying the first open-door snapshot removes the block even at 150 ms each way",
          "[prediction][door]") {
    TestArena local;
    TestArena remote;
    const game::Door leaves[] = {{{0, 1.75f, -0.9f}, {1.8f, 3.5f, 0.1f}}};
    game::DoorCollision local_doors;
    game::DoorCollision remote_doors;
    local_doors.install(local.world, leaves);
    remote_doors.install(remote.world, leaves);
    game::Prediction prediction{local.world, {}};
    FakeServer server{remote.world, {}};
    // Only the server knows the door opened on input 1. At 60 Hz and
    // 150 ms each way, its first 20 Hz update arrives 18 commands later.
    constexpr std::uint32_t delay = 9;
    constexpr std::uint32_t first = game::kSnapshotDivisor + 2 * delay;
    for (std::uint32_t seq = 1; seq <= first + game::kSnapshotDivisor; ++seq) {
        prediction.tick(forward_command(seq));
        if (seq <= 2 * delay)
            continue;
        const auto ack = seq - 2 * delay;
        remote_doors.apply(remote.world, 1);
        server.process(remote.world, forward_command(ack));
        if (ack % game::kSnapshotDivisor != 0)
            continue;
        local_doors.apply(local.world, 1);
        const auto result = prediction.reconcile(server.state, ack, std::nullopt, ack + delay);
        CHECK(result.replayed == 2 * delay);
        if (seq == first) {
            CHECK(result.error_meters == Approx(1.103f).margin(0.01f));
            CHECK(prediction.state().position.z < -0.9f);
        } else {
            CHECK_FALSE(result.corrected);
        }
    }
}

TEST_CASE("replay from mid-climb starts the same mantle on the same tick", "[prediction][ladder]") {
    TestArena arena;
    arena.world.add_static_box({0, 3.9f, -2}, {2, 0.1f, 1.5f});
    game::Traversal traversal;
    traversal.ladders.push_back({{0, 2, 0}, {1.5f, 4, 1}});
    game::Prediction prediction{arena.world, {}, traversal};
    FakeServer server{arena.world, {}};
    game::PlayerState climbing;
    for (std::uint32_t seq = 1; seq <= 60; ++seq) {
        const auto command = forward_command(seq);
        prediction.tick(command);
        server.process(arena.world, command, traversal);
        if (seq == 48)
            climbing = server.state;
    }
    REQUIRE(climbing.tech.mantle_ticks == 0);
    REQUIRE(climbing.velocity.y == Approx(game::kLadderSpeed));
    REQUIRE(server.state.tech.mantle_ticks > 0);
    const auto result = prediction.reconcile(climbing, 48, std::nullopt, 48);
    CHECK(result.replayed == 12);
    CHECK_FALSE(result.corrected);
    CHECK(prediction.state().tech.mantle_ticks == server.state.tech.mantle_ticks);
    CHECK(prediction.state().tech.mantle_target == server.state.tech.mantle_target);
    CHECK(prediction.state().position == server.state.position);
}

TEST_CASE("a mid-ride acknowledgement corrects the lift clock and replays at each deck height",
          "[prediction][lift]") {
    TestArena local;
    TestArena remote;
    game::Traversal traversal;
    traversal.lifts.push_back({{0, -0.12f, 0}, {2.4f, 0.24f, 2.4f}, {0, 4.08f, 0}});
    game::Prediction prediction{local.world, {}, traversal};
    FakeServer server{remote.world, {}};
    // The server repeated a held command for nine ticks (150 ms) before
    // processing the first input. Both players start on the lower landing.
    constexpr std::uint32_t delay = 9;
    constexpr std::uint32_t start = game::kLiftDwellTicks - 1;
    prediction.reset({}, false, start - delay);
    std::vector<game::PlayerState> snapshots;
    for (std::uint32_t seq = 1; seq <= 510; ++seq) {
        game::InputCommand command;
        command.sequence = seq;
        prediction.tick(command);
        game::advance_player(server.state, command, game::kTickSeconds, server.controller,
                             remote.world, server.movement, traversal, start + seq);
        snapshots.push_back(server.state);
        if (seq < 60 || seq % 30 != 0)
            continue;
        CAPTURE(seq);
        const auto ack = seq - delay;
        const auto result =
            prediction.reconcile(snapshots[ack - 1], ack, std::nullopt, start + ack);
        REQUIRE(result.replayed == delay);
        REQUIRE(prediction.predicted_tick() == start + seq);
        if (seq == 60) {
            CHECK(result.error_meters == Approx(0.21f).margin(0.001f));
            CHECK(prediction.smoothing_offset().y == Approx(-0.21f).margin(0.001f));
        } else {
            CHECK_FALSE(result.corrected);
        }
        REQUIRE(prediction.state().position == server.state.position);
        REQUIRE(prediction.state().on_ground);
        const auto deck = local.world.raycast({0, 6, 0}, {0, -1, 0}, 7.0f);
        REQUIRE(deck);
        CHECK(deck->position.y == Approx(server.state.position.y).margin(0.02f));
    }
    // Even a fully acknowledged snapshot must reposition world collision.
    const auto result = prediction.reconcile(snapshots[180], 510, std::nullopt,
                                             game::kLiftCycleTicks + start + 181);
    CHECK(result.replayed == 0);
    const auto deck = local.world.raycast({0, 6, 0}, {0, -1, 0}, 7.0f);
    REQUIRE(deck);
    CHECK(deck->position.y == Approx(4.2f).margin(0.001f));
}

TEST_CASE("house rules scale speed, gravity and jump height without changing the defaults",
          "[prediction][movement][rules]") {
    CHECK(game::move_config({}) == game::kMove);
    game::HouseRules rules;
    rules.speed_scale = 1.5f;
    rules.gravity_scale = 0.5f;
    rules.jump_scale = 2.0f;
    const auto movement = game::move_config(rules);
    CHECK(movement.max_speed == 9.0f);
    CHECK(movement.max_air_speed == 18.0f);
    CHECK(movement.max_slide_speed == 22.5f);
    CHECK(movement.gravity == 10.0f);
    CHECK(movement.jump_speed == Approx(7.0f * std::sqrt(2.0f)));
    // Hearing and visibility use the same gait even in a faster match.
    CHECK(game::footstep_hearing_range(9.0f, false, false, movement) ==
          game::footstep_hearing_range(6.0f, false));
}

TEST_CASE("prediction replays 150 ms of inputs under low gravity and 1.5x speed",
          "[prediction][movement][rules]") {
    TestArena arena;
    game::HouseRules rules;
    rules.gravity_scale = 0.5f;
    rules.speed_scale = 1.5f;
    const glm::vec3 spawn{0.0f, 0.1f, 12.0f};
    game::Prediction prediction{arena.world, spawn, {}, game::move_config(rules)};
    FakeServer server{arena.world, spawn, rules};
    constexpr std::uint32_t delay = 9;
    std::vector<game::PlayerState> snapshots;
    float highest = 0.0f;
    for (std::uint32_t seq = 1; seq <= 130; ++seq) {
        CAPTURE(seq);
        auto command = forward_command(seq);
        game::set_button(command, game::Button::Jump, seq == 30);
        prediction.tick(command);
        server.process(arena.world, command);
        highest = std::max(highest, server.state.position.y);
        snapshots.push_back(server.state);
        if (seq > delay) {
            const auto ack = seq - delay;
            const auto result = prediction.reconcile(snapshots[ack - 1], ack);
            CHECK_FALSE(result.corrected);
            CHECK(result.replayed == delay);
            CHECK(result.error_meters == 0.0f);
        }
        CHECK(prediction.state().position == server.state.position);
        CHECK(prediction.state().velocity == server.state.velocity);
    }
    CHECK(highest > 2.2f);
    CHECK(server.state.on_ground);
    CHECK(-server.state.velocity.z == Approx(9.0f).margin(0.01f));
}

TEST_CASE("low gravity jump pads preserve their landing through delayed reconciliation",
          "[prediction][traversal][rules]") {
    TestArena arena;
    game::HouseRules rules;
    rules.gravity_scale = 0.5f;
    rules.speed_scale = 1.5f;
    game::Traversal map;
    map.pads.push_back(game::make_jump_pad({0, 0, 0}, {0, 0, -10}));
    const glm::vec3 spawn{0.0f, 0.1f, 0.6f};
    game::Prediction prediction{arena.world, spawn, map, game::move_config(rules)};
    FakeServer server{arena.world, spawn, rules};
    auto traversal = map;
    game::configure_jump_pads(traversal, server.movement);
    REQUIRE(traversal.pads.front().flight_seconds > map.pads.front().flight_seconds);
    std::vector<game::PlayerState> snapshots;
    bool launched = false;
    bool landed = false;
    constexpr std::uint32_t delay = 9;
    for (std::uint32_t seq = 1; seq <= 110; ++seq) {
        CAPTURE(seq);
        game::InputCommand command;
        command.sequence = seq;
        if (prediction.tick(command).launched)
            launched = true;
        server.process(arena.world, command, traversal);
        // Check the landing tick. On later ticks the player coasts along
        // the floor until ground friction dissipates the launch velocity.
        if (launched && !landed && server.state.on_ground) {
            CHECK(glm::distance(server.state.position, map.pads.front().target) < 0.5f);
            landed = true;
        }
        snapshots.push_back(server.state);
        if (seq <= delay)
            continue;
        const auto ack = seq - delay;
        const auto result = prediction.reconcile(snapshots[ack - 1], ack);
        CHECK(result.error_meters == 0.0f);
        CHECK(prediction.state().position == server.state.position);
        CHECK(prediction.state().velocity == server.state.velocity);
    }
    REQUIRE(launched);
    REQUIRE(landed);
    CHECK(server.state.on_ground);
}

TEST_CASE("reconciliation converges after a forced server correction", "[prediction]") {
    TestArena arena;
    const glm::vec3 spawn{0.0f, 0.1f, 0.0f};
    game::Prediction prediction{arena.world, spawn};
    FakeServer server{arena.world, spawn};

    for (std::uint32_t seq = 1; seq <= 30; ++seq) {
        const auto command = forward_command(seq);
        prediction.tick(command);
        server.process(arena.world, command);
    }

    // The server disagrees (e.g. it rejected some movement): teleport its
    // state sideways, then reconcile.
    server.state.position.x += 0.8f;
    auto result = prediction.reconcile(server.state.position, server.state.velocity,
                                       server.state.on_ground, server.last_processed);
    CHECK(result.corrected);
    CHECK(result.error_meters == Approx(0.8f).margin(0.05f));
    // Prediction adopted the server state (no pending inputs remained).
    CHECK(prediction.state().position.x == Approx(server.state.position.x).margin(1e-4f));
    // The visual offset hides the correction, then decays away.
    CHECK(glm::length(prediction.smoothing_offset()) == Approx(0.8f).margin(0.05f));
    for (int i = 0; i < 120; ++i) {
        prediction.update_smoothing(game::kTickSeconds);
    }
    CHECK(glm::length(prediction.smoothing_offset()) < 1e-3f);
}

TEST_CASE("huge corrections snap instead of smoothing", "[prediction]") {
    TestArena arena;
    game::Prediction prediction{arena.world, {0.0f, 0.1f, 0.0f}};
    prediction.tick(forward_command(1));

    const auto result = prediction.reconcile({10.0f, 0.1f, 10.0f}, {0.0f, 0.0f, 0.0f}, true, 1);
    CHECK(result.corrected);
    CHECK(result.error_meters > game::Prediction::kSnapThresholdMeters);
    CHECK(glm::length(prediction.smoothing_offset()) == 0.0f);
}

TEST_CASE("acked inputs are dropped from the pending queue", "[prediction]") {
    TestArena arena;
    game::Prediction prediction{arena.world, {0.0f, 0.1f, 0.0f}};
    for (std::uint32_t seq = 1; seq <= 10; ++seq) {
        prediction.tick(forward_command(seq));
    }
    CHECK(prediction.pending().size() == 10);

    const auto state = prediction.state();
    prediction.reconcile(state.position, state.velocity, state.on_ground, 7);
    CHECK(prediction.pending().size() == 3);
    CHECK(prediction.pending().front().sequence == 8);
}

TEST_CASE("delayed slide snapshots rewind the full stance and cooldown", "[prediction][movement]") {
    TestArena arena;
    const glm::vec3 spawn{0.0f, 0.1f, 10.0f};
    game::Prediction prediction{arena.world, spawn};
    FakeServer server{arena.world, spawn};
    std::vector<game::PlayerState> snapshots;
    constexpr std::uint32_t delay = 6;
    for (std::uint32_t seq = 1; seq <= 95; ++seq) {
        CAPTURE(seq);
        auto command = forward_command(seq);
        game::set_button(command, game::Button::Sprint, true);
        game::set_button(command, game::Button::Crouch, seq >= 40 && seq < 80);
        prediction.tick(command);
        server.process(arena.world, command);
        snapshots.push_back(server.state);
        if (seq <= delay) {
            continue;
        }
        const auto ack = seq - delay;
        const auto result = prediction.reconcile(snapshots[ack - 1], ack);
        CHECK(result.replayed == delay);
        CHECK(result.error_meters == 0.0f);
        const auto& predicted = prediction.state();
        CHECK(predicted.position == server.state.position);
        CHECK(predicted.velocity == server.state.velocity);
        CHECK(predicted.crouching == server.state.crouching);
        CHECK(predicted.sprinting == server.state.sprinting);
        CHECK(predicted.tech.slide_ticks == server.state.tech.slide_ticks);
        CHECK(predicted.tech.slide_cooldown == server.state.tech.slide_cooldown);
    }
    CHECK(snapshots[45].tech.slide_ticks > 0);
    CHECK(prediction.state().tech.slide_ticks == 0);
    CHECK(prediction.state().tech.slide_cooldown > 0);
}

TEST_CASE("an authoritative mid-mantle snapshot repairs a missed jump", "[prediction][movement]") {
    TestArena arena;
    arena.world.add_static_box({0.0f, 0.5f, -3.0f}, {2.0f, 0.5f, 3.0f});
    arena.world.optimize();
    const glm::vec3 spawn{0.0f, 0.1f, 0.6f};
    game::Prediction prediction{arena.world, spawn};
    FakeServer server{arena.world, spawn};
    game::PlayerState snapshot;
    for (std::uint32_t seq = 1; seq <= 37; ++seq) {
        game::InputCommand command;
        command.sequence = seq;
        game::set_button(command, game::Button::Forward, seq >= 31);
        // Force disagreement at the start of the vault. The local player has
        // no target to resume from until the snapshot arrives.
        prediction.tick(command);
        game::set_button(command, game::Button::Jump, seq == 31);
        server.process(arena.world, command);
        if (seq == 33) {
            snapshot = server.state;
        }
    }
    REQUIRE(snapshot.tech.mantle_ticks > 0);
    REQUIRE(prediction.state().tech.mantle_ticks == 0);
    const auto result = prediction.reconcile(snapshot, 33);
    CHECK(result.corrected);
    CHECK(result.replayed == 4);
    CHECK(prediction.state().tech.mantle_ticks == server.state.tech.mantle_ticks);
    CHECK(prediction.state().tech.mantle_target == server.state.tech.mantle_target);
    CHECK(prediction.state().position == server.state.position);
    for (std::uint32_t seq = 38; seq <= 55; ++seq) {
        const auto command = forward_command(seq);
        prediction.tick(command);
        server.process(arena.world, command);
        CHECK(prediction.state().position == server.state.position);
        CHECK(prediction.state().velocity == server.state.velocity);
    }
    CHECK(prediction.state().tech.mantle_ticks == 0);
    CHECK(prediction.state().on_ground);
    CHECK(prediction.state().position.y == Approx(1.0f).margin(0.03f));
}

TEST_CASE("delayed snapshots replay a pad launch and resume mid-flight through landing",
          "[prediction][traversal]") {
    TestArena arena;
    game::Traversal traversal;
    traversal.pads.push_back(game::make_jump_pad({0, 0, 0}, {0, 0, -10}));
    const glm::vec3 spawn{0.0f, 0.1f, 2.0f};
    game::Prediction prediction{arena.world, spawn, traversal};
    FakeServer server{arena.world, spawn};
    std::vector<game::PlayerState> snapshots;
    constexpr std::uint32_t delay = 8;
    std::uint32_t launch = 0;
    for (std::uint32_t seq = 1; seq <= 100; ++seq) {
        CAPTURE(seq);
        auto command = forward_command(seq);
        if (launch != 0) {
            command.buttons = 0;
        }
        if (prediction.tick(command).launched) {
            REQUIRE(launch == 0);
            launch = seq;
        }
        server.process(arena.world, command, traversal);
        snapshots.push_back(server.state);
        if (seq > delay) {
            const auto ack = seq - delay;
            const auto result = prediction.reconcile(snapshots[ack - 1], ack);
            CHECK(result.replayed == delay);
            CHECK(result.error_meters == 0.0f);
            CHECK(prediction.state().position == server.state.position);
            CHECK(prediction.state().velocity == server.state.velocity);
        }
    }
    REQUIRE(launch > delay);
    REQUIRE(snapshots.at(launch + delay).position.y > 0.5f);
    CHECK(server.state.on_ground);
}

TEST_CASE("teleport prediction snaps the camera and applies a missed turn only once",
          "[prediction][traversal]") {
    TestArena arena;
    game::Traversal traversal;
    const game::Teleporter gate{{0, 0, 0}, {8, 0, 0}, 1.0f};
    traversal.teleporters.push_back(gate);
    game::Prediction prediction{arena.world, {1.0f, 0.0f, 0.0f}, traversal};
    const game::PlayerState before{gate.entry, {}, true};
    FakeServer server{arena.world, gate.entry};
    server.state = before;
    const auto command = forward_command(1);
    server.process(arena.world, command, traversal);
    REQUIRE(server.state.tech.teleport_cooldown == game::kTeleportCooldownTicks);
    SECTION("prediction crosses with a smoothing offset left over") {
        prediction.reconcile(before, 0);
        REQUIRE(glm::length(prediction.smoothing_offset()) > 0.0f);
        CHECK(prediction.tick(command).exit_yaw == gate.yaw);
    }
    SECTION("replaying a pending command discovers the crossing") {
        REQUIRE_FALSE(prediction.tick(command).exit_yaw);
        CHECK(prediction.reconcile(before, 0).exit_yaw == gate.yaw);
    }
    SECTION("server already crossed on an acknowledged input") {
        REQUIRE_FALSE(prediction.tick(command).exit_yaw);
        CHECK(prediction.reconcile(server.state, 1, gate.yaw).exit_yaw == gate.yaw);
    }
    CHECK(prediction.state().position == gate.exit);
    CHECK(prediction.previous_state().position == gate.exit);
    CHECK(prediction.smoothing_offset() == glm::vec3{});
    CHECK_FALSE(prediction.reconcile(server.state, 1, gate.yaw).exit_yaw);
    prediction.tick(forward_command(2));
    CHECK_FALSE(prediction.reconcile(server.state, 1, gate.yaw).exit_yaw);
    CHECK(prediction.state().tech.teleport_cooldown == game::kTeleportCooldownTicks - 1);
}

}  // namespace
