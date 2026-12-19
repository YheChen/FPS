#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace game {

enum class DesktopTransport { Enet, WebSocket, SecureWebSocket };

struct DesktopEndpoint {
    DesktopTransport transport;
    std::string host;  // Full URL for WebSocket, hostname only for ENet.
    std::uint16_t port;
};

std::optional<std::uint16_t> server_port(std::string_view text);
std::optional<DesktopEndpoint> desktop_endpoint(std::string_view address,
                                                std::uint16_t port = 7777);
std::string desktop_lobby_address(std::string_view saved);

}  // namespace game
