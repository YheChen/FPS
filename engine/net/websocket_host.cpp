#include "engine/net/websocket_host.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "engine/core/log.h"
#include "engine/net/websocket_handshake.h"
#include "engine/net/websocket_parser.h"

// --- cross-platform socket shim --------------------------------------------
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
using ws_len_t = int;  // Winsock send/recv take int lengths
using addr_len_t = int;
#define ENG_CLOSESOCK closesocket
#define ENG_WOULDBLOCK (WSAGetLastError() == WSAEWOULDBLOCK)
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
using ws_len_t = std::size_t;  // POSIX send/recv take size_t lengths
using addr_len_t = socklen_t;
#define INVALID_SOCKET (-1)
#define ENG_CLOSESOCK ::close
#define ENG_WOULDBLOCK (errno == EWOULDBLOCK || errno == EAGAIN)
#endif

namespace eng {

std::string websocket_client_address(std::string_view tcp_peer, std::string_view forwarded_for) {
    const auto peer = normalize_address(tcp_peer);
    if (!peer.starts_with("127.") && peer != "::1")
        return peer;

    // Earlier entries can be supplied by the client. Never fall back to
    // one of them if the last hop is empty or malformed.
    const auto comma = forwarded_for.rfind(',');
    if (comma != std::string_view::npos)
        forwarded_for.remove_prefix(comma + 1);
    const auto first = forwarded_for.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return peer;
    const auto last = forwarded_for.find_last_not_of(" \t");
    const auto forwarded = normalize_address(forwarded_for.substr(first, last - first + 1));
    return forwarded.empty() ? peer : forwarded;
}

namespace {

void set_nonblocking(socket_t fd) {
#if defined(_WIN32)
    u_long mode = 1;
    ioctlsocket(fd, FIONBIO, &mode);
#else
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif
}

void set_nodelay(socket_t fd) {
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
#if defined(SO_NOSIGPIPE)
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, reinterpret_cast<const char*>(&one), sizeof(one));
#endif
}

constexpr std::uint8_t kOpBinary = 0x2;
constexpr std::uint8_t kOpClose = 0x8;
constexpr std::uint8_t kOpPong = 0xA;

// Appends a server->client frame (never masked) with the given opcode.
void append_frame(std::vector<std::uint8_t>& out, std::uint8_t opcode,
                  std::span<const std::uint8_t> payload) {
    out.push_back(static_cast<std::uint8_t>(0x80 | opcode));  // FIN + opcode
    const std::size_t n = payload.size();
    if (n < 126) {
        out.push_back(static_cast<std::uint8_t>(n));
    } else if (n <= 0xFFFF) {
        out.push_back(126);
        out.push_back(static_cast<std::uint8_t>((n >> 8) & 0xff));
        out.push_back(static_cast<std::uint8_t>(n & 0xff));
    } else {
        out.push_back(127);
        for (int i = 7; i >= 0; --i) {
            out.push_back(
                static_cast<std::uint8_t>((static_cast<std::uint64_t>(n) >> (i * 8)) & 0xff));
        }
    }
    out.insert(out.end(), payload.begin(), payload.end());
}

}  // namespace

struct WebSocketHost::Impl {
    socket_t listener = INVALID_SOCKET;
    std::size_t max_peers = 8;
    std::chrono::milliseconds handshake_timeout = WebSocketHost::kDefaultHandshakeTimeout;
    std::uint32_t next_peer_id = 1;
    NetStats stats;
    GetHandler get_handler;
    std::size_t upgraded = 0;
    std::chrono::steady_clock::time_point reset_at{};
    std::unordered_map<std::string, unsigned> requests;

    struct Connection {
        socket_t fd = INVALID_SOCKET;
        std::string address;
        std::chrono::steady_clock::time_point accepted_at{};
        bool handshaked = false;
        bool closing = false;
        std::vector<std::uint8_t> in;   // raw bytes received, not yet parsed
        std::vector<std::uint8_t> out;  // framed bytes pending send
        std::optional<std::ifstream> download;
        std::size_t remaining = 0;
        // Reassembly across continuation frames.
        std::vector<std::uint8_t> message;
    };
    std::unordered_map<std::uint32_t, Connection> peers;

    ~Impl() {
        for (auto& [id, conn] : peers) {
            if (conn.fd != INVALID_SOCKET) {
                ENG_CLOSESOCK(conn.fd);
            }
        }
        if (listener != INVALID_SOCKET) {
            ENG_CLOSESOCK(listener);
        }
#if defined(_WIN32)
        WSACleanup();
#endif
    }

