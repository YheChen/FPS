#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Thin ENet wrapper. Two channels (docs/packet-format.md):
//   Channel 0 (Reliable)   - reliable, ordered: handshake, events
//   Channel 1 (Sequenced)  - unreliable, sequenced: inputs, snapshots
// Peers are referenced by stable uint32 ids; ENet types never leak out.
// Main thread only.
namespace eng {

// Canonical numeric IP for address comparisons. IPv4-mapped IPv6 addresses
// share the IPv4 key. Invalid addresses (including names and ports) return "".
std::string normalize_address(std::string_view input);

enum class NetChannel : std::uint8_t {
    Reliable = 0,
    Sequenced = 1,
};

struct NetEvent {
    enum class Type : std::uint8_t {
        Connected,
        Disconnected,
        Message,
    };
    Type type = Type::Message;
    std::uint32_t peer = 0;
    NetChannel channel = NetChannel::Reliable;
    std::vector<std::uint8_t> data;  // only for Message
};

struct NetStats {
    std::uint64_t bytes_sent = 0;
    std::uint64_t bytes_received = 0;
    std::uint64_t packets_sent = 0;
    std::uint64_t packets_received = 0;
};

// Artificial network conditions for testing (applied per direction, i.e.
// latency_ms is ONE-WAY). Loss applies only to the unreliable Sequenced
// channel - dropping "reliable" sends above ENet would break semantics that
// real loss would not (ENet retransmits under the hood).
struct NetSimConfig {
    int latency_ms = 0;
    int jitter_ms = 0;  // uniform extra [0, jitter_ms]
    float loss_percent = 0.0f;

    bool enabled() const { return latency_ms > 0 || jitter_ms > 0 || loss_percent > 0.0f; }
};

// The surface the dedicated server needs from a transport. Lets ServerGame
// run identically over ENet (native clients) or WebSockets (browser
// clients). Peers are stable uint32 ids in a shared space; the concrete
// transport owns id allocation.
class IServerTransport {
public:
    virtual ~IServerTransport() = default;

    virtual void poll(std::vector<NetEvent>& out) = 0;
    virtual void send(std::uint32_t peer, std::span<const std::uint8_t> data, NetChannel channel,
                      bool reliable) = 0;
    virtual void broadcast(std::span<const std::uint8_t> data, NetChannel channel,
                           bool reliable) = 0;
    virtual void disconnect(std::uint32_t peer) = 0;
    // A final reliable message explains a planned restart. An immediate
    // disconnect can discard queued messages on transports such as ENet.
    virtual void disconnect_after_send(std::uint32_t peer) { disconnect(peer); }
    // Numeric IP without a port. Empty for unknown peers or local transports.
    virtual std::string remote_address(std::uint32_t) const { return {}; }
    // Zero for transports without a peer round-trip estimate.
    virtual std::uint32_t rtt_ms(std::uint32_t) const { return 0; }
    virtual std::size_t peer_count() const = 0;
    virtual const NetStats& stats() const = 0;
};

class NetHost final : public IServerTransport {
public:
    static std::optional<NetHost> create_server(std::uint16_t port, std::size_t max_peers);
    static std::optional<NetHost> create_client();

    ~NetHost();
    NetHost(NetHost&&) noexcept;
    NetHost& operator=(NetHost&&) noexcept;
    NetHost(const NetHost&) = delete;
    NetHost& operator=(const NetHost&) = delete;

    // Client only: begins connecting; the Connected event arrives via poll().
    // Returns the peer id the connection will use.
    std::optional<std::uint32_t> connect(const std::string& host, std::uint16_t port);

    // Pumps all pending events (non-blocking).
    void poll(std::vector<NetEvent>& out) override;

    void send(std::uint32_t peer, std::span<const std::uint8_t> data, NetChannel channel,
              bool reliable) override;
    void broadcast(std::span<const std::uint8_t> data, NetChannel channel, bool reliable) override;

    // Graceful disconnect; the Disconnected event arrives via poll().
    void disconnect(std::uint32_t peer) override;
    void disconnect_after_send(std::uint32_t peer) override;
    std::string remote_address(std::uint32_t peer) const override;

    // Round-trip time estimate for a peer, milliseconds (0 if unknown).
    std::uint32_t rtt_ms(std::uint32_t peer) const override;

    std::size_t peer_count() const override;
    const NetStats& stats() const override;

    // Enable/adjust simulated latency/jitter/loss (deterministic RNG).
    void set_simulation(const NetSimConfig& config);
    const NetSimConfig& simulation() const;

private:
    NetHost();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace eng
