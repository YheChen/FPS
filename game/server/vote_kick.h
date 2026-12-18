#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace game {

struct VoteKickResult {
    std::string message;
    bool broadcast = false;  // Otherwise reply to the sender alone.
    std::optional<std::uint32_t> kick = std::nullopt;
};

// Owned by one room. Use connection IDs throughout: a new occupant of a
// player slot must never inherit either a ballot or a pending kick.
class VoteKick {
public:
    // Called with sanitized chat and the room's displayed human names.
    // A missing result means this is ordinary chat.
    std::optional<VoteKickResult> command(std::uint32_t peer, std::string_view text,
                                          const std::map<std::uint32_t, std::string>& humans,
                                          std::optional<std::uint32_t> owner, std::uint32_t now);

    // Return true if the room should announce the vote timed out / was cancelled.
    bool expire(std::uint32_t now);
    bool disconnect(std::uint32_t peer, std::size_t remaining_humans);

private:
    struct Ballot {
        std::uint32_t initiator;
        std::uint32_t target;
        std::uint32_t started;
        std::map<std::uint32_t, bool> votes;
    };
    std::optional<Ballot> active_;
    std::map<std::uint32_t, std::uint32_t> last_start_;
};

}  // namespace game
