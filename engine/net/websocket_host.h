#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "engine/net/transport.h"

// Minimal RFC 6455 WebSocket server implementing IServerTransport, so the
// dedicated server can accept browser (WASM) clients. Plain ws:// only:
// TLS is terminated by a reverse proxy in production (docs/deploy.md), which
// keeps this code small and dependency-free.
//
// WebSockets are reliable + ordered (TCP underneath), so the NetChannel /
// reliable arguments are ignored on send - every message is delivered
// reliably in order. Binary frames carry the same serialized protocol
// messages as the ENet transport. Main thread only.
namespace eng {

// The socket provides the numeric peer IP. Only a loopback proxy may
// override it with the address it appended to X-Forwarded-For.
std::string websocket_client_address(std::string_view tcp_peer, std::string_view forwarded_for);

class WebSocketHost final : public IServerTransport {
public:
    // How long a connection may sit accepted-but-not-upgraded before it is
    // dropped. A socket that never speaks still holds a peer slot, so without
    // a deadline `max_peers` idle connections -- which cost an attacker
    // nothing and need no valid protocol -- lock every real player out. Ten
    // seconds is far past what a real upgrade takes and far short of what an
    // attacker needs.
    static constexpr std::chrono::milliseconds kDefaultHandshakeTimeout{10'000};

    // Ordinary GETs are served during poll, before a peer is announced.
    // Return JSON, a binary stream positioned at its validated length
    // (opened with std::ios::ate), or nullopt for 404.
    using GetResponse = std::variant<std::string, std::ifstream>;
    using GetHandler = std::function<std::optional<GetResponse>(std::string_view path)>;
    void set_get_handler(GetHandler handler);
    static constexpr unsigned kGetsPerTenSeconds = 60;

    static std::optional<WebSocketHost> create_server(
        std::uint16_t port, std::size_t max_peers,
        std::chrono::milliseconds handshake_timeout = kDefaultHandshakeTimeout);

    ~WebSocketHost() override;
    WebSocketHost(WebSocketHost&&) noexcept;
    WebSocketHost& operator=(WebSocketHost&&) noexcept;
    WebSocketHost(const WebSocketHost&) = delete;
    WebSocketHost& operator=(const WebSocketHost&) = delete;

    void poll(std::vector<NetEvent>& out) override;
    void send(std::uint32_t peer, std::span<const std::uint8_t> data, NetChannel channel,
              bool reliable) override;
    void broadcast(std::span<const std::uint8_t> data, NetChannel channel, bool reliable) override;
    void disconnect(std::uint32_t peer) override;
    std::string remote_address(std::uint32_t peer) const override;
    std::size_t peer_count() const override;
    const NetStats& stats() const override;

private:
    WebSocketHost();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace eng
