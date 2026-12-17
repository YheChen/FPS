#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace eng {

// The WebSocket handshake uses the raw digest. Profile keys use its
// lowercase hex representation and always start from a random token.
std::array<std::uint8_t, 20> sha1(std::string_view input);
std::string sha1_hex(std::string_view input);

}  // namespace eng
