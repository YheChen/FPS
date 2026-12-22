#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "engine/assets/paths.h"
#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "engine/physics/physics_world.h"
#include "game/server/server_game.h"
#include "game/shared/bot.h"
#include "game/shared/house_rules.h"
#include "game/shared/map_geometry.h"
#include "game/shared/protocol.h"
#include "game/shared/snapshot_history.h"
#include "game/shared/weapon.h"
#include "tests/game/arena_markers.h"
#include "tests/server/fake_transport.h"
#include "tests/server/zombie_campaign.h"

namespace {

// CI only. Each ENet peer sees only its own snapshots and sends ordinary
// commands. The late join and escape runs use the same handshake.
struct JoinPeer {
    eng::NetHost host;
    std::uint32_t peer;
    game::SnapshotHistory history;
    test::CampaignSurvivor survivor;
    std::uint32_t sequence = 0;
    bool welcomed = false;
    bool waited = false;
    game::HouseRules rules;
    std::uint16_t call_round = 0;
    std::optional<game::MatchSummaryMsg> summary;

    explicit JoinPeer(std::uint8_t id, std::uint16_t port = 18715)
        : host(eng::NetHost::create_client().value()),
          peer(host.connect("127.0.0.1", port).value()),
          survivor(id, 0) {}

    void poll(const game::Arsenal* arsenal = nullptr) {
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
                rules = welcome->rules;
                welcomed = true;
            } else if (type == MessageType::Snapshot && welcomed) {
                auto frame = read_snapshot_delta(reader, history.frames(), survivor.id, rules);
                if (!frame || frame->server_tick <= history.latest())
                    continue;
                survivor.view = *frame;
                history.remember(std::move(*frame));
                if (survivor.view.economy.exfil_ticks)
                    call_round = survivor.view.survival.wave;
                if (survivor.id && survivor.view.survival.wave == 1) {
                    REQUIRE_FALSE(alive());
                    REQUIRE(survivor.view.economy.points[1] == 0);
                    waited = true;
                }
            } else if (type == MessageType::WeaponStatus) {
                const auto weapon = read_weapon_status_for_rules(reader, rules);
                REQUIRE(weapon);
                if (arsenal) {
                    survivor.status(*weapon, *arsenal);
                } else {
                    survivor.predicted.recoil = weapon->recoil;
                    survivor.predicted.weapons[weapon->slot].ammo = weapon->ammo;
                }
            } else if (type == MessageType::MatchSummary) {
                summary = read_match_summary(reader);
                REQUIRE(summary);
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

// Keep the high-damage room private. Run two real UDP connections on the
// CI runner and advance at fixed ticks as soon as both inputs have been sent.
TEST_CASE("two ENet clients and two allies escape Cold Store at round fifteen", "[.][liveescape]") {
    using namespace game;
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    REQUIRE(markers.beacon);
    REQUIRE(markers.exfil);
    eng::PhysicsWorld world;
    add_map_collision(world, meshes);

    const auto assets = eng::find_assets_root();
    REQUIRE(assets);
    Arsenal arsenal;
    for (const auto& name : kWeaponNames) {
        const auto text = eng::read_text_file(*assets / "weapons" / (std::string(name) + ".cfg"));
        REQUIRE(text);
        const auto config = parse_weapon_config(*text);
        REQUIRE(config);
        arsenal.weapons.push_back(*config);
    }

    HouseRules rules;
    rules.damage_scale = 10.0f;
    ServerGame server(
        MapGeometry{"maps/coldstore.glb", std::move(meshes), markers, MatchMode::Zombies}, arsenal,
        false, rules);
    server.allow_zombie_teammates();
    server.set_bot_config(bot_config_for(BotSkill::Deadly));
    server.set_zombie_start_round(kZombieExfilRound);
    std::uint16_t port = 18716;
    auto host = eng::NetHost::create_server(port, 2);
    while (!host && port < 18726)
        host = eng::NetHost::create_server(++port, 2);
    REQUIRE(host);
    const auto pump = [&] {
        std::vector<eng::NetEvent> events;
        host->poll(events);
        for (const auto& event : events)
            server.handle_event(event, *host);
    };

    // Join in seat order before ticking, so neither peer becomes a late join.
    std::vector<JoinPeer> clients;
    clients.reserve(2);
    for (std::uint8_t id = 0; id < 2; ++id) {
        auto& next = clients.emplace_back(id, port);
        for (int i = 0; i < 1500 && !next.welcomed; ++i) {
            for (auto& client : clients)
                client.poll(&arsenal);
            pump();
            std::this_thread::sleep_for(std::chrono::milliseconds{2});
        }
        REQUIRE(next.welcomed);
        REQUIRE(next.rules == rules);
    }
    REQUIRE(server.set_bot_count(2, *host));
    REQUIRE(server.player_count() == 4);

    for (std::uint32_t tick = 1; tick <= 60 * 60 * 10 && server.phase() == MatchPhase::Playing;
         ++tick) {
        for (auto& client : clients) {
            auto& survivor = client.survivor;
            const auto cmd = survivor.decide(markers, world, tick, true);
            survivor.predict(cmd, arsenal, tick);
            const auto ack = client.history.latest();
            client.host.send(client.peer, test::input_bytes(tick, cmd, ack, ack),
                             eng::NetChannel::Sequenced, false);
            client.poll(&arsenal);  // Flush the input datagram.
        }
        pump();
        server.tick(*host);
        pump();  // Flush replies before the next input decision.
        for (auto& client : clients)
            client.poll(&arsenal);
    }
    // Let ENet retransmit the reliable summary without simulating another run.
    for (int i = 0; i < 1500 && (!clients[0].summary || !clients[1].summary); ++i) {
        pump();
        for (auto& client : clients)
            client.poll(&arsenal);
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
    for (const auto& client : clients) {
        const auto& view = client.survivor.view;
        CAPTURE(client.survivor.id, client.call_round, view.server_tick, view.survival.wave,
                view.economy.points[0], view.economy.points[1], view.economy.exfil_ticks);
        REQUIRE(client.call_round == kZombieExfilRound);
        REQUIRE(client.summary);
        CHECK(client.summary->rows.size() == 4);
        CHECK(client.summary->exfil_complete);
        CHECK(zombie_escaped(client.summary->escaped_mask, 0));
        CHECK(zombie_escaped(client.summary->escaped_mask, 1));
    }
    CHECK(clients[0].summary->escaped_mask == clients[1].summary->escaped_mask);
}
}  // namespace
