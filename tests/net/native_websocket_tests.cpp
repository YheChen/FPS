#include "engine/net/client_transport.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "engine/net/transport.h"
#include "engine/net/websocket_host.h"

namespace {

using Event = eng::NetEvent;
using Type = Event::Type;
using Channel = eng::NetChannel;
using namespace std::chrono_literals;

// Poll both endpoints on the main thread, just as in the game. Keep a full
// event history so a spurious connect, repeated close or lost message fails.
struct WebSocketPair {
    std::string url;
    std::optional<eng::WebSocketHost> server;
    std::unique_ptr<eng::IClientTransport> client;
    std::vector<Event> at_server;
    std::vector<Event> at_client;

    explicit WebSocketPair(std::uint16_t port)
        : url("ws://127.0.0.1:" + std::to_string(port) + "/play?protocol=test"),
          server(eng::WebSocketHost::create_server(port, 1)) {
        REQUIRE(server);
        client = eng::make_client_transport(url, 0);
        REQUIRE(client);
        wait(1, 1);
        REQUIRE(at_server.front().type == Type::Connected);
        REQUIRE(at_client.front().type == Type::Connected);
    }

    void pump() {
        std::vector<Event> events;
        server->poll(events);
        for (auto& event : events)
            at_server.push_back(std::move(event));
        events.clear();
        client->poll(events);
        for (auto& event : events)
            at_client.push_back(std::move(event));
    }

    void wait(std::size_t server_count, std::size_t client_count) {
        const auto deadline = std::chrono::steady_clock::now() + 8s;
        while ((at_server.size() < server_count || at_client.size() < client_count) &&
               std::chrono::steady_clock::now() < deadline) {
            pump();
            std::this_thread::sleep_for(1ms);
        }
        REQUIRE(at_server.size() == server_count);
        REQUIRE(at_client.size() == client_count);
    }
};

TEST_CASE("Desktop WebSocket keeps binary message boundaries and order in both directions",
          "[net][websocket][native]") {
    WebSocketPair link{47822};
    const auto peer = link.at_server.front().peer;
    CHECK(link.server->remote_address(peer) == "127.0.0.1");
    const std::vector<std::uint8_t> small{0, 255, 0, 128, 1, 2};
    // Larger than a complete map chunk and several socket read buffers.
    std::vector<std::uint8_t> large(16'391);
    for (std::size_t i = 0; i < large.size(); ++i)
        large[i] = static_cast<std::uint8_t>((i * 97) & 0xffu);

    link.client->send(large, Channel::Reliable, true);
    link.client->send(small, Channel::Sequenced, false);
    link.server->send(peer, small, Channel::Reliable, true);
    link.server->broadcast(large, Channel::Sequenced, false);
    link.wait(3, 3);
    for (std::size_t i = 1; i <= 2; ++i) {
        CHECK(link.at_server[i].type == Type::Message);
        CHECK(link.at_server[i].peer == peer);
        CHECK(link.at_server[i].channel == Channel::Reliable);
        CHECK(link.at_client[i].type == Type::Message);
        CHECK(link.at_client[i].channel == Channel::Reliable);
    }
    CHECK(link.at_server[1].data == large);
    CHECK(link.at_server[2].data == small);
    CHECK(link.at_client[1].data == small);
    CHECK(link.at_client[2].data == large);
    const auto& stats = link.client->stats();
    CHECK(stats.bytes_sent == large.size() + small.size());
    CHECK(stats.bytes_received == large.size() + small.size());
    CHECK(stats.packets_sent == 2);
    CHECK(stats.packets_received == 2);

    link.client->disconnect();
    link.client->disconnect();
    link.wait(4, 4);
    CHECK(link.at_client.back().type == Type::Disconnected);
    CHECK(link.at_server.back().type == Type::Disconnected);
    CHECK(link.server->peer_count() == 0);
    link.pump();
    CHECK(link.at_client.size() == 4);
}

TEST_CASE("Desktop WebSocket delivers the final server notice before disconnecting",
          "[net][websocket][native]") {
    WebSocketPair link{47823};
    const auto peer = link.at_server.front().peer;
    const std::vector<std::uint8_t> notice{51, 4, 1};
    link.server->send(peer, notice, Channel::Reliable, true);
    link.server->disconnect_after_send(peer);
    link.wait(2, 3);
    CHECK(link.at_client[1].type == Type::Message);
    CHECK(link.at_client[1].data == notice);
    CHECK(link.at_client[2].type == Type::Disconnected);
    CHECK(link.at_server.back().type == Type::Disconnected);
    link.client->disconnect();
    link.pump();
    CHECK(link.at_client.size() == 3);
}

TEST_CASE("A refused WebSocket upgrade never announces a connection or displaces a player",
          "[net][websocket][native]") {
    WebSocketPair link{47824};
    // Enable the host's HTTP headroom. It reads a second upgrade and
    // rejects it because the sole game slot is occupied.
    link.server->set_get_handler(
        [](std::string_view) -> std::optional<eng::WebSocketHost::GetResponse> {
            return std::nullopt;
        });
    auto rejected = eng::make_client_transport(link.url, 0);
    REQUIRE(rejected);
    std::vector<Event> events;
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    while (events.empty() && std::chrono::steady_clock::now() < deadline) {
        link.pump();
        rejected->poll(events);
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(events.size() == 1);
    CHECK(events.front().type == Type::Disconnected);
    events.clear();
    rejected->poll(events);
    CHECK(events.empty());
    CHECK(link.at_client.size() == 1);
    CHECK(link.at_server.size() == 1);
    CHECK(link.server->peer_count() == 1);
}

}  // namespace