    void queue_close(Connection& conn) {
        if (!conn.closing) {
            append_frame(conn.out, kOpClose, {});
            conn.closing = true;
        }
    }

    bool allow_get(std::string address, std::chrono::steady_clock::time_point now) {
        if (now >= reset_at) {
            requests.clear();
            reset_at = now + std::chrono::seconds(10);
        }
        // Bound the table even when every request comes from a different IP.
        constexpr std::size_t kMaxAddresses = 4096;
        if (requests.size() >= kMaxAddresses && !requests.contains(address))
            return false;
        auto& count = requests[std::move(address)];
        if (count >= kGetsPerTenSeconds)
            return false;
        ++count;
        return true;
    }

    void answer_get(Connection& conn, std::string_view path,
                    std::chrono::steady_clock::time_point now) {
        std::string_view status = "404 Not Found";
        std::string body = R"({"error":"not found"})";
        if (!allow_get(conn.address, now)) {
            status = "429 Too Many Requests";
            body = R"({"error":"too many requests"})";
        } else if (get_handler && !path.empty()) {
            if (auto result = get_handler(path)) {
                if (auto* json = std::get_if<std::string>(&*result)) {
                    status = "200 OK";
                    body = std::move(*json);
                } else {
                    auto& file = std::get<std::ifstream>(*result);
                    const auto size = file.tellg();
                    if (size > 0 && file.seekg(0)) {
                        status = "200 OK";
                        body.clear();
                        conn.download.emplace(std::move(file));
                        conn.remaining = static_cast<std::size_t>(size);
                    }
                }
            }
        }
        const auto response = std::format(
            "HTTP/1.1 {}\r\nContent-Type: {}\r\n"
            "Access-Control-Allow-Origin: *\r\nCache-Control: max-age=2\r\n"
            "Connection: close\r\nContent-Length: {}\r\n\r\n{}",
            status, conn.download ? "application/octet-stream" : "application/json; charset=utf-8",
            conn.download ? conn.remaining : body.size(), body);
        conn.out.assign(response.begin(), response.end());
        conn.closing = true;
    }

    // At most one chunk per poll, and none while the socket is backed up.
    // A slow reader holds only one buffer, even for a multi-megabyte GET.
    void read_chunk(Connection& conn) {
        constexpr std::size_t kChunkBytes = 64 * 1024;
        const auto count = std::min(conn.remaining, kChunkBytes);
        conn.out.resize(count);
        if (!conn.download->read(reinterpret_cast<char*>(conn.out.data()),
                                 static_cast<std::streamsize>(count))) {
            conn.remaining = 0;
            conn.out.clear();
            return;
        }
        conn.remaining -= count;
    }

    // Tries to flush a connection's outgoing buffer; keeps the remainder.
    void flush(Connection& conn) {
#if defined(MSG_NOSIGNAL)
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        std::size_t sent = 0;
        while (sent < conn.out.size()) {
            const auto n = ::send(conn.fd, reinterpret_cast<const char*>(conn.out.data() + sent),
                                  static_cast<ws_len_t>(conn.out.size() - sent), flags);
            if (n > 0) {
                sent += static_cast<std::size_t>(n);
                stats.bytes_sent += static_cast<std::uint64_t>(n);
            } else {
                break;  // EWOULDBLOCK or error; retry next poll
            }
        }
        conn.out.erase(conn.out.begin(), conn.out.begin() + static_cast<std::ptrdiff_t>(sent));
    }
};

WebSocketHost::WebSocketHost() : impl_(std::make_unique<Impl>()) {}
WebSocketHost::~WebSocketHost() = default;
WebSocketHost::WebSocketHost(WebSocketHost&&) noexcept = default;
WebSocketHost& WebSocketHost::operator=(WebSocketHost&&) noexcept = default;

void WebSocketHost::set_get_handler(GetHandler handler) {
    impl_->get_handler = std::move(handler);
}

std::optional<WebSocketHost> WebSocketHost::create_server(
    std::uint16_t port, std::size_t max_peers, std::chrono::milliseconds handshake_timeout) {
#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        log::error("WSAStartup failed");
        return std::nullopt;
    }
