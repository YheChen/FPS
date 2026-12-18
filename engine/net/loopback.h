#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include "engine/net/client_transport.h"
#include "engine/net/transport.h"

namespace eng {

struct LoopbackPair {
    std::unique_ptr<IServerTransport> server;
    std::unique_ptr<IClientTransport> client;
};

// Single-threaded, one peer. Each end reports Connected on its first poll.
// The client configures both directions via set_simulation. The injectable
// clock is for packet delivery only, so tests can advance time without sleep.
using LoopbackClock = std::function<std::chrono::steady_clock::time_point()>;
LoopbackPair make_loopback(LoopbackClock now = std::chrono::steady_clock::now);

}  // namespace eng
