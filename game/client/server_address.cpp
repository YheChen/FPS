#include "game/client/server_address.h"

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "game/client/settings.h"

namespace game {

std::optional<std::uint16_t> server_port(std::string_view text) {
    if (text.empty())
        return {};
    std::uint16_t port = 0;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, port);
    if (result.ec != std::errc{} || result.ptr != end || port == 0)
        return {};
    return port;
}

std::optional<DesktopEndpoint> desktop_endpoint(std::string_view address, std::uint16_t port) {
    if (address.empty() || address.size() >= kAddressCapacity)
        return {};
    for (const auto ch : address)
        if (ch <= ' ' || ch == 127 || ch == '#' || ch == '\\')
            return {};

    // WebSocket URLs carry their own authority, possibly [IPv6]:port.
    // Never split on a colon inside the URL or retry it as a UDP hostname.
    // The transport's URL parser handles full syntax and port validation.
    const bool tls = address.starts_with("wss://");
    if (tls || address.starts_with("ws://")) {
        const auto rest = address.substr(tls ? 6 : 5);
        const auto authority = rest.substr(0, rest.find_first_of("/?"));
        if (authority.empty() || authority.front() == ':' || authority.contains('@'))
            return {};
        return DesktopEndpoint{
            tls ? DesktopTransport::SecureWebSocket : DesktopTransport::WebSocket,
            std::string(address), port};
    }

    // ENet here is IPv4-only. Reject unknown schemes and IPv6 literals
    // instead of cutting off a colon-delimited suffix and guessing.
    if (address.find_first_of("/?@[]") != std::string_view::npos || address.starts_with("wss:") ||
        address.starts_with("ws:"))
        return {};
    const auto colon = address.find(':');
    if (colon != std::string_view::npos) {
        const auto parsed = server_port(address.substr(colon + 1));
        if (!parsed || colon == 0)
            return {};
        port = *parsed;
        address = address.substr(0, colon);
    }
    if (!port)
        return {};
    return DesktopEndpoint{DesktopTransport::Enet, std::string(address), port};
}

std::string desktop_lobby_address(std::string_view saved) {
    // The original settings file wrote loopback even on a fresh install.
    // Preserve explicit custom servers, including a loopback host with a port.
    if (!saved.empty() && saved != "127.0.0.1")
        return std::string(saved);
#if defined(FPS_WEB_SERVER_URL)
    constexpr std::string_view configured = FPS_WEB_SERVER_URL;
    if (configured.starts_with("wss://"))
        return configured.size() < kAddressCapacity ? std::string(configured) : std::string{};
#endif
    return "wss://fps-server.yanzhenchen.ca";
}

}  // namespace game
