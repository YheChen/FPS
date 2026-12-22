#pragma once

// Included after the escape_room fixture. Use profiles to observe both the
// reliable result and the persistent reward for a partial or a full landing.
TEST_CASE("the landing pays only survivors and the whole squad award needs every seat",
          "[server][zombies][escape][profile]") {
    auto map = escape_room();
    bool together = false;
    bool missing = false;
    SECTION("one left behind") {}
    SECTION("all aboard") {
        together = true;
        map.markers.exfil->size.z = 20.0f;
    }
    SECTION("a squadmate disconnects just before landing") {
        together = true;
        missing = true;
        map.markers.spawns.push_back({0, 1, -3});
        map.markers.exfil->size.z = 20.0f;
    }
    game::StatsStore stats;
    Harness h(map, machine_arsenal());
    h.game.set_stats(&stats);
    h.game.set_zombie_start_round(game::kZombieExfilRound);
    h.game.set_zombie_crowd(1);
    REQUIRE(h.join(1, "west", code_a) == 0);
    REQUIRE(h.join(2, "east", code_b) == 1);
    if (missing)
        REQUIRE(h.join(3, "south", "33333333333333333333333333333333") == 2);
    earn_beacon(h);
    press_machine(h, *map.markers.beacon);
    REQUIRE(h.game.economy().exfil_ticks == game::kZombieExfilTicks);
    h.net.clear();
    h.tick(game::kZombieExfilTicks - 1);
    if (missing) {
        h.net.queue_disconnect(3);
        h.pump();
    }
    h.tick();
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    const auto* west = stats.find_profile(eng::sha1_hex(code_a));
    const auto* east = stats.find_profile(eng::sha1_hex(code_b));
    REQUIRE(west);
    REQUIRE(east);
    CHECK(west->earliest_escape == 15);
    CHECK(east->earliest_escape == (together ? 15 : 0));
    CHECK(west->challenges.achievements[44] == 1);
    CHECK(east->challenges.achievements[44] == (together ? 1 : 0));
    CHECK(west->challenges.achievements[45] == (together && !missing ? 1 : 0));
    CHECK(east->challenges.achievements[45] == (together && !missing ? 1 : 0));
    const auto boards = decode_to(h.net.sent, 2, MsgType::Leaderboard, game::read_leaderboard);
    REQUIRE_FALSE(boards.empty());
    const auto& board = boards.back();
    CHECK(board.entries.size() == 2);
    REQUIRE(board.escapes.size() == (together ? 2u : 1u));
    CHECK(board.escapes.front().best_round == 15);
    if (!together) {
        CHECK(board.escapes.front().name == "west");
        CHECK(west->xp >= east->xp + 200 + game::achievement_definition(44).xp);
    }
}

TEST_CASE("two Cold Store players call the beacon and escape with two allies",
          "[.][server][zombies][escapecampaign]") {
    using namespace game;
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    REQUIRE(markers.beacon);
    REQUIRE(markers.exfil);
    eng::PhysicsWorld world;
    add_map_collision(world, meshes);
    world.optimize();
    const auto arsenal = shipped_arsenal();
    HouseRules rules;
    rules.damage_scale = 10.0f;
    Harness h(MapGeometry{"maps/coldstore.glb", std::move(meshes), markers, MatchMode::Zombies},
              arsenal, false, rules);
    h.game.allow_zombie_teammates();
    h.game.set_bot_config(bot_config_for(BotSkill::Deadly));
    SECTION("rehearse the final round") {
        h.game.set_zombie_start_round(kZombieExfilRound);
    }
    SECTION("survive the full run from round one") {}
    PlayerClass choice;
    choice.primary = kLmgSlot;
    REQUIRE(h.join(1, "West", {}, choice) == 0);
    REQUIRE(h.join(2, "East", {}, choice) == 1);
    REQUIRE(h.game.set_bot_count(2, h.net));
    std::array<test::CampaignSurvivor, 2> team{{{0, 0}, {1, 0}}};
    std::uint32_t call = 0;
    std::array<std::uint32_t, 4> knocked{};
    std::array<glm::vec3, 4> down_at{};
    for (std::uint32_t tick = 1; tick <= 60 * 60 * 40 && h.game.phase() == MatchPhase::Playing;
         ++tick) {
        for (auto& survivor : team) {
            for (const auto& msg : h.net.sent) {
                if (msg.peer != survivor.id + 1u)
                    continue;
                eng::ByteReader r{msg.data};
                const auto type = read_message_type(r);
                if (type == MessageType::Snapshot) {
                    auto snapshot = read_snapshot_delta(r, {}, survivor.id, rules);
                    REQUIRE(snapshot);
                    survivor.view = std::move(*snapshot);
                } else if (type == MessageType::WeaponStatus) {
                    const auto status = read_weapon_status_for_rules(r, rules);
                    REQUIRE(status);
                    survivor.status(*status, arsenal);
                }
            }
            survivor.input(h.net, arsenal, markers, world, tick, true);
        }
        const auto& view = team.front().view;
        for (const auto& pose : view.players) {
            const auto id = pose.player_id;
            if (id < knocked.size() && !knocked[id] && (view.survival.down_mask & (1u << id))) {
                knocked[id] = tick;
                down_at[id] = pose.position;
            }
        }
        h.net.clear();
        h.pump();
        h.tick();
        if (h.game.economy().exfil_ticks && !call)
            call = tick;
    }
    const auto& wallet = h.game.economy();
    CAPTURE(h.game.current_tick(), call, wallet.points[0], wallet.points[1], wallet.escaped_mask,
            wallet.exfil_ticks, h.game.zombie_round(), team.front().view.survival.down_mask);
    for (const auto& pose : team.front().view.players)
        UNSCOPED_INFO(static_cast<int>(pose.player_id)
                      << " flags=" << static_cast<int>(pose.flags) << " at " << pose.position.x
                      << ", " << pose.position.z);
    CAPTURE(knocked, down_at[2].x, down_at[2].z, down_at[3].x, down_at[3].z);
    REQUIRE(call);
    CHECK(wallet.escaped_mask == 15);
    CHECK(h.game.current_tick() == call + kZombieExfilTicks);
    REQUIRE(h.game.zombie_round() == 15);
    for (std::uint32_t peer : {1u, 2u}) {
        const auto result =
            decode_to(h.net.sent, peer, MsgType::MatchSummary, game::read_match_summary);
        REQUIRE(result.size() == 1);
        CHECK(result.front().exfil_complete);
        CHECK(result.front().escaped_mask == 15);
    }
}