#endif
    WebSocketHost host;
    host.impl_->max_peers = max_peers;
    host.impl_->handshake_timeout = handshake_timeout;
    host.impl_->listener = socket(AF_INET, SOCK_STREAM, 0);
    if (host.impl_->listener == INVALID_SOCKET) {
        log::error("WebSocket: socket() failed");
        return std::nullopt;
    }
    int one = 1;
    setsockopt(host.impl_->listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one),
               sizeof(one));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);
    if (bind(host.impl_->listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        log::error("WebSocket: bind to port {} failed (in use?)", port);
        return std::nullopt;
    }
    if (listen(host.impl_->listener, 16) != 0) {
        log::error("WebSocket: listen() failed");
        return std::nullopt;
    }
    set_nonblocking(host.impl_->listener);
    log::info("WebSocket server listening on ws://0.0.0.0:{}", port);
    return host;
}

void WebSocketHost::poll(std::vector<NetEvent>& out) {
    // Accept new connections.
    while (true) {
        sockaddr_in remote{};
        addr_len_t length = sizeof(remote);
        const socket_t fd = accept(impl_->listener, reinterpret_cast<sockaddr*>(&remote), &length);
        if (fd == INVALID_SOCKET) {
            break;
        }
        // A full game must still answer HTTP. Extra sockets may only upgrade
        // if an actual WebSocket slot is free when their request is parsed.
        constexpr std::size_t kHttpHeadroom = 8;
        const auto extra = impl_->get_handler ? kHttpHeadroom : 0;
        if (impl_->peers.size() >= impl_->max_peers + extra) {
            ENG_CLOSESOCK(fd);
            continue;
        }
        char address[INET_ADDRSTRLEN]{};
        if (!inet_ntop(AF_INET, &remote.sin_addr, address, sizeof(address))) {
            ENG_CLOSESOCK(fd);
            continue;
        }
        set_nonblocking(fd);
        set_nodelay(fd);
        const std::uint32_t id = impl_->next_peer_id++;
        auto& conn = impl_->peers[id];
        conn.fd = fd;
        conn.address = address;
        conn.accepted_at = std::chrono::steady_clock::now();
    }

    std::vector<std::uint32_t> dead;
    // One reading for the whole sweep, so peers are judged against the same
    // instant rather than drifting apart across a long poll.
    const auto now = std::chrono::steady_clock::now();
    for (auto& [id, conn] : impl_->peers) {
        // Read whatever is available.
        std::array<std::uint8_t, 4096> buffer;
        // An admin kick must release the slot even when the client ignores
        // our close frame. Give queued output one last flush below.
        bool closed =
            conn.handshaked ? conn.closing : now - conn.accepted_at > impl_->handshake_timeout;
        while (!closed && !conn.closing) {
            const auto room = conn.handshaked ? buffer.size()
                                              : std::min(buffer.size(),
                                                         kWebSocketHandshakeBytes - conn.in.size());
            if (room == 0)
                break;
            const auto n = recv(conn.fd, reinterpret_cast<char*>(buffer.data()),
                                static_cast<ws_len_t>(room), 0);
            if (n > 0) {
                conn.in.insert(conn.in.end(), buffer.begin(),
                               buffer.begin() + static_cast<std::ptrdiff_t>(n));
                impl_->stats.bytes_received += static_cast<std::uint64_t>(n);
            } else if (n == 0) {
                closed = true;  // peer closed
                break;
            } else {
                if (!ENG_WOULDBLOCK) {
                    closed = true;
                }
                break;
            }
        }

        if (!conn.handshaked && !conn.closing && !closed) {
            using Kind = WebSocketRequest::Kind;
            const auto request = parse_websocket_request(conn.in);
            if (request.consumed)
                conn.address = websocket_client_address(conn.address, request.forwarded_for);
            if (request.kind == Kind::Http) {
                impl_->answer_get(conn, request.path, now);
            } else if (request.kind == Kind::Invalid) {
                closed = true;
            } else if (request.kind == Kind::Upgrade) {
                if (impl_->upgraded >= impl_->max_peers) {
                    closed = true;
                } else {
                    const std::string response =
                        "HTTP/1.1 101 Switching Protocols\r\n"
                        "Upgrade: websocket\r\n"
                        "Connection: Upgrade\r\n"
                        "Sec-WebSocket-Accept: " +
                        websocket_accept(request.key) + "\r\n\r\n";
                    conn.out.insert(conn.out.end(), response.begin(), response.end());
                    conn.in.erase(conn.in.begin(),
                                  conn.in.begin() + static_cast<std::ptrdiff_t>(request.consumed));
                    conn.handshaked = true;
                    ++impl_->upgraded;
                    out.push_back({NetEvent::Type::Connected, id, NetChannel::Reliable, {}});
                }
            }
        }

        // Keep any partial frame for the next poll. Advance a view through
        // complete frames so the unread suffix is moved only once.
        std::span<const std::uint8_t> input{conn.in};
        while (conn.handshaked && !closed && !input.empty()) {
            using Kind = WebSocketFrame::Kind;
            auto frame = parse_websocket_frame(input, conn.message);
            if (frame.kind == Kind::Incomplete)
                break;
            input = input.subspan(frame.consumed);
            switch (frame.kind) {
                case Kind::Unmasked:
                    log::warn("WebSocket peer {}: unmasked client frame, closing", id);
                    closed = true;
                    break;
                case Kind::FrameTooLarge:
                    log::warn("WebSocket peer {}: frame declares {} bytes (limit {}), closing", id,
                              frame.length, kWebSocketFrameBytes);
                    closed = true;
                    break;
                case Kind::MessageTooLarge:
                    log::warn("WebSocket peer {}: reassembled message exceeds {} bytes, closing",
                              id, kWebSocketMessageBytes);
                    closed = true;
                    break;
                case Kind::Close:
                    impl_->queue_close(conn);
                    closed = true;
                    break;
                case Kind::Ping:
                    append_frame(conn.out, kOpPong, frame.payload);
                    break;
                case Kind::Message:
                    ++impl_->stats.packets_received;
                    out.push_back({NetEvent::Type::Message, id, NetChannel::Reliable,
                                   std::move(frame.payload)});
                    break;
                case Kind::Incomplete:
                case Kind::Fragment:
                case Kind::Pong:
                    break;
            }
        }
        const auto consumed = conn.in.size() - input.size();
        if (consumed)
            conn.in.erase(conn.in.begin(), conn.in.begin() + static_cast<std::ptrdiff_t>(consumed));

        if (!closed && conn.remaining && conn.out.empty())
            impl_->read_chunk(conn);
        const auto pending = conn.out.size();
        impl_->flush(conn);
        // Bound idle time, not total download time on a slower connection.
        if (conn.download && conn.out.size() < pending)
            conn.accepted_at = now;
        if (closed || (!conn.handshaked && conn.closing && conn.out.empty() && !conn.remaining)) {
            dead.push_back(id);
        }
    }

    for (const std::uint32_t id : dead) {
        auto it = impl_->peers.find(id);
        if (it == impl_->peers.end()) {
            continue;
        }
        // Only a peer that upgraded was ever announced as Connected, and only
        // that peer's departure is news. Reporting a Disconnected for one that
        // never upgraded would be the first the game ever heard of it -- and
        // under the flood this timeout exists to stop, it would be a steady
        // stream of them.
        const bool announced = it->second.handshaked;
        ENG_CLOSESOCK(it->second.fd);
        impl_->peers.erase(it);
        if (announced) {
            --impl_->upgraded;
            out.push_back({NetEvent::Type::Disconnected, id, NetChannel::Reliable, {}});
        }
    }
}

