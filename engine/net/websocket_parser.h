#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace eng {

inline constexpr std::size_t kWebSocketHandshakeBytes = 16u * 1024u;
inline constexpr std::size_t kWebSocketFrameBytes = 64u * 1024u;
inline constexpr std::size_t kWebSocketMessageBytes = 256u * 1024u;

struct WebSocketRequest {
    enum class Kind { Incomplete, Http, Upgrade, Invalid };
    Kind kind = Kind::Incomplete;
    std::size_t consumed = 0;
    // Views borrow the caller's buffer until the header is consumed.
    std::string_view path{}, forwarded_for{}, key{};
};

WebSocketRequest parse_websocket_request(std::span<const std::uint8_t> input);

struct WebSocketFrame {
    enum class Kind {
        Incomplete,
        Fragment,
        Message,
        Ping,
        Pong,
        Close,
        Unmasked,
        FrameTooLarge,
        MessageTooLarge
    };
    Kind kind = Kind::Incomplete;
    std::size_t consumed = 0;
    std::uint64_t length = 0;
    std::vector<std::uint8_t> payload{};  // Complete message or ping bytes
};

// Parse one client frame. Keep fragments across calls, including across
// pings. A partial frame consumes nothing and leaves reassembly untouched.
WebSocketFrame parse_websocket_frame(std::span<const std::uint8_t> input,
                                     std::vector<std::uint8_t>& fragments);

// Corpus entries can be a complete upgrade followed by binary frames, or
// just the bytes of a frame stream. No networking, timers or logging.
inline void exercise_websocket_parser(std::span<const std::uint8_t> input) {
    const auto request = parse_websocket_request(input);
    if (request.kind == WebSocketRequest::Kind::Upgrade)
        input = input.subspan(request.consumed);
    std::vector<std::uint8_t> fragments;
    while (!input.empty()) {
        const auto frame = parse_websocket_frame(input, fragments);
        if (!frame.consumed || frame.kind == WebSocketFrame::Kind::Close)
            break;
        input = input.subspan(frame.consumed);
    }
}

}  // namespace eng
