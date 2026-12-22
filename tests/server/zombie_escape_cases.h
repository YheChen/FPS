#pragma once

// Included beside the Zombies shop helpers in server_game_tests.cpp.
TEST_CASE("a powered trap damages only the marked players and zombies and pays its buyer",
          "[server][zombies][traps]") {
    auto map = zombie_room({{0, 1, 0}, {3, 1, 0}});
    map.markers.power = glm::vec3{0, 1.5f, 2};
    map.markers.traps = {{{3, 1, 0}, {3, 3, 6}, {0, 1.5f, -2}}};
    const auto& lever = map.markers.traps[0].lever;
    Harness h(map);
    REQUIRE(h.join(1, "buyer") == 0);
    REQUIRE(h.join(2, "inside") == 1);
    h.tick(30);
    const auto& economy = h.game.economy();
    press_machine(h, lever);
    CHECK(economy.points[0] == game::kZombieStartPoints);
    CHECK(economy.traps[0].active_ticks == 0);
    press_machine(h, *map.markers.power);
    press_machine(h, lever);
    REQUIRE(economy.traps[0].active_ticks == game::kZombieTrapActiveTicks);
    CHECK(economy.traps[0].buyer == 0);
    const auto spent = game::kZombieStartPoints - game::kZombieTrapPrice;
    CHECK(economy.points[0] == spent);
    h.net.clear();
    REQUIRE(h.game.add_zombie({3, 0, -2}));
    REQUIRE(h.game.add_zombie({7, 0, -2}));
    h.tick(29);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    h.tick();
    const auto damage = decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(damage.size() == 1);
    CHECK(damage[0].victim == 1);
    CHECK(damage[0].attacker == game::kNoPlayer);
    CHECK(damage[0].health == 80.0f);
    REQUIRE(h.game.zombies()[0]);
    REQUIRE(h.game.zombies()[1]);
    CHECK(h.game.zombies()[0]->state == game::ZombieState::Dying);
    CHECK(h.game.zombies()[1]->health == game::zombie_health(1));
    CHECK(economy.points[0] == spent + game::zombie_award(true, false, false));
    CHECK(economy.points[1] == game::kZombieStartPoints);
}

TEST_CASE("an ally leaves a powered trap instead of idling on the live floor",
          "[server][zombies][traps]") {
    auto map = zombie_room({{0, 1, 0}, {2, 1, 0}});
    map.markers.power = glm::vec3{0, 1.5f, 2};
    map.markers.traps = {{{2, 1, 0}, {2, 3, 2}, {0, 1.5f, -2}}};
    const auto& box = map.markers.traps.front();
    Harness h(map);
    h.game.allow_zombie_teammates();
    REQUIRE(h.join(1, "buyer") == 0);
    REQUIRE(h.game.set_bot_count(1, h.net));
    h.tick(30);
    const auto before = h.observed(1, 1);
    REQUIRE(before);
    REQUIRE(game::zombie_inside(before->position, box.center, box.size));
    press_machine(h, *map.markers.power);
    press_machine(h, box.lever);
    REQUIRE(h.game.economy().traps[0].active_ticks > 0);
    h.tick(90);
    const auto after = h.observed(1, 1);
    REQUIRE(after);
    CHECK_FALSE(game::zombie_inside(after->position, box.center, box.size));
    CHECK(after->flags & game::kFlagAlive);
}

TEST_CASE("an active trap survives disconnect without giving a new occupant its kills",
          "[server][zombies][traps]") {
    auto map = zombie_room({{0, 1, 0}, {0, 1, 1.5f}});
    map.markers.power = glm::vec3{0, 1.5f, 2};
    map.markers.traps = {{{8, 1, 0}, {3, 3, 6}, {1.5f, 1.5f, 0}}};
    const auto& lever = map.markers.traps[0].lever;
    Harness h(map);
    REQUIRE(h.join(1, "buyer") == 0);
    REQUIRE(h.join(2, "other") == 1);
    h.tick(30);
    press_machine(h, *map.markers.power);
    press_machine(h, lever);
    const auto& economy = h.game.economy();
    const auto& trap = economy.traps[0];
    REQUIRE(trap.buyer == 0);
    h.net.queue_disconnect(1);
    h.pump();
    REQUIRE(h.join(3, "replacement") == 0);
    CHECK(trap.buyer == game::kNoPlayer);
    REQUIRE(h.game.add_zombie({8, 0, 0}));
    auto use = aim_at({0, 0, 1.5f}, lever, false, 0.0f);
    game::set_button(use, game::Button::Use, true);
    h.drive_tick(2, use);
    CHECK(economy.points[1] == game::kZombieStartPoints);
    h.drive_tick(2, {});
    h.tick(trap.active_ticks);
    CHECK(trap.active_ticks == 0);
    CHECK(trap.cooldown_ticks == game::kZombieTrapCooldownTicks);
    CHECK_FALSE(first_zombie(h.game));
    CHECK(economy.points[0] == 0);
    h.drive_tick(2, use);
    CHECK(economy.points[1] == game::kZombieStartPoints);
    CHECK(trap.active_ticks == 0);
    h.drive_tick(2, {});
    h.tick(trap.cooldown_ticks);
    REQUIRE(trap.cooldown_ticks == 0);
    h.drive_tick(2, use);
    CHECK(trap.buyer == 1);
    CHECK(economy.points[1] == game::kZombieStartPoints - game::kZombieTrapPrice);
}

