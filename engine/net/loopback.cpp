#include "engine/net/loopback.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace eng {
namespace {

using Time = std::chrono::steady_clock::time_point;
constexpr std::uint32_t kPeer = 1;

struct Inbox {
    struct Packet {
        Time due;
        NetEvent event;
    };
    std::deque<Packet> queue;
    NetStats stats;
    bool connected = false;
    bool disconnected = false;

    void poll(std::vector<NetEvent>& out, Time now, bool closed) {
        if (!connected) {
            out.push_back({NetEvent::Type::Connected, kPeer, NetChannel::Reliable, {}});
            connected = true;
        }
        // FIFO also prevents jitter reordering reliable messages or allowing
        // an old snapshot to arrive after a newer one.
        while (!queue.empty() && queue.front().due <= now) {
            auto& packet = queue.front().event;
            stats.bytes_received += packet.data.size();
            ++stats.packets_received;
            out.push_back(std::move(packet));
            queue.pop_front();
        }
        // A server can send a final reliable rejection before disconnecting.
        if (closed && queue.empty() && !disconnected) {
            out.push_back({NetEvent::Type::Disconnected, kPeer, NetChannel::Reliable, {}});
            disconnected = true;
        }
    }
};

struct Link {
    explicit Link(LoopbackClock clock) : now(std::move(clock)) {}
    LoopbackClock now;
    Inbox server;
    Inbox client;
    bool closed = false;
    NetSimConfig sim;
    // Same test-only network impairment as NetHost, outside game simulation.
    std::mt19937 rng{0xC0FFEEu};

    void send(Inbox& from, Inbox& to, std::span<const std::uint8_t> data, NetChannel channel,
              bool reliable) {
        if (closed)
            return;
        if (!reliable && channel == NetChannel::Sequenced && sim.loss_percent > 0.0f &&
            std::uniform_real_distribution<float>(0.0f, 100.0f)(rng) < sim.loss_percent)
            return;
        auto due = now() + std::chrono::milliseconds(std::max(0, sim.latency_ms));
        if (sim.jitter_ms > 0)
            due += std::chrono::milliseconds(
                std::uniform_int_distribution<int>(0, sim.jitter_ms)(rng));
        to.queue.push_back(
            {due, {NetEvent::Type::Message, kPeer, channel, {data.begin(), data.end()}}});
        from.stats.bytes_sent += data.size();
        ++from.stats.packets_sent;
    }

    std::uint32_t rtt_ms() const {
        // Expected round trip, including the mean of two uniform jitter draws.
        const auto one_way = static_cast<std::uint32_t>(std::max(0, sim.latency_ms));
        const auto jitter = static_cast<std::uint32_t>(std::max(0, sim.jitter_ms));
        return closed ? 0u : one_way * 2u + jitter;
    }
};

class Server final : public IServerTransport {
public:
    explicit Server(std::shared_ptr<Link> link) : link_(std::move(link)) {}
    ~Server() override { link_->closed = true; }
    void poll(std::vector<NetEvent>& out) override {
        link_->server.poll(out, link_->now(), link_->closed);
    }
    void send(std::uint32_t peer, std::span<const std::uint8_t> data, NetChannel channel,
              bool reliable) override {
        if (peer == kPeer)
            link_->send(link_->server, link_->client, data, channel, reliable);
    }
    void broadcast(std::span<const std::uint8_t> data, NetChannel channel, bool reliable) override {
        send(kPeer, data, channel, reliable);
    }
    void disconnect(std::uint32_t peer) override {
        if (peer == kPeer)
            link_->closed = true;
    }
    std::uint32_t rtt_ms(std::uint32_t peer) const override {
        return peer == kPeer ? link_->rtt_ms() : 0;
    }
    std::size_t peer_count() const override { return link_->closed ? 0u : 1u; }
    const NetStats& stats() const override { return link_->server.stats; }

private:
    std::shared_ptr<Link> link_;
};

class Client final : public IClientTransport {
public:
    explicit Client(std::shared_ptr<Link> link) : link_(std::move(link)) {}
    ~Client() override { disconnect(); }
    void poll(std::vector<NetEvent>& out) override {
        link_->client.poll(out, link_->now(), link_->closed);
    }
    void send(std::span<const std::uint8_t> data, NetChannel channel, bool reliable) override {
        link_->send(link_->client, link_->server, data, channel, reliable);
    }
    void disconnect() override { link_->closed = true; }
    std::uint32_t rtt_ms() const override { return link_->rtt_ms(); }
    const NetStats& stats() const override { return link_->client.stats; }
    void set_simulation(const NetSimConfig& config) override { link_->sim = config; }

private:
    std::shared_ptr<Link> link_;
};

}  // namespace

LoopbackPair make_loopback(LoopbackClock now) {
    auto link = std::make_shared<Link>(std::move(now));
    return {std::make_unique<Server>(link), std::make_unique<Client>(link)};
}

}  // namespace eng
