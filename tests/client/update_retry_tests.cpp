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

TEST_CASE("a drain retries Quick Play but an offline first connection and full rooms do not",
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

TEST_CASE("A dropped owner rejoins the same code and keeps the profile for the reserved seat",
          "[client][reconnect]") {
    game::Reconnect c;
    c.hello = {"owner", "ABCD", true, std::string(32, 'e')};
    const auto before = c.hello.secret;
    std::string error;
    REQUIRE(c.handle_failure(error, false, std::nullopt, true));
    REQUIRE(c.kind == game::RetryKind::Temporary);
    CHECK_FALSE(c.hello.create_private);
    CHECK(c.hello.room == "ABCD");
    CHECK(c.hello.secret == before);
    CHECK(c.remaining < 60.0);
    c.advance(1.5, false);
    CHECK(c.seconds_until == 0.0f);
    c.begin_attempt();
    c.advance(12, true);
    CHECK(c.handshake <= 0.0);
    REQUIRE(c.handle_failure(error, false, RejectReason::ProfileInUse));
    CHECK(c.attempts == 2);
    CHECK(c.remaining == 41.5);
    c.advance(42, true);
    REQUIRE(c.expired());
    c.timeout(error);
    CHECK_FALSE(c.waiting());
    CHECK(error.contains("timed out"));
    CHECK(c.hello.secret == before);
}

TEST_CASE("Only a live disconnect starts a short retry, with cancellation at any step",
          "[client][reconnect]") {
    game::Reconnect c;
    std::string error;
    CHECK_FALSE(c.handle_failure(error));
    CHECK_FALSE(c.handle_failure(error, false, RejectReason::ProfileInUse));
    CHECK(game::offline_message(false).contains("offline"));
    CHECK(game::offline_message(true).contains("certificate"));
    CHECK(game::capacity_message("", false).contains("full"));
    CHECK(game::capacity_message("ABCD", false).contains("ABCD"));
    CHECK(game::capacity_message("", true).contains("spectator"));
    REQUIRE(c.handle_failure(error, false, std::nullopt, true));
    c.advance(0.5, false);
    CHECK(c.seconds_until == 1.0f);
    c.stop_waiting();
    c.advance(65, false);
    CHECK_FALSE(c.waiting());
    CHECK_FALSE(c.expired());
    REQUIRE(c.handle_failure(error, false, std::nullopt, true));
    CHECK_FALSE(c.handle_failure(error, false, RejectReason::ServerFull));
    CHECK_FALSE(c.waiting());
    c.hello.create_private = true;
    REQUIRE(c.handle_failure(error, false, std::nullopt, true));
    CHECK_FALSE(c.waiting());
    CHECK(error.contains("room code"));
}

TEST_CASE("An upgrade can replace a brief outage without losing the original identity",
          "[client][reconnect]") {
    game::Reconnect c;
    c.hello = {"Player", "", false, std::string(32, 'a')};
    std::string error;
    REQUIRE(c.handle_failure(error, false, std::nullopt, true));
    REQUIRE(c.handle_failure(error, false, RejectReason::VersionMismatch));
    CHECK(c.kind == game::RetryKind::Incompatible);
    c.advance(90, false);
    CHECK_FALSE(c.expired());
    REQUIRE(c.handle_failure(error));
    CHECK(c.kind == game::RetryKind::Incompatible);
    CHECK(c.hello.secret == std::string(32, 'a'));
    REQUIRE(c.handle_failure(error, true, RejectReason::ServerFull));
    CHECK(c.kind == game::RetryKind::Updating);
    CHECK_FALSE(c.handle_failure(error, false, RejectReason::Banned));
    CHECK_FALSE(c.waiting());
}

}  // namespace
