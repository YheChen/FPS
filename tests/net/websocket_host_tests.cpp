#include "engine/net/websocket_host.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "engine/net/websocket_parser.h"

#if !defined(__EMSCRIPTEN__)
#include "game/server/status.h"
#include "tests/server/temp_dir.h"
#endif

// Raw socket fixtures exercise framing and timeout cases outside the
// native client's API. The parser tests below use only in-memory bytes.
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
#define ENG_CLOSESOCK closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
#define INVALID_SOCKET (-1)
#define ENG_CLOSESOCK ::close
#endif

namespace {

// WebSocketHost::create_server does the WSAStartup on Windows, so a raw client
// socket is only ever created after a host exists.
class RawClient {
public:
    explicit RawClient(std::uint16_t port) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd_ == INVALID_SOCKET) {
            return;
        }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ENG_CLOSESOCK(fd_);
            fd_ = INVALID_SOCKET;
        }
    }

    ~RawClient() {
        if (fd_ != INVALID_SOCKET) {
            ENG_CLOSESOCK(fd_);
        }
    }

    RawClient(const RawClient&) = delete;
    RawClient& operator=(const RawClient&) = delete;

    bool valid() const { return fd_ != INVALID_SOCKET; }

    bool send_all(const std::vector<std::uint8_t>& bytes) const {
        std::size_t sent = 0;
        while (sent < bytes.size()) {
#if defined(_WIN32)
            const int n = ::send(fd_, reinterpret_cast<const char*>(bytes.data() + sent),
                                 static_cast<int>(bytes.size() - sent), 0);
#else
            const auto n = ::send(fd_, bytes.data() + sent, bytes.size() - sent, 0);
#endif
            if (n <= 0) {
                return false;
            }
            sent += static_cast<std::size_t>(n);
        }
        return true;
    }

    bool send_text(const std::string& text) const { return send_all({text.begin(), text.end()}); }

    std::string http_response(eng::WebSocketHost& host) const {
        std::string response;
        std::vector<eng::NetEvent> events;
        for (int attempt = 0; attempt < 400; ++attempt) {
            host.poll(events);
            REQUIRE(events.empty());
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(fd_, &readable);
            timeval wait{0, 2000};
#if defined(_WIN32)
            constexpr int width = 0;
#else
            const int width = fd_ + 1;
#endif
            if (select(width, &readable, nullptr, nullptr, &wait) <= 0)
                continue;
            std::array<char, 2048> buffer{};
            const auto n = recv(fd_, buffer.data(), 2048, 0);
            REQUIRE(n >= 0);
            if (n == 0)
                return response;
            response.append(buffer.data(), static_cast<std::size_t>(n));
        }
        FAIL("server did not close the HTTP connection");
        return {};
    }

private:
    socket_t fd_ = INVALID_SOCKET;
};

// A key the server will accept; the reply hash is not checked here because
// these tests are about what happens after the upgrade.
const std::string kHandshake =
    "GET / HTTP/1.1\r\n"
    "Host: 127.0.0.1\r\n"
    "Upgrade: websocket\r\n"
    "Connection: Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

// A masked client frame whose 64-bit length field says `declared` while
// carrying `payload_bytes` actual bytes. Splitting the two is the whole
// exploit: a peer says "16 exabytes" and sends nine bytes.
std::vector<std::uint8_t> masked_frame_with_declared_length(std::uint64_t declared,
                                                            std::size_t payload_bytes) {
    std::vector<std::uint8_t> frame;
    frame.push_back(0x82);          // FIN + binary
    frame.push_back(0x80 | 127);    // masked + 64-bit length follows
    for (int i = 7; i >= 0; --i) {  // network byte order
        frame.push_back(static_cast<std::uint8_t>((declared >> (i * 8)) & 0xff));
    }
    const std::array<std::uint8_t, 4> mask = {0xAA, 0xBB, 0xCC, 0xDD};
    frame.insert(frame.end(), mask.begin(), mask.end());
    for (std::size_t i = 0; i < payload_bytes; ++i) {
        frame.push_back(static_cast<std::uint8_t>(0x00 ^ mask[i % 4]));
    }
    return frame;
}

