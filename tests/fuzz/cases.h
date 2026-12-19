#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
namespace fps_test {
inline constexpr std::array<std::string_view, 10> kFamilies{
    "messages", "websocket", "voice",   "maps", "replay",
    "settings", "stats",     "listing", "gltf", "records"};
bool exercise(std::string_view family, std::span<const std::uint8_t> input);
}  // namespace fps_test
