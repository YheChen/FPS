#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/net/byte_buffer.h"
#include "engine/net/loopback.h"
#include "engine/net/transport.h"
#include "game/server/server_game.h"
#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"
#include "tests/game/arena_markers.h"
#include "tests/server/fake_transport.h"

TEST_CASE("a loopback client plays 30 seconds of TDM with five active bots", "[server][loopback]") {
    auto arena = test::load_arena("arena01.glb");
    REQUIRE(arena);
    game::MapGeometry map{"maps/arena01.glb", std::move(arena->first), std::move(arena->second),
                          game::MatchMode::Tdm};
    game::ServerGame server(map, game::Arsenal{{game::WeaponConfig{}}}, false);
    for (int i = 0; i < 5; ++i)
        REQUIRE(server.add_bot("bot" + std::to_string(i)));

    auto link = eng::make_loopback();
    const auto pump = [&] {
        std::vector<eng::NetEvent> inbound;
        link.server->poll(inbound);
        for (const auto& event : inbound)
            server.handle_event(event, *link.server);
    };
    std::vector<eng::NetEvent> events;
    link.client->poll(events);
    REQUIRE(events.size() == 1);
    REQUIRE(events.front().type == eng::NetEvent::Type::Connected);
    eng::ByteWriter hello;
    game::write(hello, game::ClientHello{"local"});
    link.client->send(hello.data(), eng::NetChannel::Reliable, true);
    pump();
    events.clear();
    link.client->poll(events);
    std::optional<game::ServerWelcome> welcome;
    for (const auto& event : events) {
        eng::ByteReader reader{event.data};
        if (game::read_message_type(reader) == game::MessageType::ServerWelcome)
            welcome = game::read_server_welcome(reader);
    }
    REQUIRE(welcome);
    REQUIRE(server.player_count() == 6);
    CHECK(welcome->map == map.name);
    CHECK(welcome->snapshot_rate == 20);
    CHECK(welcome->tick_rate == 60);

    game::SnapshotHistory history;
    std::uint32_t count = 0;
    bool moved = false;
    bool fired = false;
    bool processed = false;
    constexpr auto ticks = static_cast<std::uint32_t>(30 * game::kTickRate);
    for (std::uint32_t tick = 1; tick <= ticks; ++tick) {
        game::InputCommand command;
        game::set_button(command, game::Button::Forward, tick % 120 < 60);
        link.client->send(test::input_bytes(tick, command, 0, history.latest()),
                          eng::NetChannel::Sequenced, false);
        pump();
        server.tick(*link.server);
        events.clear();
        link.client->poll(events);
        for (const auto& event : events) {
            REQUIRE(event.type == eng::NetEvent::Type::Message);
            eng::ByteReader reader{event.data};
            const auto type = game::read_message_type(reader);
            if (type == game::MessageType::Snapshot) {
                const auto snapshot =
                    game::read_snapshot_delta(reader, history.frames(), welcome->player_id);
                REQUIRE(snapshot);
                history.remember(*snapshot);
                ++count;
                CHECK(event.channel == eng::NetChannel::Sequenced);
                CHECK(snapshot->server_tick == tick);
                CHECK(tick == count * game::kSnapshotDivisor);
                if (snapshot->last_processed_input > 0)
                    processed = true;
                for (const auto& player : snapshot->players) {
                    const auto v = player.velocity;
                    if (player.player_id != welcome->player_id && v.x * v.x + v.z * v.z > 1.0f)
                        moved = true;
                }
            } else if (type == game::MessageType::FireEvent) {
                const auto shot = game::read_fire_event(reader);
                REQUIRE(shot);
                if (shot->shooter != welcome->player_id)
                    fired = true;
            }
        }
    }
    CHECK(count == 600);
    CHECK(processed);
    CHECK(moved);
    CHECK(fired);
}
