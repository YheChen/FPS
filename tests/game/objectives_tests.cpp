#include "game/shared/objectives.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("both flags away blocks scoring until a friendly touch", "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, "arena01.glb");
    game::Contestants players{};
    const auto& bases = game.layout.bases;
    players[0] = {game::Team::A, bases[1], true};
    players[1] = {game::Team::B, bases[0], true};
    REQUIRE(game.advance(players).size() == 2);
    players[0].position = bases[0];
    REQUIRE(game.advance(players).empty());
    CHECK(game.scores[0] == 0);
    players[1].position = {0, 0, 0};
    players[1].alive = false;
    const auto drop = game.advance(players);
    REQUIRE(drop.size() == 1);
    CHECK(drop.front().kind == game::ObjectiveKind::Dropped);
    players[2] = {game::Team::A, players[1].position, true};
    const auto events = game.advance(players);
    REQUIRE(events.size() == 2);
    CHECK(events[0].kind == game::ObjectiveKind::Returned);
    CHECK(events[1].kind == game::ObjectiveKind::Captured);
    CHECK(game.scores[0] == 1);
    CHECK(game.state.flags[1].position == bases[1]);
}

TEST_CASE("a dropped flag can be stolen again and returns after exactly twenty seconds",
          "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, "arena02.glb");
    game::Contestants players{};
    players[1] = {game::Team::A, game.layout.bases[1], true};
    game.advance(players);
    players[1].position = {0, 0, 0};
    players[1].alive = false;
    game.advance(players);
    players[2] = {game::Team::A, players[1].position, true};
    game.advance(players);
    REQUIRE(game.state.flags[1].carrier == 2);
    players[2].alive = false;
    game.advance(players);
    for (int i = 0; i < 1199; ++i)
        game.advance(players);
    REQUIRE(game.state.flags[1].return_ticks == 1);
    const auto events = game.advance(players);
    REQUIRE(events.size() == 1);
    CHECK(events.front().player == game::kNoPlayer);
    CHECK(events.front().kind == game::ObjectiveKind::Returned);
    CHECK(game.state.flags[1].position == game.layout.bases[1]);
}

TEST_CASE("third capture ends CTF", "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Ctf, "arena02.glb");
    game::Contestants players{};
    for (int i = 0; i < 3; ++i) {
        REQUIRE_FALSE(game.won());
        players[0] = {game::Team::B, game.layout.bases[0], true};
        game.advance(players);
        players[0].position = game.layout.bases[1];
        game.advance(players);
    }
    CHECK(game.won());
    CHECK(game.scores[1] == 3);
}

TEST_CASE("Domination counts attackers, freezes contested progress and pays per second held",
          "[objectives]") {
    game::Objectives game;
    game.reset(game::MatchMode::Domination, "arena01.glb");
    game::Contestants players{};
    const auto& point = game.state.points[0];
    players[0] = {game::Team::A, point.position, true};
    for (int i = 0; i < 60; ++i)
        game.advance(players);
    REQUIRE(point.progress == 60);
    players[1] = {game::Team::B, point.position, true};
    game.advance(players);
    REQUIRE(point.contested);
    REQUIRE(point.progress == 60);
    players[1].team = game::Team::A;
    for (int i = 0; i < 59; ++i)
        game.advance(players);
    REQUIRE(point.progress == 178);
    const auto events = game.advance(players);
    REQUIRE(events.size() == 1);
    CHECK(events.front().kind == game::ObjectiveKind::PointCaptured);
    REQUIRE(point.owner == 0);
    for (int i = 0; i < 59; ++i)
        game.advance(players);
    REQUIRE(game.scores[0] == 0);
    game.advance(players);
    CHECK(game.scores[0] == 1);
}
