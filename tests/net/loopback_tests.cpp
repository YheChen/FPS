#include "engine/net/loopback.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <vector>

#include "engine/net/transport.h"

namespace {

using Channel = eng::NetChannel;
using Type = eng::NetEvent::Type;

std::vector<eng::NetEvent> drain(auto& transport) {
    std::vector<eng::NetEvent> events;
    transport.poll(events);
    return events;
}

std::uint32_t connect_pair(eng::LoopbackPair& link) {
    const auto server = drain(*link.server);
    const auto client = drain(*link.client);
    REQUIRE(server.size() == 1);
    REQUIRE(server.front().type == Type::Connected);
    REQUIRE(server.front().peer != 0);
    REQUIRE(client.size() == 1);
    REQUIRE(client.front().type == Type::Connected);
    REQUIRE(link.server->peer_count() == 1);
    return server.front().peer;
}

TEST_CASE("loopback owns its packets and preserves both channels in both directions",
          "[loopback]") {
    auto link = eng::make_loopback();
    const auto peer = connect_pair(link);
    std::vector<std::uint8_t> bytes{0};
    link.server->send(peer + 1, bytes, Channel::Reliable, true);
    for (std::uint8_t n = 0; n < 10; ++n) {
        bytes[0] = n;
        const bool reliable = n % 2 == 0;
        const auto channel = reliable ? Channel::Reliable : Channel::Sequenced;
        link.client->send(bytes, channel, reliable);
        link.server->broadcast(bytes, channel, reliable);
    }
    bytes.clear();
    const auto check = [peer](const auto& events) {
        REQUIRE(events.size() == 10);
        for (std::uint8_t n = 0; n < 10; ++n) {
            const auto& event = events[n];
            CHECK(event.type == Type::Message);
            CHECK(event.peer == peer);
            CHECK(event.channel == (n % 2 == 0 ? Channel::Reliable : Channel::Sequenced));
            CHECK(event.data == std::vector<std::uint8_t>{n});
        }
    };
    check(drain(*link.server));
    check(drain(*link.client));
    CHECK(link.server->stats().packets_sent == 10);
    CHECK(link.client->stats().packets_received == 10);
    CHECK(link.client->stats().bytes_sent == 10);
    CHECK(link.server->stats().bytes_received == 10);
}

TEST_CASE("loopback disconnects both ends exactly once after the last message", "[loopback]") {
    auto link = eng::make_loopback();
    const auto peer = connect_pair(link);
    link.server->disconnect(peer + 1);
    REQUIRE(link.server->peer_count() == 1);
    link.server->send(peer, {}, Channel::Reliable, true);
    SECTION("server disconnect") {
        link.server->disconnect(peer);
    }
    SECTION("client disconnect") {
        link.client->disconnect();
    }
    CHECK(link.server->peer_count() == 0);
    link.client->disconnect();
    link.client->send({}, Channel::Reliable, true);
    link.server->broadcast({}, Channel::Reliable, true);
    const auto client = drain(*link.client);
    REQUIRE(client.size() == 2);
    CHECK(client[0].type == Type::Message);
    CHECK(client[1].type == Type::Disconnected);
    const auto server = drain(*link.server);
    REQUIRE(server.size() == 1);
    CHECK(server.front().type == Type::Disconnected);
    CHECK(server.front().peer == peer);
    CHECK(drain(*link.client).empty());
    CHECK(drain(*link.server).empty());
}

TEST_CASE("destroying a loopback endpoint notifies the surviving endpoint", "[loopback]") {
    auto link = eng::make_loopback();
    connect_pair(link);
    SECTION("return to lobby") {
        link.client.reset();
    }
    SECTION("match destroyed") {
        link.server.reset();
    }
    const auto events = link.server ? drain(*link.server) : drain(*link.client);
    REQUIRE(events.size() == 1);
    CHECK(events.front().type == Type::Disconnected);
}

TEST_CASE("loopback simulation delays both directions and loses only unreliable packets",
          "[loopback]") {
    using namespace std::chrono_literals;
    std::chrono::steady_clock::time_point now{};
    auto link = eng::make_loopback([&now] { return now; });
    const auto peer = connect_pair(link);
    link.client->set_simulation({50, 0, 100.0f});
    CHECK(link.client->rtt_ms() == 100);
    CHECK(link.server->rtt_ms(peer) == 100);
    link.client->send({}, Channel::Sequenced, false);
    link.server->send(peer, {}, Channel::Sequenced, false);
    link.client->send({}, Channel::Reliable, true);
    link.server->send(peer, {}, Channel::Reliable, true);
    now += 49ms;
    CHECK(drain(*link.server).empty());
    CHECK(drain(*link.client).empty());
    now += 1ms;
    const auto server = drain(*link.server);
    const auto client = drain(*link.client);
    REQUIRE(server.size() == 1);
    REQUIRE(client.size() == 1);
    CHECK(server.front().channel == Channel::Reliable);
    CHECK(client.front().channel == Channel::Reliable);
    link.client->set_simulation({10, 20, 0.0f});
    for (std::uint8_t n = 0; n < 20; ++n)
        link.client->send(std::vector<std::uint8_t>{n}, Channel::Sequenced, false);
    now += 9ms;
    CHECK(drain(*link.server).empty());
    now += 21ms;
    const auto packets = drain(*link.server);
    REQUIRE(packets.size() == 20);
    for (std::uint8_t n = 0; n < 20; ++n)
        CHECK(packets[n].data == std::vector<std::uint8_t>{n});
}

}  // namespace
