#pragma once

// Included beside the Zombies map helpers in server_game_tests.cpp.
TEST_CASE("Zombies reserves all eight seats across private teammates and humans",
          "[server][zombies][seats]") {
    Harness h(zombie_room());
    REQUIRE(h.join(1, "host") == 0);
    CHECK_FALSE(h.game.add_bot("public"));
    CHECK_FALSE(h.game.set_bot_count(1, h.net));
    h.game.allow_zombie_teammates();
    REQUIRE(h.game.set_bot_count(3, h.net));
    CHECK_FALSE(h.game.set_bot_count(4, h.net));
    CHECK_FALSE(h.game.add_bot("fourth"));
    for (std::uint8_t id = 1; id <= 3; ++id) {
        CHECK(h.game.team_for(id) == game::Team::A);
        CHECK(h.game.economy().points[id] == game::kZombieStartPoints);
    }
    for (std::uint32_t peer = 2; peer <= 5; ++peer)
        REQUIRE(h.join(peer, "ally"));
    CHECK_FALSE(h.join(6, "extra"));
    REQUIRE(h.game.player_count() == game::kMaxZombiePlayers);
    REQUIRE(h.game.set_bot_count(2, h.net));
    REQUIRE(h.join(7, "replacement", code_a) == 3);
    h.net.queue_disconnect(7);
    h.pump();
    CHECK_FALSE(h.game.set_bot_count(3, h.net));  // reconnect reservation
    REQUIRE(h.join(8, "back", code_a) == 3);
    h.tick();
    CHECK_FALSE(h.game.set_bot_count(0, h.net));
    CHECK(h.game.zombies_left() == game::zombie_round_total(1, game::kMaxZombiePlayers));
}

TEST_CASE("a solo rescue fills the existing progress bar once per run",
          "[server][zombies][seats]") {
    Harness h(zombie_room({{0, 1, 0}}));
    REQUIRE(h.join(1, "solo") == 0);
    h.tick(30);
    REQUIRE(h.game.add_zombie({0, 0, -1.3f}));
    REQUIRE(h.drive_until(1, {}, MsgType::PlayerDied, 900) > 0);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    h.net.clear();
    h.tick(game::kReviveTicks / 2);
    const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().survival.down_mask == 1);
    const auto progress = frames.back().survival.revive_ticks[0];
    CHECK(progress > game::kReviveTicks / 2 - game::kSnapshotDivisor);
    CHECK(progress <= game::kReviveTicks / 2);
    h.tick(game::kReviveTicks / 2 - 1);
    CHECK(h.net.count(MsgType::PlayerRespawned) == 0);
    h.tick();
    CHECK(h.net.count(MsgType::PlayerRespawned) == 1);
    h.tick(game::kSnapshotDivisor);
    const auto me = h.observed(1, 0);
    REQUIRE(me);
    // The first snapshot can include up to three ticks of natural regeneration.
    CHECK(me->health >= 50);
    CHECK(me->health <= 51);
    h.net.clear();
    REQUIRE(h.drive_until(1, {}, MsgType::PlayerDied, 900) > 0);
    CHECK(h.game.phase() == game::MatchPhase::Ended);
    CHECK(h.net.count(MsgType::PlayerRespawned) == 0);
}

TEST_CASE("waiting survivors enter together at the next Zombies round with the lowest balance",
          "[server][zombies][seats]") {
    auto map = zombie_room({{0, 1, 0}, {0, 1, 2}});
    // The screen hides the entrance from both spawns. The window itself
    // stays in view, so one player can clear the round with ordinary shots.
    map.markers.windows = {{{0, 0, -30}, {0, 0, 1}, 0}};
    map.markers.zombie_spawns = {{{2, 0, -32}, 0, 0}};
    map.meshes.push_back(test::box({1, 1.5f, -16}, {0.6f, 3, 0.25f}));
    map.markers.wallguns = {{{1.6f, 1.5f, 1}, game::kSmgSlot, 300, 75, {-1, 0, 0}}};
    auto arsenal = test_arsenal();
    arsenal.weapons[game::kRifleSlot].damage = 200.0f;
    Harness h(map, arsenal);
    REQUIRE(h.join(1, "shooter") == 0);
    REQUIRE(h.join(2, "shopper") == 1);
    h.tick(30);
    const auto shooter = h.observed(1, 0);
    REQUIRE(shooter);
    const auto shopper = h.observed(2, 1);
    REQUIRE(shopper);
    REQUIRE(h.join(3, "late", code_a) == 2);
    h.tick(3);
    const auto waiting = h.observed(3, 2);
    REQUIRE(waiting);
    CHECK_FALSE(waiting->flags & game::kFlagAlive);
    CHECK(h.game.economy().points[2] == 0);
    h.net.queue_disconnect(3);
    h.pump();
    for (int tick = 0; tick < 2500 && h.game.zombies_left(); ++tick) {
        game::InputCommand cmd;
        for (const auto& z : h.game.zombies()) {
            if (z && z->state != game::ZombieState::Dying &&
                z->state != game::ZombieState::Rising) {
                cmd = aim_at(shooter->position, z->position, true);
                break;
            }
        }
        h.drive_tick(1, cmd);
        h.net.clear();
    }
    REQUIRE(h.game.zombies_left() == 0);
    REQUIRE(h.game.zombie_round() == 1);
    REQUIRE(h.join(4, "returning", code_a) == 2);
    REQUIRE(h.join(5, "break join") == 3);
    auto buy = aim_at(shopper->position, {1.6f, 0, 1}, false, 1.5f);
    game::set_button(buy, game::Button::Use, true);
    h.drive_tick(2, buy);
    REQUIRE(h.game.economy().points[1] == 200);
    CHECK(h.game.economy().points[0] > game::kZombieStartPoints);
    h.tick(game::kZombieBreakTicks - 2);
    REQUIRE(h.game.zombie_round() == 1);
    for (std::uint8_t id = 2; id <= 3; ++id) {
        const auto watch = h.observed(1, id);
        REQUIRE(watch);
        CHECK_FALSE(watch->flags & game::kFlagAlive);
        CHECK(h.game.economy().points[id] == 0);
    }
    h.tick(1 + game::kSnapshotDivisor);
    REQUIRE(h.game.zombie_round() == 2);
    CHECK(h.game.zombies_left() == game::zombie_round_total(2, 4));
    for (std::uint8_t id = 2; id <= 3; ++id) {
        const auto joined = h.observed(1, id);
        REQUIRE(joined);
        CHECK(joined->flags & game::kFlagAlive);
        CHECK(h.game.economy().points[id] == 200);
    }
}

TEST_CASE("a recorded Zombies team restores starting bots and replays later additions",
          "[server][zombies][seats][replay]") {
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    const game::MapGeometry map{"maps/coldstore.glb", std::move(meshes), markers,
                                game::MatchMode::Zombies};
    Harness h(map, shipped_arsenal());
    h.game.allow_zombie_teammates();
    REQUIRE(h.game.add_bot("first"));
    REQUIRE(h.join(1, "human") == 1);
    TempDir dir;
    const auto file = dir.file("teammates.replay");
    h.game.start_recording(file);
    REQUIRE(h.game.add_bot("second"));
    h.tick(30);
    REQUIRE(h.join(2, "waiting") == 3);
    h.net.clear();
    h.tick(720);
    CHECK(h.game.player_count() == 4);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().economy() == h.game.economy());
    CHECK(playback.game().status_json() == h.game.status_json());
    CHECK(playback.checksum() == replay->checksum);
}