TEST_CASE("WebSocket requests consume one HTTP header and preserve the first frame",
          "[websocket][parser]") {
    using Kind = eng::WebSocketRequest::Kind;
    const std::string text =
        "GET /play?mode=match HTTP/1.1\r\nUpgrade: WebSocket\r\n"
        "Sec-WebSocket-Key: \t sample \t\r\nX-Forwarded-For: 192.0.2.1\r\n"
        "x-forwarded-FOR:\t198.51.100.2 \r\n\r\n";
    std::vector<std::uint8_t> data(text.begin(), text.end());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto request = eng::parse_websocket_request(std::span{data}.first(i));
        REQUIRE(request.kind == Kind::Incomplete);
        CHECK(request.consumed == 0);
    }
    data.insert(data.end(), {0x82, 0x81, 1, 2, 3, 4, 43});
    const auto request = eng::parse_websocket_request(data);
    REQUIRE(request.kind == Kind::Upgrade);
    REQUIRE(request.consumed == text.size());
    CHECK(request.path == "/play");
    CHECK(request.key == "sample");
    CHECK(request.forwarded_for == "198.51.100.2");
    std::vector<std::uint8_t> fragments;
    const auto frame =
        eng::parse_websocket_frame(std::span{data}.subspan(request.consumed), fragments);
    REQUIRE(frame.kind == eng::WebSocketFrame::Kind::Message);
    CHECK(frame.payload == std::vector<std::uint8_t>{42});
    eng::exercise_websocket_parser(data);
}

