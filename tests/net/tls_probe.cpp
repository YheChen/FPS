// Test-only WSS probe. The loopback fixture echoes the real game hello,
// and a dedicated server behind a TLS proxy answers it with a welcome.
#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "engine/net/byte_buffer.h"
#include "engine/net/client_transport.h"
#include "engine/net/native_websocket.h"
#include "engine/net/transport.h"
#include "game/shared/protocol.h"

namespace {
using namespace std::chrono_literals;
using Event = eng::NetEvent;
enum class Mode { Server, Echo, Reject, Guest };

int usage() {
    std::cerr
        << "Usage: tls_probe wss://host[:port]/path [--ca file.pem] [--echo|--reject|--guest]\n";
    return 2;
}

int run(const std::string& url, const char* ca, Mode mode) {
    auto client = ca ? eng::make_native_websocket(url, ca) : eng::make_client_transport(url, 0);
    if (!client) {
        std::cerr << "Could not create native WebSocket client\n";
        return 1;
    }

    game::ClientHello hello{"TLS probe"};
    hello.spectator = true;
    // Fixed, non-secret test bytes. A local capture can look for the 16 raw
    // bytes FPS-TLS-TEST-123, which the protocol encodes from hexadecimal.
    if (mode != Mode::Guest)
        hello.secret = "4650532d544c532d544553542d313233";
    eng::ByteWriter writer;
    game::write(writer, hello);

    bool connected = false;
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    while (std::chrono::steady_clock::now() < deadline) {
        std::vector<Event> events;
        client->poll(events);
        for (const auto& event : events) {
            if (event.type == Event::Type::Disconnected) {
                if (mode == Mode::Reject && !connected) {
                    std::cout << "Connection rejected before upgrade\n";
                    return 0;
                }
                std::cerr << "Unexpected disconnect\n";
                return 1;
            }
            if (event.type == Event::Type::Connected) {
                if (mode == Mode::Reject || connected) {
                    std::cerr << "Unexpected connection\n";
                    return 1;
                }
                connected = true;
                client->send(writer.data(), eng::NetChannel::Reliable, true);
                continue;
            }
            if (!connected || event.channel != eng::NetChannel::Reliable)
                return 1;
            if (mode == Mode::Echo) {
                if (!std::ranges::equal(event.data, writer.data())) {
                    std::cerr << "Binary echo mismatch\n";
                    return 1;
                }
                std::cout << "Verified TLS and binary WebSocket echo\n";
                client->disconnect();
                return 0;
            }
            eng::ByteReader reader{event.data};
            const auto type = game::read_message_type(reader);
            if (type == game::MessageType::ServerWelcome) {
                const auto welcome = game::read_server_welcome(reader);
                if (!welcome || welcome->player_id != game::kNoPlayer)
                    return 1;
                std::cout << "Verified TLS and received spectator ServerWelcome\n";
                client->disconnect();
                return 0;
            }
            if (type == game::MessageType::ServerReject) {
                const auto reject = game::read_server_reject(reader);
                // A deployment may lag this branch. Only an explicitly
                // requested guest probe accepts that as reachability.
                if (mode == Mode::Guest && reject &&
                    reject->reason == game::RejectReason::VersionMismatch) {
                    std::cout << "Verified TLS, live server reports VersionMismatch\n";
                    return 0;
                }
                std::cerr << "Server rejected the game hello\n";
                return 1;
            }
        }
        std::this_thread::sleep_for(2ms);
    }
    std::cerr << "Timed out waiting for WSS response\n";
    return 1;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2 || !std::string_view(argv[1]).starts_with("wss://"))
        return usage();
    const char* ca = nullptr;
    Mode mode = Mode::Server;
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--ca" && !ca && i + 1 < argc) {
            ca = argv[++i];
            if (!*ca)
                return usage();
        } else if (mode == Mode::Server && arg == "--echo") {
            mode = Mode::Echo;
        } else if (mode == Mode::Server && arg == "--reject") {
            mode = Mode::Reject;
        } else if (mode == Mode::Server && arg == "--guest") {
            mode = Mode::Guest;
        } else {
            return usage();
        }
    }
    return run(argv[1], ca, mode);
}
