#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

#include "game/shared/protocol.h"
#include "game/shared/update_notice.h"

namespace game {

// A player copying a notice into chat must not change another client's retry policy.
inline bool is_update_notice(const ChatMessageMsg& chat) {
    return chat.sender == kNoPlayer &&
           (chat.text == kUpdateNotice || chat.text == kPrivateUpdateNotice ||
            chat.text == kUpdateReject);
}

enum class UpdateAction { None, Retry, PrivateClosed, TimedOut };

// At least 13 minutes of backoff covers a full ten-minute drain plus the restart.
inline constexpr int kMaxUpdateRetries = 60;

// Called only on failure. A missing rejection covers a lost connection or a
// server that has not started listening yet. A plain ServerFull is still final.
inline UpdateAction update_action(const ClientHello& hello, bool updating,
                                  std::optional<RejectReason> rejection, int attempts) {
    if (rejection && *rejection != RejectReason::VersionMismatch &&
        !(updating && *rejection == RejectReason::ServerFull))
        return UpdateAction::None;
    if (updating && (hello.create_private || !hello.room.empty()))
        return UpdateAction::PrivateClosed;
    if (!updating && !rejection && attempts == 0)
        return UpdateAction::None;
    return attempts < kMaxUpdateRetries ? UpdateAction::Retry : UpdateAction::TimedOut;
}

struct Reconnect {
    std::string host;
    std::uint16_t port = 0;
    ClientHello hello;
    int attempts = 0;
    float seconds_until = 0.0f;

    bool waiting() const { return attempts > 0; }
    void stop_waiting() {
        attempts = 0;
        seconds_until = 0.0f;
    }

    // True when the update footer or a final update message explains the failure.
    bool handle_failure(std::string& error, bool updating = false,
                        std::optional<RejectReason> rejection = std::nullopt) {
        const auto action = update_action(hello, updating, rejection, attempts);
        if (action == UpdateAction::Retry) {
            // A public spectator stays a spectator but the old room id will be stale.
            if (updating)
                hello.watch_room = 0;
            error.clear();
            ++attempts;
            seconds_until = std::min(15.0f, 1.5f * static_cast<float>(attempts));
            return true;
        }
        stop_waiting();
        if (action == UpdateAction::None)
            return false;
        error = action == UpdateAction::PrivateClosed
                    ? "Server updating. Private rooms close on restart."
                    : "Server update timed out. Try connecting again later.";
        return true;
    }
};

}  // namespace game
