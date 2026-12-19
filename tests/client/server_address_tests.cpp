#include "game/client/server_address.h"

#include <initializer_list>
#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "game/client/settings.h"

namespace {
using namespace game;

TEST_CASE("Desktop lobby migrates the old loopback default to encrypted play",
          "[client][address]") {
    const auto live = desktop_lobby_address({});
    CHECK(live.starts_with("wss://"));
    CHECK(desktop_lobby_address("127.0.0.1") == live);
    CHECK(desktop_lobby_address(Settings{}.last_ip) == live);
    REQUIRE(desktop_endpoint(live));
    CHECK(desktop_lobby_address("127.0.0.1:7777") == "127.0.0.1:7777");
    CHECK(desktop_lobby_address("192.168.1.2") == "192.168.1.2");
    CHECK(desktop_lobby_address("wss://self.example/game") == "wss://self.example/game");
}

TEST_CASE("Desktop WebSocket URLs keep the complete authority and request target",
          "[client][address]") {
    for (const std::string_view url :
         {"wss://fps-server.yanzhenchen.ca", "wss://[2001:db8::1]:9443/game?name=a:b",
          "wss://localhost:7778/arena", "ws://[::1]:7778"}) {
        const auto endpoint = desktop_endpoint(url, 1234);
        REQUIRE(endpoint);
        CHECK(endpoint->host == url);
        CHECK(endpoint->port == 1234);
        CHECK(endpoint->transport == (url.starts_with("wss://") ? DesktopTransport::SecureWebSocket
                                                                : DesktopTransport::WebSocket));
    }
}

TEST_CASE("LAN hosts and explicit ENet ports remain available", "[client][address]") {
    const auto lan = desktop_endpoint("192.168.1.8:8790", 7777);
    REQUIRE(lan);
    CHECK(lan->transport == DesktopTransport::Enet);
    CHECK(lan->host == "192.168.1.8");
    CHECK(lan->port == 8790);
    const auto separate = desktop_endpoint("training.local", 8888);
    REQUIRE(separate);
    CHECK(separate->host == "training.local");
    CHECK(separate->port == 8888);
    CHECK(server_port("65535") == 65535);
    for (const auto* invalid : {"", "0", "-1", "65536", "7777x", "777 7"})
        CHECK_FALSE(server_port(invalid));
}

TEST_CASE("Unsupported schemes and malformed addresses cannot fall back to UDP",
          "[client][address]") {
    for (const auto* address :
         {"", "server:", "server:0", "server:65536", "server:13x", ":9", "::1", "[::1]:7777",
          "wss:/host", "wss:443", "wss://", "wss://:443", "rtc://host", "https://host", "wss://a@b",
          "wss://host#frag", "ws://bad host", "wss://host\n"})
        CHECK_FALSE(desktop_endpoint(address));
    CHECK_FALSE(desktop_endpoint(std::string(kAddressCapacity, 'x')));
    CHECK_FALSE(desktop_endpoint(std::string_view("server\0tail", 11)));
    CHECK_FALSE(desktop_endpoint("server", 0));
}

}  // namespace
