#include "game/client/update_retry.h"

#include <initializer_list>
#include <optional>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/protocol.h"
#include "game/shared/update_notice.h"

namespace {

using game::RejectReason;
using game::update_action;
using game::UpdateAction;

TEST_CASE("only exact server notices announce an update", "[client][update]") {
    for (const auto message :
         {game::kUpdateNotice, game::kPrivateUpdateNotice, game::kUpdateReject}) {
        const std::string text{message};
        CHECK(game::is_update_notice({game::kNoPlayer, text}));
        CHECK_FALSE(game::is_update_notice({1, text}));
        CHECK_FALSE(game::is_update_notice({game::kNoPlayer, "Viewer: " + text}));
    }
    CHECK_FALSE(game::is_update_notice({game::kNoPlayer, "Server updating tomorrow."}));
}

TEST_CASE("a drain retries Quick Play but ordinary disconnects and full rooms do not",
          "[client][update]") {
    const game::ClientHello hello{"Player"};
    CHECK(update_action(hello, true, std::nullopt, 0) == UpdateAction::Retry);
    CHECK(update_action(hello, true, RejectReason::ServerFull, 0) == UpdateAction::Retry);
    CHECK(update_action(hello, false, std::nullopt, 0) == UpdateAction::None);
    CHECK(update_action(hello, false, RejectReason::ServerFull, 0) == UpdateAction::None);
    CHECK(update_action(hello, false, RejectReason::VersionMismatch, 0) == UpdateAction::Retry);
    CHECK(update_action(hello, false, std::nullopt, 1) == UpdateAction::Retry);
    CHECK(update_action(hello, false, RejectReason::ServerFull, 1) == UpdateAction::None);
    CHECK(update_action(hello, true, RejectReason::Banned, 1) == UpdateAction::None);
}

TEST_CASE("updates explain private room loss and keep public viewers in spectator mode",
          "[client][update]") {
    game::Reconnect connection;
    std::string error;
    connection.hello = {"Host", "", true};
    REQUIRE(connection.handle_failure(error, true));
    CHECK_FALSE(connection.waiting());
    CHECK(error.find("Private") != std::string::npos);
    connection.hello = {"Guest", "ABCDEF"};
    CHECK(update_action(connection.hello, true, RejectReason::ServerFull, 1) ==
          UpdateAction::PrivateClosed);
    connection.hello.spectator = true;
    CHECK(update_action(connection.hello, true, std::nullopt, 0) == UpdateAction::PrivateClosed);
    connection.hello.room.clear();
    connection.hello.watch_room = 42;
    REQUIRE(connection.handle_failure(error, true));
    CHECK(error.empty());
    CHECK(connection.waiting());
    CHECK(connection.hello.spectator);
    CHECK(connection.hello.watch_room == 0);
}

TEST_CASE("automatic retries back off through a drain then stop on timeout or cancellation",
          "[client][update]") {
    game::Reconnect connection;
    std::string error;
    REQUIRE(connection.handle_failure(error, true));
    CHECK(connection.seconds_until == 1.5f);
    float total = connection.seconds_until;
    for (int attempt = 2; attempt <= game::kMaxUpdateRetries; ++attempt) {
        // A server mid-restart can refuse the socket before receiving the hello.
        REQUIRE(connection.handle_failure(error));
        CHECK(connection.attempts == attempt);
        CHECK(connection.seconds_until <= 15.0f);
        total += connection.seconds_until;
    }
    CHECK(connection.seconds_until == 15.0f);
    CHECK(total > 600.0f);
    REQUIRE(connection.handle_failure(error, true, RejectReason::ServerFull));
    CHECK_FALSE(connection.waiting());
    CHECK_FALSE(error.empty());
    REQUIRE(connection.handle_failure(error, false, RejectReason::VersionMismatch));
    CHECK(error.empty());
    CHECK(connection.attempts == 1);
    connection.stop_waiting();
    CHECK_FALSE(connection.handle_failure(error));
    CHECK_FALSE(connection.waiting());
    CHECK(connection.seconds_until == 0.0f);
}

}  // namespace
