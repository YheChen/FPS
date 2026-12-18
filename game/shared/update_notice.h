#pragma once

#include <string_view>

namespace game {

// Both ends recognize these exact system chat lines during a rolling update.
inline constexpr std::string_view kUpdateNotice =
    "Server updating after this match. Quick Play will reconnect automatically.";
inline constexpr std::string_view kPrivateUpdateNotice =
    "Server updating after this match. This private room will close.";
inline constexpr std::string_view kUpdateReject = "Server updating. Please try again soon.";

}  // namespace game
