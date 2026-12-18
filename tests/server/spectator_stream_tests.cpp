#include "game/server/spectator_stream.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <vector>

#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "game/server/server_game.h"
#include "game/shared/protocol.h"
#include "tests/game/boxes.h"
#include "tests/server/fake_transport.h"

namespace {
using Type = game::MessageType;
TEST_CASE("Delayed viewers see both teams and never the live tick, even on joining",
          "[server][spectator]") {
    game::MapGeometry map;
    map.name = "maps/test.glb";
    map.meshes = test::floor(12.0f);
    map.markers.spawns = {{0.0f, 1.0f, 4.0f}, {0.0f, 1.0f, -4.0f}};
    game::ServerGame game(map, {});
    game::SpectatorStream stream;
    test::FakeTransport net;
    std::set<std::uint32_t> viewers{41};
    const auto step = [&] {
        net.sent.clear();
        game.tick(net);
        stream.tick(viewers, game, net);
        for (auto peer : viewers) {
            for (const auto& s :
                 test::decode_to(net.sent, peer, Type::Snapshot, game::read_snapshot))
                REQUIRE(s.server_tick + 1800 <= game.current_tick());
        }
    };
    step();
    const auto welcome =
        test::decode_to(net.sent, 41, Type::ServerWelcome, game::read_server_welcome);
    REQUIRE(welcome.size() == 1);
    CHECK(welcome.front().player_id == game::kNoPlayer);
    CHECK(welcome.front().server_tick == 0);
    REQUIRE(game.add_bot("Red"));
    REQUIRE(game.add_bot("Blue"));
    for (int i = 0; i < 1801; ++i) {
        step();
        CHECK(net.sent.empty());
    }
    step();
    const auto first = test::decode_to(net.sent, 41, Type::Snapshot, game::read_snapshot);
    REQUIRE(first.size() == 1);
    REQUIRE(first.front().players.size() == 2);
    CHECK(first.front().server_tick == 3);
    CHECK(test::decode_to(net.sent, 41, Type::PlayerJoined, game::read_player_joined).size() == 2);
    viewers.clear();
    stream.leave(41);
    for (int i = 0; i < 62; ++i)
        step();
    REQUIRE(game.add_bot("Just joined"));
    viewers.insert(42);
    stream.join(42);
    step();
    const auto late = test::decode_to(net.sent, 42, Type::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(late.empty());
    CHECK(late.back().players.size() == 2);
    CHECK(test::decode_to(net.sent, 42, Type::PlayerJoined, game::read_player_joined).size() == 2);
    stream.reset();
    step();
    CHECK(test::decode_to(net.sent, 42, Type::Snapshot, game::read_snapshot).empty());
}
}  // namespace
