#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "engine/physics/physics_world.h"
#include "game/shared/map_geometry.h"
#include "game/shared/protocol.h"
#include "game/shared/snapshot_history.h"
#include "game/shared/weapon.h"
#include "tests/game/arena_markers.h"
#include "tests/server/fake_transport.h"
#include "tests/server/zombie_campaign.h"

namespace {

// Opt in only with the CI job's separate Cold Store server. Two independent
// ENet clients, each reading its own snapshots and sending ordinary inputs.
struct JoinPeer {
    eng::NetHost host;
    std::uint32_t peer;
    game::SnapshotHistory history;
    test::CampaignSurvivor survivor;
    std::uint32_t sequence = 0;
    bool welcomed = false;
    bool waited = false;

    explicit JoinPeer(std::uint8_t id)
        : host(eng::NetHost::create_client().value()),
          peer(host.connect("127.0.0.1", 18715).value()),
          survivor(id, 0) {}

    void poll() {
        using namespace game;
        std::vector<eng::NetEvent> events;
        host.poll(events);
        for (const auto& event : events) {
            REQUIRE(event.type != eng::NetEvent::Type::Disconnected);
            if (event.type == eng::NetEvent::Type::Connected) {
                ClientHello hello;
                hello.name = survivor.id ? "Late" : "First";
                hello.player_class.primary = kLmgSlot;
                eng::ByteWriter writer;
                write(writer, hello);
                host.send(peer, writer.data(), eng::NetChannel::Reliable, true);
                continue;
            }
            eng::ByteReader reader{event.data};
            const auto type = read_message_type(reader);
            REQUIRE(type != MessageType::ServerReject);
            if (type == MessageType::ServerWelcome) {
                const auto welcome = read_server_welcome(reader);
                REQUIRE(welcome);
                REQUIRE(welcome->mode == MatchMode::Zombies);
                REQUIRE(welcome->map == "maps/coldstore.glb");
                REQUIRE(welcome->player_id == survivor.id);
                welcomed = true;
            } else if (type == MessageType::Snapshot && welcomed) {
                auto frame = read_snapshot_delta(reader, history.frames(), survivor.id);
                if (!frame || frame->server_tick <= history.latest())
                    continue;
                survivor.view = *frame;
                history.remember(std::move(*frame));
                if (survivor.id && survivor.view.survival.wave == 1) {
                    REQUIRE_FALSE(alive());
                    REQUIRE(survivor.view.economy.points[1] == 0);
                    waited = true;
                }
            } else if (type == MessageType::WeaponStatus) {
                const auto weapon = read_weapon_status(reader);
                REQUIRE(weapon);
                survivor.predicted.recoil = weapon->recoil;
                survivor.predicted.weapons[weapon->slot].ammo = weapon->ammo;
            }
        }
    }

    bool alive() const {
        return std::any_of(
            survivor.view.players.begin(), survivor.view.players.end(), [&](const auto& pose) {
                return pose.player_id == survivor.id && (pose.flags & game::kFlagAlive);
            });
    }
};

TEST_CASE("a second ENet client joins the next round on a live dedicated server", "[.][livejoin]") {
    using namespace std::chrono;
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    eng::PhysicsWorld world;
    game::add_map_collision(world, arena->first);
    world.optimize();
    JoinPeer first{0};
    std::optional<JoinPeer> late;
    const auto start = steady_clock::now();
    for (std::uint32_t tick = 1; tick <= 110u * 60; ++tick) {
        std::this_thread::sleep_until(start + microseconds{1'000'000LL * tick / 60});
        first.poll();
        const auto& view = first.survivor.view;
        if (!late && view.survival.wave == 1 && !view.zombies.empty())
            late.emplace(1);
        if (late) {
            late->poll();
            const auto& newcomer = late->survivor.view;
            if (newcomer.survival.wave == 2 && late->alive()) {
                REQUIRE(late->waited);
                CHECK(newcomer.economy.points[0] > game::kZombieStartPoints);
                CHECK(newcomer.economy.points[1] == newcomer.economy.points[0]);
                return;
            }
        }
        if (first.welcomed && first.sequence < view.last_processed_input + 5u) {
            const auto cmd = first.survivor.decide(arena->second, world, tick);
            first.host.send(first.peer,
                            test::input_bytes(++first.sequence, cmd, first.history.latest(),
                                              first.history.latest()),
                            eng::NetChannel::Sequenced, false);
        }
    }
    CAPTURE(first.survivor.view.survival.wave, first.survivor.view.survival.remaining);
    FAIL("The late player did not spawn in round two");
}
}  // namespace
