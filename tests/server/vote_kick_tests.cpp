#include "game/server/vote_kick.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace {

struct RoomVote {
    game::VoteKick vote;
    std::map<std::uint32_t, std::string> humans{{10, "Red"}, {20, "Blue"}, {30, "Dark Green"}};
    std::optional<std::uint32_t> owner;
    std::uint32_t now = 0;

    game::VoteKickResult send(std::uint32_t peer, std::string_view text) {
        const auto result = vote.command(peer, text, humans, owner, now);
        REQUIRE(result);
        CHECK_FALSE(result->message.empty());
        CHECK(result->message.size() <= game::kMaxChatLength);
        CHECK(game::sanitize_chat(result->message) == result->message);
        return *result;
    }

    bool leave(std::uint32_t peer) {
        humans.erase(peer);
        return vote.disconnect(peer, humans.size());
    }
};

}  // namespace

TEST_CASE("Kick votes require three humans and an unambiguous target in this room",
          "[server][vote_kick]") {
    RoomVote h;
    for (const auto text : {"hello", "vote /yes", "/votekicked", "/yesterday"})
        CHECK_FALSE(h.vote.command(10, text, h.humans, h.owner, h.now));
    for (const auto text : {"/votekick", "/votekick Red", "/votekick bot1", "/votekick Green"})
        CHECK_FALSE(h.send(10, text).broadcast);
    CHECK_FALSE(h.send(999, "/votekick Blue").broadcast);
    h.humans[40] = "blue";
    CHECK_FALSE(h.send(10, "/votekick Blue").broadcast);
    h.leave(40);
    h.leave(20);
    CHECK_FALSE(h.send(10, "/votekick Dark Green").broadcast);
    h.humans[20] = "Blue";
    const auto started = h.send(10, "/votekick   dark green");
    CHECK(started.broadcast);
    CHECK(started.message.contains("Dark Green"));
    CHECK_FALSE(started.kick);
    CHECK(h.send(20, "/yes").kick == 30);
}

TEST_CASE("Kick votes count the caller once and require more than half the other humans",
          "[server][vote_kick]") {
    RoomVote h;
    h.humans.emplace(40, "Orange");
    h.humans.emplace(50, "Grey");
    REQUIRE(h.send(10, "/votekick Blue").broadcast);
    CHECK_FALSE(h.send(30, "/votekick Grey").broadcast);
    CHECK_FALSE(h.send(20, "/yes").broadcast);  // target
    CHECK_FALSE(h.send(10, "/yes").broadcast);  // caller
    CHECK_FALSE(h.send(99, "/yes").broadcast);  // not a human in this room
    CHECK_FALSE(h.send(30, "/yes now").broadcast);
    CHECK_FALSE(h.send(30, "/yes").kick);  // 2/4 is a tie
    CHECK_FALSE(h.send(30, "/yes").broadcast);
    CHECK_FALSE(h.send(40, "/no").kick);
    CHECK_FALSE(h.send(40, "/yes").broadcast);
    const auto passed = h.send(50, "/yes");
    CHECK(passed.broadcast);
    CHECK(passed.kick == 20);
    CHECK_FALSE(h.send(50, "/yes").broadcast);
}

TEST_CASE("A failed kick vote only cools down its caller for five minutes", "[server][vote_kick]") {
    RoomVote h;
    const auto cooldown = static_cast<std::uint32_t>(5 * 60 * game::kTickRate);
    REQUIRE(h.send(10, "/votekick Blue").broadcast);
    const auto failed = h.send(30, "/no");
    CHECK(failed.broadcast);
    CHECK_FALSE(failed.kick);
    CHECK_FALSE(h.send(10, "/votekick Blue").broadcast);
    REQUIRE(h.send(30, "/votekick Blue").broadcast);
    CHECK_FALSE(h.send(10, "/no").kick);
    h.now = cooldown - 1;
    CHECK_FALSE(h.send(10, "/votekick Dark Green").broadcast);
    h.now = cooldown;
    CHECK(h.send(10, "/votekick Dark Green").broadcast);
}

TEST_CASE("Kick votes close after 30 seconds even at tick wraparound", "[server][vote_kick]") {
    RoomVote h;
    h.now = std::numeric_limits<std::uint32_t>::max() - 50;
    REQUIRE(h.send(10, "/votekick Blue").broadcast);
    h.now += static_cast<std::uint32_t>(30 * game::kTickRate) - 1;
    CHECK_FALSE(h.vote.expire(h.now));
    SECTION("The final eligible tick counts") {
        CHECK(h.send(30, "/yes").kick == 20);
    }
    SECTION("The timer announces expiration once") {
        ++h.now;
        CHECK(h.vote.expire(h.now));
        CHECK_FALSE(h.vote.expire(h.now));
        CHECK_FALSE(h.send(30, "/yes").kick);
    }
    SECTION("A command cannot beat the timer on the deadline tick") {
        ++h.now;
        CHECK_FALSE(h.send(30, "/yes").kick);
    }
}

TEST_CASE("A replacement player inherits neither a kick nor a ballot", "[server][vote_kick]") {
    RoomVote h;
    h.humans.emplace(40, "Orange");
    h.humans.emplace(50, "Grey");
    REQUIRE(h.send(10, "/votekick Blue").broadcast);
    SECTION("Target leaves") {
        CHECK(h.leave(20));
        h.humans.emplace(60, "Blue");
        CHECK_FALSE(h.send(30, "/yes").broadcast);
        CHECK_FALSE(h.send(40, "/yes").kick);
    }
    SECTION("Voter leaves and a new peer takes their place") {
        CHECK_FALSE(h.send(30, "/yes").kick);
        CHECK_FALSE(h.leave(30));
        h.humans.emplace(60, "Dark Green");
        CHECK_FALSE(h.send(40, "/yes").kick);
        CHECK(h.send(60, "/yes").kick == 20);
    }
    SECTION("The caller leaves") {
        CHECK(h.leave(10));
        h.humans.emplace(10, "New");
        CHECK(h.send(10, "/votekick Blue").broadcast);
    }
    SECTION("Below three humans") {
        CHECK_FALSE(h.leave(30));
        CHECK_FALSE(h.leave(40));
        CHECK(h.leave(50));
        CHECK_FALSE(h.send(20, "/yes").broadcast);
    }
}

TEST_CASE("Only a private room's creator can kick without a vote", "[server][vote_kick]") {
    RoomVote h;
    h.owner = 20;
    h.leave(30);
    CHECK_FALSE(h.send(10, "/votekick Blue").kick);
    CHECK_FALSE(h.send(20, "/votekick Blue").kick);
    CHECK(h.send(20, "/votekick Red").kick == 10);
    h.humans.emplace(30, "Dark Green");
    REQUIRE(h.send(10, "/votekick Blue").broadcast);
    CHECK(h.send(20, "/votekick Red").kick == 10);
    CHECK_FALSE(h.send(30, "/yes").kick);
}
