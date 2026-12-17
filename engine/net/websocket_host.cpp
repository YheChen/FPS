#include "engine/net/websocket_host.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "engine/core/log.h"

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

// --- SHA-1 (for the Sec-WebSocket-Accept handshake only) -------------------
std::array<std::uint8_t, 20> sha1(const std::string& input) {
    std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    const auto rol = [](std::uint32_t v, int b) {
        return static_cast<std::uint32_t>((v << b) | (v >> (32 - b)));
    };

    std::string msg = input;
    const std::uint64_t bit_len = static_cast<std::uint64_t>(msg.size()) * 8;
    msg.push_back(static_cast<char>(0x80));
    while (msg.size() % 64 != 56) {
        msg.push_back('\0');
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<char>((bit_len >> (i * 8)) & 0xff));
    }

    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            const auto* p = reinterpret_cast<const std::uint8_t*>(msg.data() + chunk + i * 4);
            w[i] = (static_cast<std::uint32_t>(p[0]) << 24) |
                   (static_cast<std::uint32_t>(p[1]) << 16) |
                   (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f = 0, k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const std::uint32_t tmp = rol(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rol(b, 30);
            b = a;
            a = tmp;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }

    std::array<std::uint8_t, 20> out{};
    for (std::size_t i = 0; i < 5; ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>((h[i] >> 24) & 0xff);
        out[i * 4 + 1] = static_cast<std::uint8_t>((h[i] >> 16) & 0xff);
        out[i * 4 + 2] = static_cast<std::uint8_t>((h[i] >> 8) & 0xff);
        out[i * 4 + 3] = static_cast<std::uint8_t>(h[i] & 0xff);
    }
    return out;
}

std::string base64(std::span<const std::uint8_t> data) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    std::size_t i = 0;
    while (i + 2 < data.size()) {
        const std::uint32_t n = (static_cast<std::uint32_t>(data[i]) << 16) |
                                (static_cast<std::uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out.push_back(kTable[(n >> 18) & 0x3f]);
        out.push_back(kTable[(n >> 12) & 0x3f]);
        out.push_back(kTable[(n >> 6) & 0x3f]);
        out.push_back(kTable[n & 0x3f]);
        i += 3;
    }
    if (i < data.size()) {
        std::uint32_t n = static_cast<std::uint32_t>(data[i]) << 16;
        const bool two = (i + 1 < data.size());
        if (two) {
            n |= static_cast<std::uint32_t>(data[i + 1]) << 8;
        }
        out.push_back(kTable[(n >> 18) & 0x3f]);
        out.push_back(kTable[(n >> 12) & 0x3f]);
        out.push_back(two ? kTable[(n >> 6) & 0x3f] : '=');
        out.push_back('=');
    }
    return out;
}

std::string last_header(const std::string& request, const std::string& key) {
    // A proxy may append a second X-Forwarded-For line. Its last entry
    // takes precedence over every earlier line, even if it is blank.
    std::string result;
    std::size_t pos = 0;
    while (pos < request.size()) {
        const std::size_t eol = request.find("\r\n", pos);
        const std::string line = request.substr(pos, eol - pos);
        const std::size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = line.substr(0, colon);
            for (char& ch : name) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (name == key) {
                std::string value = line.substr(colon + 1);
                std::size_t start = value.find_first_not_of(" \t");
                std::size_t end = value.find_last_not_of(" \t");
                result = start == std::string::npos ? std::string{}
                                                    : value.substr(start, end - start + 1);
            }
        }
        if (eol == std::string::npos) {
            break;
        }
        pos = eol + 2;
    }
    return result;
}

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

std::string_view get_path(std::string_view request) {
    auto line = request.substr(0, request.find("\r\n"));
    if (!line.starts_with("GET /") || !(line.ends_with(" HTTP/1.1") || line.ends_with(" HTTP/1.0")))
        return {};
    line.remove_prefix(4);
    line.remove_suffix(9);
    if (line.find_first_of(" \t\r\n") != std::string_view::npos)
        return {};
    return line.substr(0, line.find('?'));
}

constexpr std::uint8_t kOpText = 0x1;
constexpr std::uint8_t kOpBinary = 0x2;
constexpr std::uint8_t kOpClose = 0x8;
constexpr std::uint8_t kOpPing = 0x9;
constexpr std::uint8_t kOpPong = 0xA;

// Caps on what a peer may declare. The length field in a WebSocket header is
// 64 bits wide and entirely peer-controlled, so it is bounded before it is
// used as an allocation size, as an index, or in any arithmetic that could
// wrap -- and bounding it is also what makes the narrowing cast to size_t
// below sound on wasm32, where size_t is 32 bits.
//
// The largest legitimate message is a full snapshot, which is a couple of
// hundred bytes; 64 KiB per frame and 256 KiB reassembled leave enormous room
// while still refusing to allocate on demand for a hostile peer.
constexpr std::uint64_t kMaxFramePayload = 64u * 1024u;
constexpr std::size_t kMaxMessageLength = 256u * 1024u;

