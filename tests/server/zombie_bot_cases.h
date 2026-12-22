#pragma once

// Included with the in-memory Harness in server_game_tests.cpp.
TEST_CASE("a zombie teammate holds a rescue and lets go if another attacker rises",
          "[server][zombies][teammate]") {
    Harness h(zombie_room({{0, 1, 0}, {2, 1, 0}}));
    h.game.allow_zombie_teammates();
    REQUIRE(h.join(1, "scout") == 0);
    REQUIRE(h.game.set_bot_count(1, h.net));
    h.tick(30);
    REQUIRE(h.drive_until(1, grenade_command(true), MsgType::PlayerDied, 240) > 0);
    const auto progress = [&] {
        auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        return frames.back().survival;
    };
    h.tick(60);
    REQUIRE(progress().revive_ticks[0] > 0);
    SECTION("an uninterrupted hold revives the human") {
        h.tick(game::kReviveTicks);
        CHECK(progress().down_mask == 0);
        CHECK(h.net.count(MsgType::PlayerRespawned) == 1);
    }
    SECTION("a new threat cancels progress and the bot fights it") {
        REQUIRE(h.game.add_zombie({1, 0, -3}));
        h.tick(6);
        CHECK(progress().revive_ticks[0] == 0);
        CHECK(progress().down_mask == 1);
        h.tick(150);
        CHECK(h.game.economy().points[1] > game::kZombieStartPoints);
    }
}

TEST_CASE("a zombie teammate buys a wall weapon, never the adjacent gate or crate",
          "[server][zombies][teammate]") {
    auto map = zombie_room({{0, 1, 0}, {2, 1, 0}});
    map.markers.wallguns = {{{2, 1.5f, -2}, game::kLmgSlot, 350, 75}};
    map.markers.barriers = {{{4, 1, 0}, {0.25f, 2, 2}, 50}};
    map.markers.random_crates = {{2, 1.5f, 2}};
    Harness h(map);
    h.game.allow_zombie_teammates();
    REQUIRE(h.join(1, "scout") == 0);
    REQUIRE(h.game.set_bot_count(1, h.net));
    h.tick(120);
    const auto& wallet = h.game.economy();
    CHECK(wallet.points[0] == game::kZombieStartPoints);
    CHECK(wallet.points[1] == game::kZombieStartPoints - 350);
    CHECK(wallet.opened == 0);
    CHECK(wallet.crate_uses == 0);
    CHECK_FALSE(wallet.power);
}

TEST_CASE("after firing its teammate spends its own points on discounted ammo",
          "[server][zombies][teammate]") {
    auto map = zombie_room({{0, 1, 0}, {2, 1, 0}});
    map.markers.wallguns = {{{2, 1.5f, -1.5f}, game::kRifleSlot, 300, 75}};
    auto arsenal = test_arsenal();
    arsenal.weapons[game::kRifleSlot].magazine_size = 3;
    Harness h(map, arsenal);
    h.game.allow_zombie_teammates();
    REQUIRE(h.join(1, "scout") == 0);
    REQUIRE(h.game.set_bot_count(1, h.net));
    h.tick(30);
    REQUIRE(h.game.add_zombie({2, 0, -9}));
    for (int i = 0; i < 240 && h.game.economy().points[1] <= game::kZombieStartPoints; ++i)
        h.tick();
    bool refilled = false;
    for (int i = 0; i < 180; ++i) {
        const auto before = h.game.economy().points[1];
        h.tick();
        if (before == h.game.economy().points[1] + 75) {
            refilled = true;
            break;
        }
    }
    CHECK(refilled);
    CHECK(h.game.economy().points[0] == game::kZombieStartPoints);
}

TEST_CASE("a zombie teammate replaces a board after clearing the sill",
          "[server][zombies][teammate]") {
    auto map = zombie_room({{0, 1, 0}, {2, 1, 0}});
    map.markers.windows = {{{0, 0, -3}, {0, 0, 1}, 0}};
    map.markers.zombie_spawns = {{{0, 0, -5}, 0, 0}};
    map.meshes.push_back(test::box({0, 1.5f, -3.3f}, {14, 3, 0.2f}));
    Harness h(map);
    h.game.allow_zombie_teammates();
    REQUIRE(h.join(1, "scout") == 0);
    REQUIRE(h.game.set_bot_count(1, h.net));
    bool repaired = false;
    h.tick(30);
    for (int i = 0; i < 3000; ++i) {
        const auto before = h.game.economy().boards[0];
        h.tick();
        if (h.game.economy().boards[0] > before) {
            repaired = true;
            break;
        }
    }
    CHECK(repaired);
    CHECK(h.game.economy().points[0] == game::kZombieStartPoints);
    CHECK(h.game.economy().points[1] > game::kZombieStartPoints);
}

TEST_CASE("a zombie teammate stays with a moving human and strafes under attack",
          "[server][zombies][teammate]") {
    Harness h(zombie_room({{0, 1, 0}, {2, 1, 0}}));
    h.game.allow_zombie_teammates();
    REQUIRE(h.join(1, "scout") == 0);
    REQUIRE(h.game.set_bot_count(1, h.net));
    h.tick(30);
    game::InputCommand go;
    game::set_button(go, game::Button::Forward, true);
    h.drive(1, go, 120);
    h.drive(1, {}, 90);
    const auto human = h.observed(1, 0);
    const auto bot = h.observed(1, 1);
    REQUIRE(human);
    REQUIRE(bot);
    CHECK(human->position.z < -5.0f);
    CHECK(glm::distance(bot->position, human->position) < 4.0f);
    REQUIRE(h.game.add_zombie(bot->position + glm::vec3{0, 0, -7}, game::ZombieKind::Boss));
    h.tick(game::kZombieRiseTicks + 30);
    const auto moved = h.observed(1, 1);
    REQUIRE(moved);
    CHECK(glm::distance(bot->position, moved->position) > 0.5f);
    CHECK(h.game.economy().points[1] > game::kZombieStartPoints);
}

// Match LocalMatch's join order. A silent test of the same default rules
// as the browser run, including enemy mix, doors, windows and bot skill.
TEST_CASE("three normal teammates protect an idle Cold Store player to round ten",
          "[.][server][zombies][botcampaign]") {
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    Harness h(game::MapGeometry{"maps/coldstore.glb", std::move(meshes), markers,
                                game::MatchMode::Zombies},
              shipped_arsenal());
    h.game.allow_zombie_teammates();
    h.game.set_bot_config(game::bot_config_for(game::BotSkill::Normal));
    REQUIRE(h.game.set_bot_count(3, h.net));
    REQUIRE(h.join(1, "scout") == 3);
    for (int i = 0;
         i < 40 * 60 && h.game.phase() == game::MatchPhase::Playing && h.game.zombie_round() < 10;
         ++i) {
        h.net.clear();
        h.tick(60);
    }
    const auto& wallet = h.game.economy();
    CAPTURE(h.game.current_tick(), h.game.zombie_round(), h.game.zombies_left(), wallet.points[0],
            wallet.points[1], wallet.points[2], wallet.boards[0], wallet.boards[1]);
    CHECK(h.game.zombie_round() >= 10);
    CHECK(wallet.opened == 0);
    CHECK(wallet.crate_uses == 0);
    CHECK_FALSE(wallet.power);
}
