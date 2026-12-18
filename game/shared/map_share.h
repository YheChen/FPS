#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "game/shared/box_map.h"

namespace game {

// Worst case: six header bytes and one control byte per 128 literals.
inline constexpr std::size_t kMaxMapCodeBytes =
    ((6 + kBoxMapBytes + kBoxMapBytes / 128 + 2) / 3) * 4;

// These functions handle bytes only. Run read_box_map on the unpacked file
// before replacing a draft, then validate_box_map before playing.
std::optional<std::string> encode_map_code(std::string_view json);
std::optional<std::string> decode_map_code(std::string_view code);

}  // namespace game
