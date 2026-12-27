#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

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

enum class RetryKind { None, Temporary, Updating, Incompatible };

// Leave headroom under the server's 60-second profile reservation.
inline constexpr double kTemporaryRetrySeconds = 55;
inline constexpr double kHandshakeTimeout = 12;

inline std::string offline_message(bool secure) {
    if (secure)
        return "Server offline or secure connection failed. Check the address, network and "
               "certificate.";
    return "Server offline or unreachable. Check the address and connection, or play against bots.";
}

inline std::string capacity_message(std::string_view room, bool spectator) {
    std::string target = room.empty() ? "Server" : "Room " + std::string(room);
    return target + (spectator ? " has no spectator slots. Try another match."
                               : " is full. Try another room or play against bots.");
}

struct Reconnect {
    std::string host;
    std::uint16_t port = 0;
    ClientHello hello;
    int attempts = 0;
    float seconds_until = 0.0f;

    RetryKind kind = RetryKind::None;
    double remaining = 0;
    double handshake = 0;

    void begin_attempt() { handshake = kHandshakeTimeout; }

    // Called from the UI with elapsed monotonic time. A suspended tab or
    // stalled handshake still spends the reservation, unlike simulation dt.
    void advance(double elapsed, bool connecting) {
        if (connecting)
            handshake -= elapsed;
        else if (waiting())
            seconds_until = std::max(0.0f, seconds_until - static_cast<float>(elapsed));
        if (kind == RetryKind::Temporary)
            remaining -= elapsed;
    }
    bool expired() const { return kind == RetryKind::Temporary && remaining <= 0; }
    bool waiting() const { return attempts > 0; }
    void stop_waiting() {
        kind = RetryKind::None;
        remaining = 0;
        handshake = 0;
        attempts = 0;
        seconds_until = 0.0f;
    }

    void timeout(std::string& error) {
        stop_waiting();
        error = "Reconnect timed out. Check the network and join again.";
    }

    // Only an established game can start a temporary retry. Never send
    // another create command after losing the private owner's connection.
    bool handle_failure(std::string& error, bool updating = false,
                        std::optional<RejectReason> rejection = std::nullopt,
                        bool dropped = false) {
        const bool temporary = kind == RetryKind::Temporary || (dropped && !waiting());
        if (temporary && !updating &&
            (!rejection || (waiting() && rejection == RejectReason::ProfileInUse))) {
            if (hello.create_private && hello.room.empty()) {
                stop_waiting();
                error = "Lost the room code. Ask for an invite or create a new room.";
                return true;
            }
            if (expired()) {
                timeout(error);
                return true;
            }
            if (!waiting())
                remaining = kTemporaryRetrySeconds;
            hello.create_private = false;
            kind = RetryKind::Temporary;
            seconds_until = std::min(5.0f, 1.5f * static_cast<float>(++attempts));
            error.clear();
            return true;
        }
        if (temporary)
            stop_waiting();
        const auto action = update_action(hello, updating, rejection, attempts);
        if (action == UpdateAction::Retry) {
            // A public spectator stays a spectator but the old room id will be stale.
            if (updating) {
                hello.watch_room = 0;
                kind = RetryKind::Updating;
            }
            if (rejection == RejectReason::VersionMismatch)
                kind = RetryKind::Incompatible;
            error.clear();
            ++attempts;
            seconds_until = std::min(15.0f, 1.5f * static_cast<float>(attempts));
            return true;
        }
        const bool mismatch = kind == RetryKind::Incompatible;
        stop_waiting();
        if (action == UpdateAction::None)
            return false;
        error = action == UpdateAction::PrivateClosed
                    ? "Server updating. Private rooms close on restart. Ask for a new code."
                : mismatch ? "Incompatible version. Install the latest client or reload the game."
                           : "Server update timed out. Try connecting again later.";
        return true;
    }
};

}  // namespace game