void WebSocketHost::send(std::uint32_t peer, std::span<const std::uint8_t> data, NetChannel, bool) {
    const auto it = impl_->peers.find(peer);
    if (it == impl_->peers.end() || !it->second.handshaked || it->second.closing) {
        return;
    }
    append_frame(it->second.out, kOpBinary, data);
    ++impl_->stats.packets_sent;
    impl_->flush(it->second);
}

void WebSocketHost::broadcast(std::span<const std::uint8_t> data, NetChannel channel,
                              bool reliable) {
    for (auto& [id, conn] : impl_->peers) {
        send(id, data, channel, reliable);
    }
}

void WebSocketHost::disconnect(std::uint32_t peer) {
    const auto it = impl_->peers.find(peer);
    if (it != impl_->peers.end()) {
        impl_->queue_close(it->second);
        impl_->flush(it->second);
    }
}

std::string WebSocketHost::remote_address(std::uint32_t peer) const {
    const auto it = impl_->peers.find(peer);
    if (it == impl_->peers.end() || !it->second.handshaked)
        return {};
    return it->second.address;
}

std::size_t WebSocketHost::peer_count() const {
    return impl_->peers.size();
}

const NetStats& WebSocketHost::stats() const {
    return impl_->stats;
}

}  // namespace eng