TEST_CASE("WebSocket HTTP, incomplete and invalid upgrades remain distinct",
          "[websocket][parser]") {
    using Kind = eng::WebSocketRequest::Kind;
    const auto parse = [](std::string_view bytes) {
        return eng::parse_websocket_request(
            {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
    };
    CHECK(parse("GET /status.json HTTP/1.0\r\n\r\n").kind == Kind::Http);
    CHECK(parse("GET / HTTP/1.1\r\nUpgrade: websocket\r\n\r\n").kind == Kind::Invalid);
    CHECK(parse("GET / HTTP/1.1\r\nUpgrade: websocket\r\nSec-WebSocket-Key: a\r\n"
                "sec-websocket-key:\t \r\n\r\n")
              .kind == Kind::Invalid);
    std::string header = kHandshake.substr(0, kHandshake.size() - 2) + "X-Pad: ";
    header.resize(eng::kWebSocketHandshakeBytes - 4, 'x');
    CHECK(parse(header).kind == Kind::Incomplete);
    CHECK(parse(header + "\r\n\r\n").kind == Kind::Upgrade);
    CHECK(parse(header + "x\r\n\r\n").kind == Kind::Invalid);
}

TEST_CASE("WebSocket fragments survive partial reads and interleaved control frames",
          "[websocket][parser]") {
    using Kind = eng::WebSocketFrame::Kind;
    std::vector<std::uint8_t> fragments;
    const std::vector<std::uint8_t> start{0x02, 0x82, 1, 2, 3, 4, 0, 0};
    const std::vector<std::uint8_t> ping{0x89, 0x81, 1, 2, 3, 4, 6};
    const std::vector<std::uint8_t> end{0x80, 0x81, 1, 2, 3, 4, 2};
    REQUIRE(eng::parse_websocket_frame(start, fragments).kind == Kind::Fragment);
    const auto control = eng::parse_websocket_frame(ping, fragments);
    CHECK(control.kind == Kind::Ping);
    CHECK(control.payload == std::vector<std::uint8_t>{7});
    for (std::size_t i = 0; i < end.size(); ++i) {
        const auto frame = eng::parse_websocket_frame(std::span{end}.first(i), fragments);
        CHECK(frame.kind == Kind::Incomplete);
        CHECK(frame.consumed == 0);
        CHECK(fragments == std::vector<std::uint8_t>{1, 2});
    }
    const auto message = eng::parse_websocket_frame(end, fragments);
    CHECK(message.kind == Kind::Message);
    CHECK(message.payload == std::vector<std::uint8_t>{1, 2, 3});
    CHECK(fragments.empty());
}

TEST_CASE("WebSocket frame and reassembled message limits are independent", "[websocket][parser]") {
    using Kind = eng::WebSocketFrame::Kind;
    std::vector<std::uint8_t> fragments;
    const std::array<std::uint8_t, 2> unmasked{0x82, 0};
    CHECK(eng::parse_websocket_frame(unmasked, fragments).kind == Kind::Unmasked);
    const auto large = masked_frame_with_declared_length(eng::kWebSocketFrameBytes + 1, 0);
    CHECK(eng::parse_websocket_frame(large, fragments).kind == Kind::FrameTooLarge);
    auto frame =
        masked_frame_with_declared_length(eng::kWebSocketFrameBytes, eng::kWebSocketFrameBytes);
    frame.front() = 0x02;
    for (std::size_t i = 0; i < eng::kWebSocketMessageBytes / eng::kWebSocketFrameBytes; ++i) {
        REQUIRE(eng::parse_websocket_frame(frame, fragments).kind == Kind::Fragment);
        frame.front() = 0;
    }
    CHECK(fragments.size() == eng::kWebSocketMessageBytes);
    CHECK(eng::parse_websocket_frame(frame, fragments).kind == Kind::MessageTooLarge);
}

// Pumps the host until a peer is announced as connected, or gives up.
std::optional<std::uint32_t> poll_until_connected(eng::WebSocketHost& host, int attempts = 400) {
    std::vector<eng::NetEvent> events;
    for (int i = 0; i < attempts; ++i) {
        events.clear();
        host.poll(events);
        for (const eng::NetEvent& event : events) {
            if (event.type == eng::NetEvent::Type::Connected) {
                return event.peer;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return std::nullopt;
}

// Pumps the host until it reports the peer gone, or gives up.
bool poll_until_disconnected(eng::WebSocketHost& host) {
    std::vector<eng::NetEvent> events;
    for (int i = 0; i < 400; ++i) {
        events.clear();
        host.poll(events);
        for (const eng::NetEvent& event : events) {
            if (event.type == eng::NetEvent::Type::Disconnected) {
                return true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

TEST_CASE("only a loopback peer can supply X-Forwarded-For", "[websocket]") {
    using eng::websocket_client_address;
    constexpr auto chain = "192.0.2.7, \t198.51.100.1  ";
    CHECK(websocket_client_address("203.0.113.2", chain) == "203.0.113.2");
    CHECK(websocket_client_address("10.0.0.1", chain) == "10.0.0.1");
    CHECK(websocket_client_address("2001:db8::1", chain) == "2001:db8::1");
    CHECK(websocket_client_address("127.0.0.1", chain) == "198.51.100.1");
    CHECK(websocket_client_address("::1", chain) == "198.51.100.1");
    CHECK(websocket_client_address("127.0.0.1", "192.0.2.7,  ") == "127.0.0.1");
    CHECK(websocket_client_address("127.0.0.1", "192.0.2.7, bad") == "127.0.0.1");
    CHECK(websocket_client_address("127.0.0.1", "192.0.2.7:80") == "127.0.0.1");
}

TEST_CASE("WebSocket upgrades remember the last address on the final proxy header", "[websocket]") {
    constexpr std::uint16_t port = 47819;
    auto host = eng::WebSocketHost::create_server(port, 2);
    REQUIRE(host);
    RawClient direct{port};
    REQUIRE(direct.send_text(kHandshake));
    const auto first = poll_until_connected(*host);
    REQUIRE(first);
    CHECK(host->remote_address(*first) == "127.0.0.1");

    std::optional<std::uint32_t> second;
    {
        RawClient proxy{port};
        std::string handshake = kHandshake;
        handshake.insert(handshake.size() - 2,
                         "X-Forwarded-For: 192.0.2.7\r\n"
                         "x-FORWARDED-for: 192.0.2.8, \t2001:0DB8:0::9 \r\n");
        REQUIRE(proxy.send_text(handshake));
        second = poll_until_connected(*host);
        REQUIRE(second);
        CHECK(host->remote_address(*second) == "2001:db8::9");
    }
    REQUIRE(poll_until_disconnected(*host));
    CHECK(host->remote_address(*second).empty());
    CHECK(host->remote_address(*first) == "127.0.0.1");
}

TEST_CASE("a kicked WebSocket peer cannot keep its slot by ignoring the close", "[websocket]") {
    constexpr std::uint16_t port = 47820;
    auto host = eng::WebSocketHost::create_server(port, 1);
    REQUIRE(host);
    RawClient player{port};
    REQUIRE(player.send_text(kHandshake));
    const auto peer = poll_until_connected(*host);
    REQUIRE(peer);
    REQUIRE(player.send_all(masked_frame_with_declared_length(1, 1)));
    host->disconnect(*peer);

    // The socket stays open and the client never acknowledges the close.
    std::vector<eng::NetEvent> events;
    host->poll(events);
    REQUIRE(events.size() == 1);
    CHECK(events.front().type == eng::NetEvent::Type::Disconnected);
    CHECK(events.front().peer == *peer);
    CHECK(host->peer_count() == 0);
    CHECK(host->remote_address(*peer).empty());
}

// A 64-bit length is entirely peer-controlled, and every use of it is a hazard:
// as a vector size it is an allocation request, as an index it is a read, and
// `header + len` wraps for values near the top of the range -- which would let
// a nine-byte buffer satisfy a "frame is complete" check. It also has to narrow
// to size_t, which is 32 bits on wasm32.
TEST_CASE("an over-long declared frame length closes the peer", "[websocket]") {
    constexpr std::uint16_t kPort = 47811;
    auto host = eng::WebSocketHost::create_server(kPort, 4);
    REQUIRE(host.has_value());

    RawClient client{kPort};
    REQUIRE(client.valid());
    REQUIRE(client.send_text(kHandshake));

    // Let the upgrade complete before the hostile frame arrives.
    std::vector<eng::NetEvent> events;
    bool connected = false;
    for (int i = 0; i < 400 && !connected; ++i) {
        events.clear();
        host->poll(events);
        for (const eng::NetEvent& event : events) {
            if (event.type == eng::NetEvent::Type::Connected) {
                connected = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    REQUIRE(connected);
    REQUIRE(host->peer_count() == 1);

    REQUIRE(client.send_all(masked_frame_with_declared_length(0xFFFFFFFFFFFFFFFFull, 9)));

    CHECK(poll_until_disconnected(*host));
    CHECK(host->peer_count() == 0);
}

// Bounding one frame is not enough on its own: FIN is the peer's to set, so a
// stream of individually-legal continuations can grow the reassembly buffer
// until the process dies.
TEST_CASE("an unterminated message is cut off before it exhausts memory", "[websocket]") {
    constexpr std::uint16_t kPort = 47812;
    auto host = eng::WebSocketHost::create_server(kPort, 4);
    REQUIRE(host.has_value());

    RawClient client{kPort};
    REQUIRE(client.valid());
    REQUIRE(client.send_text(kHandshake));

    std::vector<eng::NetEvent> events;
    bool connected = false;
    for (int i = 0; i < 400 && !connected; ++i) {
        events.clear();
        host->poll(events);
        for (const eng::NetEvent& event : events) {
            if (event.type == eng::NetEvent::Type::Connected) {
                connected = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    REQUIRE(connected);

    // 16 KiB per frame, never setting FIN. The cap is 256 KiB, so this runs
    // past it with room to spare while every individual frame stays legal.
    constexpr std::size_t kChunk = 16u * 1024u;
    bool disconnected = false;
    for (int frame = 0; frame < 64 && !disconnected; ++frame) {
        std::vector<std::uint8_t> bytes;
        // Continuation opcode 0x0 with no FIN bit, except the first which
        // opens the message as binary.
        bytes.push_back(frame == 0 ? 0x02 : 0x00);
        bytes.push_back(0x80 | 126);  // masked + 16-bit length
        bytes.push_back(static_cast<std::uint8_t>((kChunk >> 8) & 0xff));
        bytes.push_back(static_cast<std::uint8_t>(kChunk & 0xff));
        const std::array<std::uint8_t, 4> mask = {0x01, 0x02, 0x03, 0x04};
        bytes.insert(bytes.end(), mask.begin(), mask.end());
        for (std::size_t i = 0; i < kChunk; ++i) {
            bytes.push_back(mask[i % 4]);  // plaintext zeroes
        }
        if (!client.send_all(bytes)) {
            disconnected = true;  // the host hung up mid-write, which is the point
            break;
        }
        events.clear();
        host->poll(events);
        for (const eng::NetEvent& event : events) {
            if (event.type == eng::NetEvent::Type::Disconnected) {
                disconnected = true;
            }
        }
    }

    CHECK((disconnected || poll_until_disconnected(*host)));
    CHECK(host->peer_count() == 0);
}

// Every other hostile-input check here concerns a peer that has upgraded. This
// one concerns a peer that never does: it costs an attacker one TCP connection
// and no valid protocol at all, and `max_peers` of them lock out every real
// player for as long as the sockets stay open. On a public server that is the
// cheapest denial of service available.
TEST_CASE("un-upgraded connections are reaped so they cannot hold every slot", "[websocket]") {
    constexpr std::uint16_t kPort = 47813;
    constexpr std::size_t kMaxPeers = 4;
    // Generous on purpose. The assertions before the sleep require the idle
    // peers to still be here, so a deadline short enough to expire during a
    // scheduling stall on a loaded runner would fail for the wrong reason.
    constexpr auto kTimeout = std::chrono::milliseconds(600);
    auto host = eng::WebSocketHost::create_server(kPort, kMaxPeers, kTimeout);
    REQUIRE(host.has_value());

    // Fill every slot with sockets that connect and then say nothing at all.
    std::vector<std::unique_ptr<RawClient>> idle;
    for (std::size_t i = 0; i < kMaxPeers; ++i) {
        idle.push_back(std::make_unique<RawClient>(kPort));
        REQUIRE(idle.back()->valid());
    }
    std::vector<eng::NetEvent> events;
    host->poll(events);
    REQUIRE(host->peer_count() == kMaxPeers);

    // With the slots held, a legitimate client is refused -- this is the
    // damage the timeout exists to bound, and it holds either way.
    {
        RawClient blocked{kPort};
        REQUIRE(blocked.valid());
        REQUIRE(blocked.send_text(kHandshake));
        CHECK_FALSE(poll_until_connected(*host, 20));
        CHECK(host->peer_count() == kMaxPeers);
    }

    // Past the deadline the silent sockets are dropped. Without the timeout
    // they are still here, and this is the assertion that says so.
    std::this_thread::sleep_for(kTimeout + std::chrono::milliseconds(150));
    events.clear();
    host->poll(events);
    CHECK(host->peer_count() == 0);

    // Reaping a peer that was never announced must not announce its
    // departure: the game would be hearing about a player it never had.
    for (const eng::NetEvent& event : events) {
        CHECK(event.type != eng::NetEvent::Type::Disconnected);
    }

    // And the freed slots are usable, which is the point of freeing them.
    RawClient client{kPort};
    REQUIRE(client.valid());
    REQUIRE(client.send_text(kHandshake));
    CHECK(poll_until_connected(*host));
    CHECK(host->peer_count() == 1);
}

// The deadline is on the upgrade, not on the connection. A player who has
// joined and is merely quiet -- waiting at a menu, tabbed out, on a bad link
// -- must not be dropped by it.
TEST_CASE("an upgraded connection outlives the handshake deadline", "[websocket]") {
    constexpr std::uint16_t kPort = 47814;
    // The upgrade has to beat this deadline for the test to mean anything, so
    // the margin is against a stalled runner, not against a realistic upgrade
    // (which takes single-digit milliseconds).
    constexpr auto kTimeout = std::chrono::milliseconds(500);
    auto host = eng::WebSocketHost::create_server(kPort, 4, kTimeout);
    REQUIRE(host.has_value());

    RawClient client{kPort};
    REQUIRE(client.valid());
    REQUIRE(client.send_text(kHandshake));
    REQUIRE(poll_until_connected(*host));

    // Well past the deadline, sending nothing the entire time.
    std::vector<eng::NetEvent> events;
    for (int i = 0; i < 8; ++i) {
        std::this_thread::sleep_for(kTimeout / 2);
        events.clear();
        host->poll(events);
        for (const eng::NetEvent& event : events) {
            CHECK(event.type != eng::NetEvent::Type::Disconnected);
        }
    }
    CHECK(host->peer_count() == 1);
}

// The deadline bounds time; this bounds memory. Frame-length caps do not apply
// before the upgrade, because there is no framing yet -- so a peer that opens
// a request and never sends the blank line that ends it can stream bytes into
// the handshake buffer for as long as the deadline allows.
TEST_CASE("a peer cannot flood the pre-upgrade buffer", "[websocket]") {
    constexpr std::uint16_t kPort = 47815;
    auto host = eng::WebSocketHost::create_server(kPort, 4);
    REQUIRE(host.has_value());

    RawClient client{kPort};
    REQUIRE(client.valid());

    // A well-formed request line, then a header value that never terminates.
    REQUIRE(client.send_text("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Pad: "));

    const std::string filler(8192, 'A');
    std::vector<eng::NetEvent> events;
    bool closed = false;
    for (int i = 0; i < 32 && !closed; ++i) {
        if (!client.send_text(filler)) {
            closed = true;  // the host hung up mid-write, which is the point
            break;
        }
        events.clear();
        host->poll(events);
        closed = (host->peer_count() == 0);
    }
    CHECK(closed);
}

std::string fetch(eng::WebSocketHost& host, std::uint16_t port, const std::string& request) {
    RawClient client(port);
    REQUIRE(client.valid());
    REQUIRE(client.send_text(request + " HTTP/1.1\r\nHost: localhost\r\n\r\n"));
    return client.http_response(host);
}

TEST_CASE("HTTP paths return JSON or 404 and close without game events", "[websocket][http]") {
    constexpr std::uint16_t port = 47816;
    auto host = eng::WebSocketHost::create_server(port, 1);
    REQUIRE(host);
    host->set_get_handler([](std::string_view path) -> std::optional<std::string> {
        if (path == "/status.json")
            return R"({"ok":true})";
        if (path == "/leaderboard.json")
            return "[]";
        return std::nullopt;
    });
    const auto status = fetch(*host, port, "GET /status.json?refresh=1");
    CHECK(status.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(status.contains("Content-Type: application/json"));
    CHECK(status.contains("Content-Length: 11\r\n"));
    CHECK(status.contains("Access-Control-Allow-Origin: *\r\n"));
    CHECK(status.contains("Cache-Control: max-age=2\r\n"));
    CHECK(status.contains("Connection: close\r\n"));
    CHECK(status.ends_with("\r\n\r\n{\"ok\":true}"));
    CHECK(fetch(*host, port, "GET /leaderboard.json").ends_with("\r\n\r\n[]"));
    const auto missing = fetch(*host, port, "GET /status.json/extra");
    CHECK(missing.starts_with("HTTP/1.1 404 "));
    CHECK(missing.contains("Access-Control-Allow-Origin: *\r\n"));
    CHECK(fetch(*host, port, "POST /status.json").starts_with("HTTP/1.1 404 "));
    CHECK(host->peer_count() == 0);
}

#if !defined(__EMSCRIPTEN__)
TEST_CASE("HTTP streams binary files across polls without opening a game connection",
          "[websocket][http]") {
    constexpr std::uint16_t port = 47821;
    auto host = eng::WebSocketHost::create_server(port, 1);
    REQUIRE(host);
    test::TempDir dir;
    const auto path = dir.file("binary");
    std::string body(150000, '\0');
    body.front() = 'A';
    body.back() = 'B';
    REQUIRE((std::ofstream(path, std::ios::binary) << body).good());
    host->set_get_handler(
        [&](std::string_view) { return std::ifstream(path, std::ios::binary | std::ios::ate); });
    const auto response = fetch(*host, port, "GET /file");
    CHECK(response.starts_with("HTTP/1.1 200 OK\r\n"));
    CHECK(response.contains("Content-Type: application/octet-stream\r\n"));
    CHECK(response.contains("Content-Length: 150000\r\n"));
    CHECK(response.contains("Access-Control-Allow-Origin: *\r\n"));
    CHECK(response.ends_with(body));
    CHECK(host->peer_count() == 0);
}
#endif

TEST_CASE("GET still works at WebSocket capacity without opening another player slot",
          "[websocket][http]") {
    constexpr std::uint16_t port = 47817;
    auto host = eng::WebSocketHost::create_server(port, 1);
    REQUIRE(host);
    host->set_get_handler([](std::string_view) { return std::string{"{}"}; });
    RawClient player(port);
    REQUIRE(player.send_text(kHandshake));
    REQUIRE(poll_until_connected(*host));
    CHECK(fetch(*host, port, "GET /").starts_with("HTTP/1.1 200 "));
    RawClient extra(port);
    REQUIRE(extra.send_text(kHandshake));
    CHECK_FALSE(poll_until_connected(*host, 20));
    CHECK(host->peer_count() == 1);
}

TEST_CASE("the HTTP limit follows the address across connections and leaves upgrades available",
          "[websocket][http]") {
    constexpr std::uint16_t port = 47818;
    auto host = eng::WebSocketHost::create_server(port, 1);
    REQUIRE(host);
    unsigned calls = 0;
    host->set_get_handler([&](std::string_view) {
        ++calls;
        return std::string{"{}"};
    });
    for (unsigned i = 0; i < eng::WebSocketHost::kGetsPerTenSeconds; ++i)
        REQUIRE(fetch(*host, port, "GET /").starts_with("HTTP/1.1 200 "));
    CHECK(fetch(*host, port, "GET /another").starts_with("HTTP/1.1 429 "));
    CHECK(calls == eng::WebSocketHost::kGetsPerTenSeconds);
    RawClient other(port);
    REQUIRE(other.send_text("GET / HTTP/1.1\r\nX-Forwarded-For: 2001:db8::1\r\n\r\n"));
    CHECK(other.http_response(*host).starts_with("HTTP/1.1 200 "));
    RawClient player(port);
    REQUIRE(player.send_text(kHandshake));
    CHECK(poll_until_connected(*host));
}

}  // namespace

#if !defined(__EMSCRIPTEN__)
TEST_CASE("public JSON quotes hostile names and replaces malformed UTF-8", "[websocket][status]") {
    CHECK(game::json_string("a\"b\\c") == R"("a\"b\\c")");
    CHECK(game::json_string(std::string{"\0\t\n\r\x1f", 5}) ==
          R"("\u0000\u0009\u000a\u000d\u001f")");
    const std::string valid = "a\xc3\xa9\xe2\x82\xac\xf0\x9f\x8e\xae";
    CHECK(game::json_string(valid) == "\"" + valid + "\"");
    // Stray continuation, overlong slash, surrogate, out-of-range code point,
    // and a truncated sequence followed by an ASCII delimiter.
    CHECK(game::json_string("\x80\xc0\xaf") == R"("\ufffd\ufffd\ufffd")");
    CHECK(game::json_string("\xed\xa0\x80") == R"("\ufffd\ufffd\ufffd")");
    CHECK(game::json_string("\xf4\x90\x80\x80") == R"("\ufffd\ufffd\ufffd\ufffd")");
    CHECK(game::json_string("\xe2\x82\"") == R"("\ufffd\ufffd\"")");
}
#endif