namespace {

// The long shooting lane funds the call from ordinary hits. A low wall
// keeps the boss in the lane for the duration of the landing timer.
game::MapGeometry escape_room() {
    auto map = machine_room();
    map.markers.spawns.push_back({0, 1, 6});
    map.meshes.push_back(test::box({0, 0.5f, -10}, {100, 1, 1}));
    map.markers.beacon = glm::vec3{2, 1.5f, 0};
    map.markers.exfil = game::ZombieZone{{0, 1, 0}, {4, 3, 4}};
    map.markers.traps = {{{0, 1, -15}, {4, 3, 3}, {-2, 1.5f, 0}}};
    return map;
}

void earn_beacon(Harness& h) {
    for (int tick = 0; tick < 900 && h.game.economy().points[0] < game::kZombieBeaconPrice;
         ++tick) {
        const auto* z = first_zombie(h.game);
        if (z && z->state == game::ZombieState::Tear)
            h.drive_tick(1, aim_at({}, z->position, true));
        else
            h.drive_tick(1, {});
        h.net.clear();
    }
    REQUIRE(h.game.economy().points[0] == game::kZombieBeaconPrice);
}

}  // namespace

TEST_CASE("a funded beacon cannot start an early escape", "[server][zombies][exfil]") {
    const auto map = escape_room();
    Harness h(map, machine_arsenal());
    h.game.set_zombie_start_round(game::kZombieExfilRound - 1);
    h.game.set_zombie_crowd(1);
    REQUIRE(h.join(1, "early") == 0);
    earn_beacon(h);
    press_machine(h, *map.markers.beacon);
    CHECK(h.game.economy().points[0] == game::kZombieBeaconPrice);
    CHECK(h.game.economy().exfil_ticks == 0);
    CHECK(h.net.count(MsgType::ChatMessage) == 0);
}

TEST_CASE("the escape timer, powered trap and individual landing results replay from inputs",
          "[server][zombies][exfil][replay]") {
    const auto map = escape_room();
    Harness h(map, machine_arsenal());
    h.game.set_zombie_start_round(game::kZombieExfilRound);
    h.game.set_zombie_crowd(1);
    TempDir dir;
    const auto file = dir.file("escape.replay");
    h.game.start_recording(file);
    REQUIRE(h.join(1, "inside") == 0);
    REQUIRE(h.join(2, "outside") == 1);
    h.tick(30);
    const auto& economy = h.game.economy();
    press_machine(h, *map.markers.beacon);
    CHECK(economy.exfil_ticks == 0);
    CHECK(economy.points[0] == game::kZombieStartPoints);
    press_machine(h, *map.markers.power);
    press_machine(h, map.markers.traps.front().lever);
    REQUIRE(economy.traps[0].active_ticks == game::kZombieTrapActiveTicks);
    earn_beacon(h);
    press_machine(h, *map.markers.beacon);
    REQUIRE(economy.exfil_ticks == game::kZombieExfilTicks);
    CHECK(economy.points[0] == 0);
    const auto announcement =
        decode_to(h.net.sent, 2, MsgType::ChatMessage, game::read_chat_message);
    REQUIRE(announcement.size() == 1);
    CHECK(announcement[0].sender == game::kNoPlayer);
    const auto call = h.game.current_tick();
    h.tick(game::kZombieExfilTicks - 1);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    REQUIRE(economy.exfil_ticks == 1);
    h.tick();
    CHECK(h.game.phase() == game::MatchPhase::Ended);
    CHECK(h.game.current_tick() == call + game::kZombieExfilTicks);
    CHECK(h.game.zombie_round() == game::kZombieExfilRound);
    CHECK(economy.exfil_complete);
    CHECK(economy.escaped_mask == 1);
    for (std::uint32_t peer : {1u, 2u}) {
        const auto result =
            decode_to(h.net.sent, peer, MsgType::MatchSummary, game::read_match_summary);
        REQUIRE(result.size() == 1);
        CHECK(result[0].winner == static_cast<std::uint8_t>(game::Team::A));
        CHECK(result[0].exfil_complete);
        CHECK(game::zombie_escaped(result[0].escaped_mask, 0));
        CHECK_FALSE(game::zombie_escaped(result[0].escaped_mask, 1));
    }
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().economy() == economy);
    CHECK(playback.checksum() == replay->checksum);
}

TEST_CASE("a waiting spectator cannot win an otherwise missed landing",
          "[server][zombies][exfil]") {
    auto map = escape_room();
    map.markers.exfil->center.z = 6.0f;
    Harness h(map, machine_arsenal());
    h.game.set_zombie_start_round(game::kZombieExfilRound);
    h.game.set_zombie_crowd(1);
    REQUIRE(h.join(1, "caller") == 0);
    earn_beacon(h);
    press_machine(h, *map.markers.beacon);
    REQUIRE(h.game.economy().exfil_ticks == game::kZombieExfilTicks);
    REQUIRE(h.join(2, "waiting") == 1);
    h.tick(game::kSnapshotDivisor);
    const auto waiting = h.observed(2, 1);
    REQUIRE(waiting);
    const auto& zone = *map.markers.exfil;
    REQUIRE(game::zombie_inside(waiting->position, zone.center, zone.size));
    CHECK_FALSE(waiting->flags & game::kFlagAlive);
    h.tick(h.game.economy().exfil_ticks);
    const auto result = decode_to(h.net.sent, 1, MsgType::MatchSummary, game::read_match_summary);
    REQUIRE(result.size() == 1);
    CHECK(result[0].winner == static_cast<std::uint8_t>(game::Team::B));
    CHECK(result[0].exfil_complete);
    CHECK(result[0].escaped_mask == 0);
}