// The caps above cover framed traffic, which only exists after the upgrade.
// Before it there is no framing to bound, so a peer that opens an HTTP request
// and never sends the blank line ending it could otherwise stream into the
// handshake buffer for the whole timeout window. A real upgrade request is a
// few hundred bytes.
constexpr std::size_t kMaxHandshakeBytes = 16u * 1024u;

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
        // Reassembly across continuation frames.
        std::vector<std::uint8_t> message;
        std::uint8_t message_opcode = 0;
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
                status = "200 OK";
                body = std::move(*result);
            }
        }
        const auto response = std::format(
            "HTTP/1.1 {}\r\nContent-Type: application/json; charset=utf-8\r\n"
            "Access-Control-Allow-Origin: *\r\nCache-Control: max-age=2\r\n"
            "Connection: close\r\nContent-Length: {}\r\n\r\n{}",
            status, body.size(), body);
        conn.out.assign(response.begin(), response.end());
        conn.closing = true;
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
            const auto room = conn.handshaked
                                  ? buffer.size()
                                  : std::min(buffer.size(), kMaxHandshakeBytes - conn.in.size());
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

        // Handshake once we have the full HTTP header.
        if (!conn.handshaked && !conn.closing && !closed) {
            std::string request(conn.in.begin(), conn.in.end());
            const std::size_t header_end = request.find("\r\n\r\n");
            if (header_end != std::string::npos) {
                request.resize(header_end + 4);
                const auto path = get_path(request);
                conn.address =
                    websocket_client_address(conn.address, last_header(request, "x-forwarded-for"));
                const std::string key = last_header(request, "sec-websocket-key");
                auto upgrade = last_header(request, "upgrade");
                for (char& c : upgrade)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (upgrade != "websocket") {
                    impl_->answer_get(conn, path, now);
                } else if (path.empty() || key.empty() || impl_->upgraded >= impl_->max_peers) {
                    closed = true;
                } else {
                    const std::string accept_src = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
                    const std::string accept = base64(sha1(accept_src));
                    const std::string response =
                        "HTTP/1.1 101 Switching Protocols\r\n"
                        "Upgrade: websocket\r\n"
                        "Connection: Upgrade\r\n"
                        "Sec-WebSocket-Accept: " +
                        accept + "\r\n\r\n";
                    conn.out.insert(conn.out.end(), response.begin(), response.end());
                    conn.in.erase(conn.in.begin(),
                                  conn.in.begin() + static_cast<std::ptrdiff_t>(header_end + 4));
                    conn.handshaked = true;
                    ++impl_->upgraded;
                    out.push_back({NetEvent::Type::Connected, id, NetChannel::Reliable, {}});
                }
            } else if (conn.in.size() == kMaxHandshakeBytes) {
                closed = true;
            }
        }

        // Parse complete frames.
        while (conn.handshaked && !closed) {
            if (conn.in.size() < 2) {
                break;
            }
            const std::uint8_t b0 = conn.in[0];
            const std::uint8_t b1 = conn.in[1];
            const bool fin = (b0 & 0x80) != 0;
            const std::uint8_t opcode = b0 & 0x0f;
            const bool masked = (b1 & 0x80) != 0;
            std::uint64_t len = b1 & 0x7f;
            std::size_t header = 2;
            if (len == 126) {
                if (conn.in.size() < 4) {
                    break;
                }
                len = (static_cast<std::uint64_t>(conn.in[2]) << 8) | conn.in[3];
                header = 4;
            } else if (len == 127) {
                if (conn.in.size() < 10) {
                    break;
                }
                len = 0;
                for (int i = 0; i < 8; ++i) {
                    len = (len << 8) | conn.in[2 + static_cast<std::size_t>(i)];
                }
                header = 10;
            }
            // Client frames MUST be masked (RFC 6455 5.1).
            if (!masked) {
                log::warn("WebSocket peer {}: unmasked client frame, closing", id);
                closed = true;
                break;
            }
            // Checked before `len` is used for anything at all. Without this,
            // a declared length near 2^64 both wraps `data_off + len` (so the
            // incomplete-frame check below passes on a short buffer) and asks
            // for a 16-exabyte allocation.
            if (len > kMaxFramePayload) {
                log::warn("WebSocket peer {}: frame declares {} bytes (limit {}), closing", id, len,
                          kMaxFramePayload);
                closed = true;
                break;
            }
            const auto payload_len = static_cast<std::size_t>(len);
            const std::size_t mask_off = header;
            const std::size_t data_off = header + 4;
            if (conn.in.size() < data_off + payload_len) {
                break;  // frame incomplete; wait for more bytes
            }
            std::array<std::uint8_t, 4> mask = {conn.in[mask_off], conn.in[mask_off + 1],
                                                conn.in[mask_off + 2], conn.in[mask_off + 3]};
            std::vector<std::uint8_t> payload(payload_len);
            for (std::size_t i = 0; i < payload_len; ++i) {
                payload[i] = static_cast<std::uint8_t>(conn.in[data_off + i] ^ mask[i % 4]);
            }
            conn.in.erase(conn.in.begin(),
                          conn.in.begin() + static_cast<std::ptrdiff_t>(data_off + payload_len));

            if (opcode == kOpClose) {
                impl_->queue_close(conn);
                closed = true;
                break;
            }
            if (opcode == kOpPing) {
                append_frame(conn.out, kOpPong, payload);
                continue;
            }
            if (opcode == kOpPong) {
                continue;
            }
            // Data frame (binary/text or continuation). Reassemble.
            //
            // Bounding the total matters separately from bounding one frame: a
            // peer that never sets FIN can otherwise grow this buffer with
            // legally-sized continuations until the process dies.
            if (conn.message.size() + payload.size() > kMaxMessageLength) {
                log::warn("WebSocket peer {}: reassembled message exceeds {} bytes, closing", id,
                          kMaxMessageLength);
                closed = true;
                break;
            }
            if (opcode == kOpBinary || opcode == kOpText) {
                conn.message = std::move(payload);
                conn.message_opcode = opcode;
            } else {  // continuation
                conn.message.insert(conn.message.end(), payload.begin(), payload.end());
            }
            if (fin) {
                ++impl_->stats.packets_received;
                out.push_back(
                    {NetEvent::Type::Message, id, NetChannel::Reliable, std::move(conn.message)});
                conn.message.clear();
            }
        }

        impl_->flush(conn);
        if (closed || (!conn.handshaked && conn.closing && conn.out.empty())) {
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
