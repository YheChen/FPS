#include "engine/net/websocket_parser.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace eng {
namespace {
bool matches(std::string_view text, std::string_view lowercase) {
    return std::equal(
        text.begin(), text.end(), lowercase.begin(), lowercase.end(),
        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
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
}  // namespace

WebSocketRequest parse_websocket_request(std::span<const std::uint8_t> input) {
    using Kind = WebSocketRequest::Kind;
    if (input.empty())
        return {};
    const std::string_view data{reinterpret_cast<const char*>(input.data()),
                                std::min(input.size(), kWebSocketHandshakeBytes)};
    const auto end = data.find("\r\n\r\n");
    if (end == std::string_view::npos)
        return {data.size() == kWebSocketHandshakeBytes ? Kind::Invalid : Kind::Incomplete};

    WebSocketRequest result;
    result.consumed = end + 4;
    auto request = data.substr(0, result.consumed);
    result.path = get_path(request);
    std::string_view upgrade;
    // Last header wins, including an empty value appended by a proxy.
    while (!request.empty()) {
        const auto eol = request.find("\r\n");
        const auto line = request.substr(0, eol);
        request.remove_prefix(eol + 2);
        const auto colon = line.find(':');
        if (colon == std::string_view::npos)
            continue;
        const auto name = line.substr(0, colon);
        const auto raw = line.substr(colon + 1);
        const auto first = raw.find_first_not_of(" \t");
        const auto value = first == std::string_view::npos
                               ? std::string_view{}
                               : raw.substr(first, raw.find_last_not_of(" \t") - first + 1);
        if (matches(name, "upgrade"))
            upgrade = value;
        else if (matches(name, "sec-websocket-key"))
            result.key = value;
        else if (matches(name, "x-forwarded-for"))
            result.forwarded_for = value;
    }
    if (!matches(upgrade, "websocket"))
        result.kind = Kind::Http;
    else if (result.path.empty() || result.key.empty())
        result.kind = Kind::Invalid;
    else
        result.kind = Kind::Upgrade;
    return result;
}

WebSocketFrame parse_websocket_frame(std::span<const std::uint8_t> input,
                                     std::vector<std::uint8_t>& fragments) {
    using Kind = WebSocketFrame::Kind;
    if (input.size() < 2)
        return {};
    const bool final = (input[0] & 0x80) != 0;
    const auto opcode = input[0] & 0x0f;
    std::uint64_t length = input[1] & 0x7fu;
    std::size_t header = 2;
    if (length == 126 || length == 127) {
        header = length == 126 ? 4 : 10;
        if (input.size() < header)
            return {};
        length = 0;
        for (std::size_t i = 2; i < header; ++i)
            length = (length << 8) | input[i];
    }
    if (!(input[1] & 0x80))
        return {Kind::Unmasked};
    // Bound the 64-bit declaration before narrowing, adding offsets or
    // allocating anything, including on platforms with 32-bit size_t.
    if (length > kWebSocketFrameBytes)
        return {Kind::FrameTooLarge, 0, length};
    const auto count = static_cast<std::size_t>(length);
    const auto start = header + 4;
    const auto consumed = start + count;
    if (input.size() < consumed)
        return {};

    if (opcode == 8)
        return {Kind::Close, consumed, length};
    if (opcode == 10)
        return {Kind::Pong, consumed, length};
    const bool ping = opcode == 9;
    if (!ping && fragments.size() > kWebSocketMessageBytes - count)
        return {Kind::MessageTooLarge};

    WebSocketFrame frame{Kind::Fragment, consumed, length};
    // A new text or binary opcode starts a new message. Keep the host's
    // existing treatment of other data opcodes as continuation frames.
    if (opcode == 1 || opcode == 2)
        fragments.clear();
    auto& output = ping ? frame.payload : fragments;
    const auto offset = output.size();
    output.resize(offset + count);
    for (std::size_t i = 0; i < count; ++i)
        output[offset + i] = static_cast<std::uint8_t>(input[start + i] ^ input[header + (i % 4)]);
    if (ping) {
        frame.kind = Kind::Ping;
    } else if (final) {
        frame.kind = Kind::Message;
        frame.payload = std::exchange(fragments, {});
    }
    return frame;
}
}  // namespace eng
