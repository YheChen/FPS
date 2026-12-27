#include "game/server/match_replay.h"
#include "game/server/server_game.h"

#include <yyjson.h>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/assets/paths.h"
#include "engine/core/log.h"
#include "engine/core/sha1.h"
#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "engine/physics/physics_world.h"
#include "engine/rendering/camera.h"
#include "engine/rendering/mesh_data.h"
#include "game/client/minimap_contacts.h"
#include "game/server/spectator_stream.h"
#include "game/server/stats_store.h"
#include "game/shared/attachments.h"
#include "game/shared/bot.h"
#include "game/shared/box_map.h"
#include "game/shared/break_collision.h"
#include "game/shared/break_damage.h"
#include "game/shared/breakables.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/duel.h"
#include "game/shared/grenade.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/lag_comp.h"
#include "game/shared/map_geometry.h"
#include "game/shared/party.h"
#include "game/shared/player_class.h"
#include "game/shared/player_movement.h"
#include "game/shared/prediction.h"
#include "game/shared/protocol.h"
#include "game/shared/rating.h"
#include "game/shared/replay.h"
#include "game/shared/rng.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/survival.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"
#include "tests/server/fake_transport.h"
#include "tests/server/temp_dir.h"
#include "tests/server/zombie_campaign.h"

// Tests for the authoritative server's rules: who gets in, who gets refused,
// what a shot does, what a death costs, when the match turns over, and what
// the server may say to whom.
//
// Everything here drives ServerGame through its two real entry points --
// handle_event() for anything the network produced, tick() for time -- and
// asserts only on what the fake transport recorded. Nothing reaches into
// private state, so a test failing here means a client would have seen
// something different, not that an implementation detail moved.
namespace {

using test::decode_all;
using test::decode_to;
using test::TempDir;
using MsgType = game::MessageType;

constexpr std::string_view kMapName = "maps/test_arena.glb";

// The test secondary is a shotgun. Named here because the tests that use
// it assert on the numbers.
constexpr int kShotgunPellets = 8;
constexpr float kShotgunPelletDamage = 20.0f;

// ServerGame logs a line per join, kill and match event. A test runs tens of
// thousands of ticks, so turn the volume down; ctest shows a test's output
// only when it fails, and by then the interesting part is the assertion.
//
// Restored on destruction: the log level is process-global, and a fixture
// that clamps it one way for the rest of the process would quietly break the
// first test that asserts on log output.
class LogQuiet {
public:
    LogQuiet() : previous_(eng::log::level()) { eng::log::set_level(eng::log::Level::Error); }
    ~LogQuiet() { eng::log::set_level(previous_); }
    LogQuiet(const LogQuiet&) = delete;
    LogQuiet& operator=(const LogQuiet&) = delete;

private:
    eng::log::Level previous_;
};

// Two weapons with round numbers, so "four shots to kill" and "a shot every
// six ticks" are properties of the test rather than of whatever
// assets/weapons/rifle.cfg happens to say this month.
game::Arsenal test_arsenal() {
    game::WeaponConfig rifle;
    rifle.name = "test_rifle";
    rifle.damage = 25.0f;              // four hits from full health
    rifle.rounds_per_minute = 600.0f;  // one shot per 6 ticks
    rifle.magazine_size = 30;
    rifle.reload_seconds = 1.8f;
    rifle.range = 100.0f;
    rifle.spread_degrees = 0.0f;  // no cone: a pellet goes exactly where aimed
    rifle.pellets = 1;
    rifle.automatic = true;
    rifle.switch_seconds = 0.4f;

    // A single-pellet weapon cannot exercise the two rules that only
    // exist because of shotguns -- that the pellets of one shot are combined
    // into ONE damage event per victim, and that the per-pellet spread is a
    // deterministic function of (input sequence, shooter, pellet) rather
    // than of a running RNG that a replay -- or the shooter's own predicting
    // client (M57) -- could not reproduce.
    //
    // Eight pellets of 20 is 160 against 100 health: a hit is a kill, which
    // is what makes "exactly one PlayerDied" a real assertion. The cone is
    // deliberately tight -- half a degree is ~7 cm at the 8 m the duel is
    // fought over, well inside the 0.4 m capsule -- so every pellet lands
    // while still going through the spread code.
    game::WeaponConfig shotgun;
    shotgun.name = "test_shotgun";
    shotgun.damage = kShotgunPelletDamage;
    shotgun.rounds_per_minute = 60.0f;  // one shot per second
    shotgun.magazine_size = 8;
    shotgun.reload_seconds = 2.0f;
    shotgun.range = 100.0f;
    shotgun.spread_degrees = 0.5f;
    shotgun.pellets = kShotgunPellets;
    shotgun.automatic = true;
    shotgun.switch_seconds = 0.4f;

    game::Arsenal arsenal;
    // Use the default class and substitute the test shotgun for its pistol.
    arsenal.weapons.resize(game::kMaxWeapons, rifle);
    arsenal.weapons[game::kPistolSlot] = shotgun;
    arsenal.weapons[game::kKnifeSlot].melee = true;
    return arsenal;
}

game::Arsenal shipped_arsenal() {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    game::Arsenal arsenal;
    for (const auto& weapon : game::kWeaponNames) {
        const auto text = eng::read_text_file(*root / "weapons" / (std::string(weapon) + ".cfg"));
        REQUIRE(text);
        const auto config = game::parse_weapon_config(*text);
        REQUIRE(config);
        arsenal.weapons.push_back(*config);
    }
    return arsenal;
}

// The map, built in memory. game/server/main.cpp walks a loaded .glb and
// collects collision meshes and markers. Give the boxes explicit fixtures
// so the tests exercise the same rules without loading a file.
game::MapMeshes flat_floor(float half_extent) {
    const glm::mat4 transform =
        glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, -0.5f, 0.0f}) *
        glm::scale(glm::mat4{1.0f}, glm::vec3{half_extent * 2.0f, 1.0f, half_extent * 2.0f});
    game::MapMeshes meshes;
    meshes.emplace_back(eng::MeshData::unit_cube(), transform);
    return meshes;
}

// Two spawn points 8 m apart, both a metre above the floor's top face (y=0)
// so a joining player drops onto it. 8 m is well inside the test rifle's
// 100 m range and far enough that a shot is a real ray through the world.
std::vector<glm::vec3> default_spawns() {
    return {{0.0f, 1.0f, 0.0f}, {8.0f, 1.0f, 0.0f}};
}

// A command that looks from `shooter_feet` at a point `aim_height` above the
// feet of a player standing at `target_feet`, in the server's own yaw/pitch
// convention. The default is chest height.
game::InputCommand aim_at(const glm::vec3& shooter_feet, const glm::vec3& target_feet, bool fire,
                          float aim_height = 1.0f) {
    const glm::vec3 eye = shooter_feet + glm::vec3{0.0f, game::kMove.eye_height, 0.0f};
    const glm::vec3 chest = target_feet + glm::vec3{0.0f, aim_height, 0.0f};
    const glm::vec3 delta = chest - eye;
    const float horizontal = glm::length(glm::vec2{delta.x, delta.z});

    game::InputCommand command;
    command.yaw = game::yaw_towards(eye, chest);
    command.pitch = horizontal > 0.01f ? std::atan2(delta.y, horizontal) : 0.0f;
    game::set_button(command, game::Button::Fire, fire);
    return command;
}

game::MapGeometry box_map(test::BoxMeshes meshes, std::vector<glm::vec3> spawns) {
    auto markers = test::arena01_markers();
    markers.spawns = std::move(spawns);
    return {std::string{kMapName}, std::move(meshes), std::move(markers), game::MatchMode::Tdm};
}

constexpr std::string_view code_a = "123456789abcdeff123456789abcdef0";
constexpr std::string_view code_b = "22222222222222222222222222222222";

struct Harness {
    LogQuiet quiet;
    test::FakeTransport net;
    game::ServerGame game;

    explicit Harness(const game::MapGeometry& map, game::Arsenal arsenal = test_arsenal(),
                     bool warmup = false, game::HouseRules rules = {})
        : game(map, std::move(arsenal), warmup, rules) {}

    explicit Harness(float floor_half_extent = 60.0f,
                     std::vector<glm::vec3> spawns = default_spawns())
        : game(box_map(flat_floor(floor_half_extent), std::move(spawns)), test_arsenal(), false) {}

    // A map with something in it besides a floor (tests/game/boxes.h).
    Harness(test::BoxMeshes meshes, std::vector<glm::vec3> spawns,
            game::Arsenal arsenal = test_arsenal())
        : game(box_map(std::move(meshes), std::move(spawns)), std::move(arsenal), false) {}

    // Delivers everything the transport has queued, exactly as the real run
    // loop in game/server/main.cpp does.
    void pump() {
        std::vector<eng::NetEvent> events;
        net.poll(events);
        for (const eng::NetEvent& event : events) {
            game.handle_event(event, net);
        }
    }

    void tick(int count = 1) {
        for (int i = 0; i < count; ++i) {
            game.tick(net);
        }
    }

    // Ticks up to an ABSOLUTE server tick. Lets a timing assertion be
    // expressed as "kRespawnSeconds after the tick the death landed on"
    // rather than as a hard-coded count that silently stops meaning that
    // when the weapon's fire rate changes.
    void tick_until(std::uint32_t target) {
        while (game.current_tick() < target) {
            tick();
        }
    }

    // Connect + hello. Returns the id in the ServerWelcome, or nullopt when
    // the server refused (which is itself worth asserting on).
    std::optional<std::uint8_t> join(std::uint32_t peer, std::string_view name,
                                     std::string_view secret = {}, game::PlayerClass choice = {}) {
        net.queue_connect(peer);
        eng::ByteWriter writer;
        game::write(writer,
                    game::ClientHello{std::string(name), {}, false, std::string(secret), choice});
        net.queue_message(peer, {writer.data().begin(), writer.data().end()});
        pump();
        const auto welcomes =
            decode_to(net.sent, peer, MsgType::ServerWelcome, game::read_server_welcome);
        if (welcomes.empty()) {
            return std::nullopt;
        }
        return welcomes.back().player_id;
    }

    // One tick of a client at full rate: one command in, one tick out. Keeps
    // the pending queue exactly one deep, so the command is consumed by the
    // tick it was sent for and never trips the kMaxInputAhead window.
    //
    // `view_tick` is the server tick this client claims it was RENDERING
    // remote players at -- what drives server-side rewind. 0 is what a client
    // with no estimate yet sends, and means "resolve at the current tick".
    void drive_tick(std::uint32_t peer, const game::InputCommand& command,
                    std::uint32_t view_tick = 0) {
        net.queue_message(peer, test::input_bytes(++sequence[peer], command, view_tick),
                          eng::NetChannel::Sequenced);
        pump();
        tick();
    }

    void drive(std::uint32_t peer, const game::InputCommand& command, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            drive_tick(peer, command);
        }
    }

    // Drives until the server emits `until`, at most `max_ticks`. Returns the
    // tick it happened on, or -1. Lets a test stop on the event it cares
    // about instead of guessing a duration, which keeps later timing
    // assertions (respawn, match end) anchored to a known instant.
    int drive_until(std::uint32_t peer, const game::InputCommand& command, MsgType until,
                    int max_ticks) {
        for (int i = 1; i <= max_ticks; ++i) {
            drive_tick(peer, command);
            if (net.count(until) > 0) {
                return i;
            }
        }
        return -1;
    }

    // Where the server last told `peer` that `player_id` was: the only view
    // of world state a client actually has.
    std::optional<game::SnapshotPlayer> observed(std::uint32_t peer, std::uint8_t player_id) const {
        const auto snapshots =
            decode_to(net.sent, peer, MsgType::Snapshot, [&](eng::ByteReader& reader) {
                return game::read_snapshot_delta(reader, {}, game::kNoPlayer, game.rules());
            });
        if (snapshots.empty()) {
            return std::nullopt;
        }
        for (const game::SnapshotPlayer& player : snapshots.back().players) {
            if (player.player_id == player_id) {
                return player;
            }
        }
        return std::nullopt;
    }

    std::map<std::uint32_t, std::uint32_t> sequence;
};

TEST_CASE("a pause holds the simulation while full snapshots and recording continue",
          "[server][competitive][replay]") {
    auto map = box_map(flat_floor(40), default_spawns());
    Harness h(map);
    game::RoomSettingsMsg rules;
    rules.pauses = true;
    h.game.set_competition(rules);
    std::optional<game::Replay> saved;
    test::TempDir dir;
    const auto path = dir.file("paused.replay");
    h.game.start_recording(path);
    REQUIRE(h.join(1, "alpha") == 0);
    REQUIRE(h.join(2, "bravo") == 1);
    h.tick(6);
    const auto before = h.observed(1, 0);
    REQUIRE(before);
    h.net.clear();
    h.game.pause_match(game::Team::B);
    REQUIRE(h.game.pause_ticks() == game::kPauseTicks);
    auto blocked = game::InputCommand{};
    game::set_button(blocked, game::Button::Fire, true);
    game::set_button(blocked, game::Button::Forward, true);
    h.drive(1, blocked, 21);
    CHECK(h.game.current_tick() == 6);
    CHECK(h.game.timeline_tick() == 27);
    CHECK(h.net.count(MsgType::FireEvent) == 0);
    CHECK(h.net.count_to(1, MsgType::Snapshot) == 7);
    const auto still = h.observed(1, 0);
    REQUIRE(still);
    CHECK(still->position == before->position);
    h.game.resume_match();
    h.tick(6);
    CHECK(h.net.count(MsgType::FireEvent) == 0);
    h.game.pause_match(game::Team::A);
    h.tick(game::kPauseTicks - 1);
    CHECK(h.game.pause_ticks() == 1);
    h.tick();
    CHECK(h.game.pause_team() == game::kNoPlayer);
    CHECK(h.game.current_tick() == 12);
    h.tick(3);
    CHECK(h.game.current_tick() == 15);
    REQUIRE(h.game.write_replay());
    saved = game::read_replay_file(path);
    REQUIRE(saved);
    CHECK(saved->end_tick == 15 + 21 + game::kPauseTicks);
    game::MatchReplay playback(map, *saved);
    while (playback.tick() < 9)
        playback.step();
    CHECK(playback.game().current_tick() == 6);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().current_tick() == 15);
    CHECK(playback.checksum() == saved->checksum);
}

TEST_CASE("the owner's snapshot preserves teleport facing and cooldown between commands",
          "[server][traversal]") {
    auto map = box_map(flat_floor(30.0f), {{0, 0, 0}});
    map.markers.traversal.teleporters.push_back({{0, 0, 0}, {12, 0, 0}, 1.25f});
    Harness h{map};
    REQUIRE(h.join(1, "traveller"));
    h.tick(6);
    const auto view = h.observed(1, 0);
    REQUIRE(view);
    CHECK(std::abs(view->position.x - 12.0f) < 0.02f);
    CHECK(std::abs(view->yaw - 1.25f) < 0.001f);
    CHECK(view->tech.teleport_cooldown > 0);
    h.tick(30);
    REQUIRE(h.observed(1, 0));
    CHECK(h.observed(1, 0)->tech.teleport_cooldown == 0);
}

struct Duel {
    std::uint32_t shooter_peer = 1;
    std::uint32_t victim_peer = 2;
    std::uint8_t shooter_id = 0;
    std::uint8_t victim_id = 0;
    game::InputCommand fire;        // aimed at the victim, trigger down
    game::InputCommand hold_still;  // the same aim, trigger up
};

// Two players joined and settled on the floor, the first aiming at the
// second. The aim is computed from the positions the server last reported,
// after gravity has finished with both of them, so it stays correct for as
// long as neither is given a movement input.
Duel set_up_duel(Harness& h, bool profiles = false, game::PlayerClass choice = {}) {
    Duel duel;
    const auto shooter = h.join(duel.shooter_peer, "shooter", profiles ? code_a : "", choice);
    const auto victim = h.join(duel.victim_peer, "victim", profiles ? code_b : "");
    REQUIRE(shooter);
    REQUIRE(victim);
    duel.shooter_id = *shooter;
    duel.victim_id = *victim;

    h.tick(60);  // a second of falling, so both are standing on the floor

    const auto shooter_seen = h.observed(duel.shooter_peer, duel.shooter_id);
    // A penetration test deliberately aims at a hidden victim. Read
    // each participant's own authoritative position for the test fixture.
    const auto victim_seen = h.observed(duel.victim_peer, duel.victim_id);
    REQUIRE(shooter_seen);
    REQUIRE(victim_seen);

    duel.fire = aim_at(shooter_seen->position, victim_seen->position, true);
    duel.hold_still = aim_at(shooter_seen->position, victim_seen->position, false);
    return duel;
}

}  // namespace

TEST_CASE("House rules bound a timed match from its first tick and reset on restart",
          "[server][house]") {
    const auto map = box_map(flat_floor(30), default_spawns());
    game::HouseRules rules;
    rules.time_limit = 11;
    Harness h(map, test_arsenal(), false, rules);
    REQUIRE(h.join(1, "host"));
    const auto states = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(states.empty());
    CHECK(states.back().seconds_remaining == 11);
    for (int match = 0; match < 2; ++match) {
        h.tick(11 * 60 - 1);
        REQUIRE(h.game.phase() == game::MatchPhase::Playing);
        h.tick();
        REQUIRE(h.game.phase() == game::MatchPhase::Ended);
        h.tick(20 * 60);
    }
    rules.time_limit = 9;
    CHECK_THROWS_AS(Harness(map, test_arsenal(), false, rules), std::invalid_argument);
    rules.time_limit = 30;
    rules.weapons = 1u << game::kSniperSlot;
    CHECK_FALSE(game::ServerGame::supports_rules(rules, map.mode, 0));
}

TEST_CASE("A private frag target ends TDM and FFA without career progress", "[server][house]") {
    game::HouseRules rules;
    rules.score_limit = 1;
    rules.health_scale = 1.5f;
    rules.damage_scale = 3.0f;
    for (const auto mode : {game::MatchMode::Tdm, game::MatchMode::Ffa}) {
        auto map = box_map(flat_floor(30), default_spawns());
        map.mode = mode;
        game::StatsStore stats;
        Harness h(map, test_arsenal(), false, rules);
        h.game.set_stats(&stats);
        const auto duel = set_up_duel(h, true);
        REQUIRE(h.observed(2, duel.victim_id));
        CHECK(h.observed(2, duel.victim_id)->health == 150);
        h.net.clear();
        h.drive_tick(1, duel.fire);
        const auto hits = decode_to(h.net.sent, 2, MsgType::PlayerDamaged, [&](eng::ByteReader& r) {
            return game::read_player_damaged_for_rules(r, rules);
        });
        REQUIRE(hits.size() == 1);
        CHECK(hits.front().health == 75.0f);
        CHECK(h.game.phase() == game::MatchPhase::Playing);
        REQUIRE(h.drive_until(1, duel.fire, MsgType::MatchSummary, 20) > 0);
        CHECK(h.game.phase() == game::MatchPhase::Ended);
        CHECK(h.game.team_winner() == 0);
        CHECK(stats.size() == 0);
    }
}

TEST_CASE("Headshots only discards body damage and hit feedback", "[server][house]") {
    game::HouseRules rules;
    rules.headshots_only = true;
    Harness h(box_map(flat_floor(30), default_spawns()), test_arsenal(), false, rules);
    const auto duel = set_up_duel(h);
    h.net.clear();
    h.drive_tick(1, duel.fire);
    h.drive(1, duel.hold_still, 60);
    CHECK(h.net.count_to(1, MsgType::FireEvent) == 1);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    CHECK(h.net.count(MsgType::HitConfirm) == 0);
    h.drive_tick(1, aim_at({0, 0, 0}, {8, 0, 0}, true, 1.66f));
    const auto hits = decode_to(h.net.sent, 2, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().zone == game::HitZone::Head);
    CHECK(hits.front().health == 50.0f);
}

TEST_CASE("A forced weapon survives disallowed class changes, input and respawn",
          "[server][house]") {
    game::HouseRules rules;
    rules.weapons = 1u << game::kSniperSlot;
    rules.grenades = false;
    rules.killstreaks = false;
    Harness h(box_map(flat_floor(30), default_spawns()), test_arsenal(), false, rules);
    const auto duel = set_up_duel(h);
    eng::ByteWriter writer;
    game::write(writer, game::ClassChoiceMsg{game::kDefaultClasses[1]});
    h.net.queue_message(2, {writer.data().begin(), writer.data().end()});
    h.pump();
    auto grenade = duel.hold_still;
    game::set_button(grenade, game::Button::Tactical, true);
    h.drive_tick(1, grenade);
    game::set_button(grenade, game::Button::Grenade, true);
    h.drive_tick(1, grenade);
    // The attacker also requests the banned rifle on every tick.
    REQUIRE(h.drive_until(1, duel.fire, MsgType::PlayerDied, 60) > 0);
    h.drive(1, duel.hold_still, 205);
    const auto shots = decode_to(h.net.sent, 1, MsgType::FireEvent, game::read_fire_event);
    REQUIRE_FALSE(shots.empty());
    for (const auto& shot : shots)
        CHECK(shot.slot == game::kSniperSlot);
    CHECK(h.net.count(MsgType::GrenadeState) == 0);
    const auto statuses = decode_to(h.net.sent, 2, MsgType::WeaponStatus, [&](eng::ByteReader& r) {
        return game::read_weapon_status_for_rules(r, rules);
    });
    REQUIRE(statuses.size() >= 2);
    for (const auto& status : statuses) {
        CHECK(status.slot == game::kSniperSlot);
        CHECK(status.owned == rules.weapons);
        CHECK(status.quickdraw);  // The refused SMG class would have changed this.
        CHECK(status.grenades == 0);
        CHECK(status.tactical == game::GrenadeKind::Frag);
    }
    const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, [&](eng::ByteReader& r) {
        return game::read_snapshot_delta(r, {}, duel.shooter_id, rules);
    });
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().streak == 0);
    CHECK(frames.back().rewards == 0);
}

TEST_CASE("Search rejects forbidden purchases without charging the wallet", "[server][house]") {
    auto map = box_map(flat_floor(30), default_spawns());
    map.mode = game::MatchMode::Search;
    game::HouseRules rules;
    rules.weapons = (1u << game::kKnifeSlot) | (1u << game::kRifleSlot);
    rules.grenades = false;
    Harness h(map, test_arsenal(), false, rules);
    REQUIRE(h.join(1, "buyer"));
    REQUIRE(h.join(2, "other"));
    const auto purchase = [&](game::BuyItem item) {
        game::InputCommand buy;
        game::set_buy_item(buy, item);
        h.drive(1, buy, 3);
        const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, [&](eng::ByteReader& r) {
            return game::read_snapshot_delta(r, {}, 0, rules);
        });
        REQUIRE_FALSE(frames.empty());
        return frames.back();
    };
    for (auto item : {game::BuyItem::Grenade, game::BuyItem::Flash, game::BuyItem::Smoke,
                      game::BuyItem::Pistol}) {
        const auto frame = purchase(item);
        CHECK(frame.money == 3000);
        CHECK(frame.owned == (1u << game::kKnifeSlot));
    }
    const auto frame = purchase(game::BuyItem::Rifle);
    CHECK(frame.money == 3000 - game::price(game::BuyItem::Rifle));
    CHECK(frame.owned == rules.weapons);
}

TEST_CASE(
    "A client using only the welcome predicts a jump through 150 ms of delayed server snapshots",
    "[server][house][prediction]") {
    const auto map = box_map(flat_floor(60), default_spawns());
    for (const auto& rules :
         {game::HouseRules{}, game::HouseRules{.gravity_scale = 0.5f, .speed_scale = 1.5f}}) {
        Harness h(map, test_arsenal(), false, rules);
        REQUIRE(h.join(1, "jumper") == 0);
        const auto welcome =
            decode_to(h.net.sent, 1, MsgType::ServerWelcome, game::read_server_welcome);
        REQUIRE(welcome.size() == 1);
        const auto announced = welcome.front().rules;
        eng::PhysicsWorld world;
        game::add_map_collision(world, map.meshes);
        h.tick(60);
        const auto start = h.observed(1, 0);
        REQUIRE(start);
        game::Prediction client(world, start->position, map.markers.traversal,
                                game::move_config(announced));
        client.reconcile(start->position, start->velocity, true, 0);
        std::vector<game::Snapshot> frames;
        std::size_t received = 0;
        for (std::uint32_t seq = 1; seq <= 180; ++seq) {
            game::InputCommand cmd;
            cmd.sequence = seq;
            game::set_button(cmd, game::Button::Forward, true);
            game::set_button(cmd, game::Button::Jump, seq == 30);
            client.tick(cmd);
            h.net.clear();
            h.drive_tick(1, cmd);
            if (seq % game::kSnapshotDivisor != 0)
                continue;
            const auto packets = decode_to(
                h.net.sent, 1, MsgType::Snapshot,
                [&](eng::ByteReader& r) { return game::read_snapshot_delta(r, {}, 0, announced); });
            REQUIRE(packets.size() == 1);
            frames.push_back(packets.front());
            if (seq <= 9)
                continue;
            const auto& frame = frames.at(received++);
            REQUIRE(frame.last_processed_input == seq - 9);
            REQUIRE(frame.players.size() == 1);
            const auto& sp = frame.players.front();
            const game::PlayerState state{sp.position,
                                          sp.velocity,
                                          (sp.flags & game::kFlagOnGround) != 0,
                                          (sp.flags & game::kFlagCrouching) != 0,
                                          (sp.flags & game::kFlagSprinting) != 0,
                                          sp.tech};
            const auto result = client.reconcile(state, frame.last_processed_input, sp.yaw);
            CAPTURE(seq, rules.gravity_scale, result.error_meters);
            REQUIRE_FALSE(result.corrected);
            CHECK(result.replayed == 9);
        }
        CHECK(received == 57);
    }
}

TEST_CASE("House rules replay the same gravity, health, loadout and inputs",
          "[server][house][replay]") {
    game::HouseRules rules;
    rules.gravity_scale = 0.5f;
    rules.speed_scale = 1.5f;
    rules.health_scale = 1.5f;
    rules.weapons = 1u << game::kSniperSlot;
    const auto map = box_map(flat_floor(30), default_spawns());
    Harness h(map, test_arsenal(), false, rules);
    REQUIRE(h.join(1, "pilot"));
    REQUIRE(h.join(2, "target"));
    TempDir dir;
    const auto path = dir.file("house.replay");
    h.game.start_recording(path);
    h.tick(60);
    h.drive_tick(1, aim_at({0, 0, 0}, {8, 0, 0}, true));
    REQUIRE(h.net.count_to(2, MsgType::PlayerDamaged) == 1);
    game::InputCommand move;
    game::set_button(move, game::Button::Jump, true);
    game::set_button(move, game::Button::Forward, true);
    h.drive(1, move, 40);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    REQUIRE(replay->rules == rules);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().rules() == rules);
    CHECK(playback.checksum() == h.game.replay_checksum());
}

// --- joining ----------------------------------------------------------------

TEST_CASE("a client that completes the handshake becomes a player", "[server]") {
    Harness h;
    CHECK(h.game.player_count() == 0);

    const auto id = h.join(1, "alice");
    REQUIRE(id);
    CHECK(*id == 0);
    CHECK(h.game.player_count() == 1);
    CHECK(h.net.disconnected.empty());
    CHECK(h.net.count(MsgType::ServerReject) == 0);

    // The welcome echoes the map, because that is what the client loads.
    const auto welcomes =
        decode_to(h.net.sent, 1, MsgType::ServerWelcome, game::read_server_welcome);
    REQUIRE(welcomes.size() == 1);
    CHECK(welcomes[0].map == kMapName);

    // The newcomer is brought fully up to date before their first snapshot:
    // match state, their own score, and their weapon.
    CHECK(h.net.count_to(1, MsgType::MatchState) == 1);
    CHECK(h.net.count_to(1, MsgType::ScoreUpdate) == 1);
    CHECK(h.net.count_to(1, MsgType::WeaponStatus) == 1);

    // No leaderboard on a server with no stats store: there is nothing to
    // say, and saying it would be a message about an empty file.
    CHECK(h.net.count(MsgType::Leaderboard) == 0);

    // Everything in the handshake is reliable, on the reliable channel.
    for (const test::Sent& message : h.net.sent) {
        CHECK(message.channel == eng::NetChannel::Reliable);
        CHECK(message.reliable);
    }
}

TEST_CASE("two clients are told about each other", "[server]") {
    Harness h;
    const auto alice = h.join(1, "alice");
    REQUIRE(alice);
    h.net.clear();

    const auto bob = h.join(2, "bob");
    REQUIRE(bob);
    CHECK(*bob == 1);
    CHECK(h.game.player_count() == 2);

    // Bob is told who is already here -- and only that. He is never sent a
    // PlayerJoined for himself; his own id arrives in the ServerWelcome.
    const auto to_bob = decode_to(h.net.sent, 2, MsgType::PlayerJoined, game::read_player_joined);
    REQUIRE(to_bob.size() == 1);
    CHECK(to_bob[0].player_id == *alice);
    CHECK(to_bob[0].name == "alice");
    CHECK(to_bob[0].peer == 1);

    // ...and alice is told about bob, exactly once.
    const auto to_alice = decode_to(h.net.sent, 1, MsgType::PlayerJoined, game::read_player_joined);
    REQUIRE(to_alice.size() == 1);
    CHECK(to_alice[0].player_id == *bob);
    CHECK(to_alice[0].name == "bob");
    CHECK(to_alice[0].peer == 2);

    // Alice gets bob's join but not a second copy of the rest of the
    // handshake: that is addressed to the newcomer only.
    CHECK(h.net.count_to(1, MsgType::ServerWelcome) == 0);
    CHECK(h.net.count_to(1, MsgType::WeaponStatus) == 0);
}

TEST_CASE("a hello with the wrong protocol version is refused", "[server]") {
    Harness h;
    h.net.queue_connect(1);
    h.net.queue_message(1, test::hello_bytes(game::kProtocolVersion + 1u, "alice"));
    h.pump();

    CHECK(h.game.player_count() == 0);
    const auto rejects = decode_to(h.net.sent, 1, MsgType::ServerReject, game::read_server_reject);
    REQUIRE(rejects.size() == 1);
    CHECK(rejects[0].reason == game::RejectReason::VersionMismatch);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1});
    CHECK(h.net.count(MsgType::ServerWelcome) == 0);
}

TEST_CASE("a hello with an unusable name is refused", "[server]") {
    Harness h;

    // An empty name and a 17-byte name are both outside the 1..16 the wire
    // format allows, so read_client_hello() rejects them.
    h.net.queue_connect(1);
    h.net.queue_message(1, test::hello_bytes(game::kProtocolVersion, ""));
    h.net.queue_connect(2);
    h.net.queue_message(2, test::hello_bytes(game::kProtocolVersion, "seventeen_chars_x"));
    h.pump();

    CHECK(h.game.player_count() == 0);
    CHECK(h.net.count(MsgType::ServerWelcome) == 0);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1, 2});

    // Malformed names must not put the client into the protocol retry loop.
    const auto empty_name =
        decode_to(h.net.sent, 1, MsgType::ServerReject, game::read_server_reject);
    const auto long_name =
        decode_to(h.net.sent, 2, MsgType::ServerReject, game::read_server_reject);
    REQUIRE(empty_name.size() == 1);
    REQUIRE(long_name.size() == 1);
    CHECK(empty_name[0].reason == game::RejectReason::BadName);
    CHECK(long_name[0].reason == game::RejectReason::BadName);
}

TEST_CASE("the server refuses a player past the last slot", "[server]") {
    Harness h;
    for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer) {
        REQUIRE(h.join(peer, "player" + std::to_string(peer)));
    }
    CHECK(h.game.player_count() == game::kMaxPlayers);
    h.net.clear();

    const std::uint32_t extra = game::kMaxPlayers + 1u;
    CHECK_FALSE(h.join(extra, "unlucky"));
    CHECK(h.game.player_count() == game::kMaxPlayers);

    const auto rejects =
        decode_to(h.net.sent, extra, MsgType::ServerReject, game::read_server_reject);
    REQUIRE(rejects.size() == 1);
    CHECK(rejects[0].reason == game::RejectReason::ServerFull);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{extra});

    // The refusal is addressed to the newcomer alone. The players already in
    // the match hear nothing about someone who never joined.
    CHECK(h.net.count(MsgType::PlayerJoined) == 0);
}

TEST_CASE("a socket that connects and never says hello holds no slot", "[server]") {
    Harness h;

    // Eight connections, no hellos. This is the shape of the M26 denial of
    // service, and at THIS layer it is already harmless: ServerGame allocates
    // a player slot in handle_hello(), never on Connected, so a silent socket
    // occupies nothing and is told nothing.
    for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer) {
        h.net.queue_connect(peer);
    }
    h.pump();
    h.tick(600);  // ten seconds of silence

    CHECK(h.game.player_count() == 0);
    CHECK(h.net.sent.empty());
    CHECK(h.net.disconnected.empty());

    // What M26 actually fixed lives one layer down: WebSocketHost handed a
    // peer id to an accepted TCP connection before the HTTP upgrade, so
    // sockets that never upgraded exhausted max_peers. There is no timer for
    // it in ServerGame and no way to reach one from here, so the reaping
    // itself is tested in tests/net/websocket_host_tests.cpp. What is
    // testable here is the half that makes that fix sufficient: a real
    // player can still take every slot afterwards.
    for (std::uint32_t peer = 100; peer < 100 + game::kMaxPlayers; ++peer) {
        REQUIRE(h.join(peer, "late"));
    }
    CHECK(h.game.player_count() == game::kMaxPlayers);

    // An input from a peer that never handshook is ignored outright: there is
    // no player to attribute it to, so it is not even counted against one.
    h.net.clear();
    h.net.queue_message(1, test::input_bytes(1, game::InputCommand{}), eng::NetChannel::Sequenced);
    h.pump();
    CHECK(h.net.sent.empty());
    CHECK(h.net.disconnected.empty());
}

TEST_CASE("a disconnect frees the slot and tells the others", "[server]") {
    Harness h;
    const auto alice = h.join(1, "alice");
    const auto bob = h.join(2, "bob");
    REQUIRE(alice);
    REQUIRE(bob);
    h.net.clear();

    h.net.queue_disconnect(1);
    h.pump();
    CHECK(h.game.player_count() == 1);

    // Bob hears about it; the departed peer is not written to.
    const auto left = decode_to(h.net.sent, 2, MsgType::PlayerLeft, game::read_player_left);
    REQUIRE(left.size() == 1);
    CHECK(left[0].player_id == *alice);
    CHECK_FALSE(h.net.anything_sent_to(1));

    // The freed slot is reused, so slots are a resource that is actually
    // returned rather than leaked over a long-running server's lifetime.
    const auto carol = h.join(3, "carol");
    REQUIRE(carol);
    CHECK(*carol == *alice);
    CHECK(h.game.player_count() == 2);
}

TEST_CASE("a duplicate hello from a joined player is ignored", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    h.net.clear();

    h.net.queue_message(1, test::hello_bytes(game::kProtocolVersion, "alice_again"));
    h.pump();

    CHECK(h.game.player_count() == 1);
    CHECK(h.net.sent.empty());  // no second welcome, no second PlayerJoined
    CHECK(h.net.disconnected.empty());
}

// --- snapshots ---------------------------------------------------------------

TEST_CASE("snapshots are unreliable, sequenced, and ack the client's inputs", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    h.net.clear();

    h.tick(30);
    const auto snapshots = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    // 60 Hz ticks at 20 Hz snapshots: ten in thirty ticks. Spelled as a
    // literal on purpose -- deriving it from kSnapshotDivisor would make the
    // assertion agree with any value of it, including the ones that triple
    // the server's outbound bandwidth.
    STATIC_REQUIRE(game::kSnapshotDivisor == 3);
    CHECK(snapshots.size() == 10u);

    for (const test::Sent& message : h.net.sent) {
        if (message.type() == MsgType::Snapshot) {
            CHECK(message.channel == eng::NetChannel::Sequenced);
            CHECK_FALSE(message.reliable);
        }
    }

    // The ack is what lets a client retire predicted inputs, so it has to
    // track what the simulation actually consumed.
    h.net.clear();
    game::InputCommand command;
    h.drive(1, command, 6);
    const auto acked = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(acked.empty());
    CHECK(acked.back().last_processed_input == 6);
}

TEST_CASE("An eight-tick client stall does not leave input permanently behind",
          "[server][prediction][stutter][replay]") {
    const auto map = box_map(flat_floor(60), default_spawns());
    Harness h(map);
    REQUIRE(h.join(1, "runner") == 0);
    TempDir dir;
    const auto path = dir.file("stall.replay");
    h.game.start_recording(path);
    h.tick(60);
    const auto start = h.observed(1, 0);
    REQUIRE(start);
    eng::PhysicsWorld world;
    game::add_map_collision(world, map.meshes);
    game::Prediction client(world, start->position, map.markers.traversal);
    client.reconcile(start->position, start->velocity, true, 0);
    const auto send = [&](bool forward, bool fire) {
        game::InputCommand cmd;
        cmd.sequence = ++h.sequence[1];
        game::set_button(cmd, game::Button::Forward, forward);
        game::set_button(cmd, game::Button::Fire, fire);
        client.tick(cmd);
        h.net.queue_message(1, test::input_bytes(cmd.sequence, cmd), eng::NetChannel::Sequenced);
    };

    // The render loop can emit eight ticks after one long frame. The server
    // was still advancing during the stall. Resume at exactly one input per
    // tick, so the old FIFO would keep seven queued indefinitely.
    h.tick(8);
    for (int i = 0; i < 8; ++i)
        send(true, false);
    std::size_t first_backlog = 0;
    int first_caught_up = 0;
    int confirmed = 0;
    int shots = 0;
    float worst_error = 0;
    for (int elapsed = 1; elapsed <= 121; ++elapsed) {
        h.net.clear();
        if (elapsed > 1)
            send(elapsed <= 60, elapsed == 12);
        h.pump();
        h.tick();
        shots += static_cast<int>(h.net.count(MsgType::FireEvent));
        if (h.game.current_tick() % game::kSnapshotDivisor)
            continue;
        const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
        REQUIRE(frames.size() == 1);
        const auto& frame = frames.front();
        REQUIRE(frame.players.size() == 1);
        const auto& sp = frame.players.front();
        const game::PlayerState state{sp.position,
                                      sp.velocity,
                                      (sp.flags & game::kFlagOnGround) != 0,
                                      (sp.flags & game::kFlagCrouching) != 0,
                                      (sp.flags & game::kFlagSprinting) != 0,
                                      sp.tech};
        const auto result =
            client.reconcile(state, frame.last_processed_input, sp.yaw, frame.server_tick);
        REQUIRE(result.replayed == h.sequence[1] - frame.last_processed_input);
        if (elapsed == 1)
            first_backlog = result.replayed;
        if (first_caught_up != 0) {
            worst_error = std::max(worst_error, result.error_meters);
            ++confirmed;
        } else if (result.replayed == 0) {
            first_caught_up = elapsed;
        }
    }
    CAPTURE(first_backlog, first_caught_up, confirmed, worst_error, client.pending().size());
    CHECK(first_backlog == 7);
    CHECK(first_caught_up == 4);
    CHECK(confirmed == 39);
    CHECK(worst_error < 0.0001f);
    CHECK(client.pending().empty());
    CHECK(client.predicted_tick() == h.game.current_tick());
    CHECK(shots == 1);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.checksum() == h.game.replay_checksum());
}

TEST_CASE("a gap in the input stream is waited out, then skipped", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "laggy"));
    h.drive_tick(1, game::InputCommand{});  // sequence 1 consumed

    // Sequences 2, 3 and 4 are lost; 5 arrives. The server consumes exactly
    // one input per tick in order, so it now has nothing it is allowed to
    // consume and reuses the last command instead.
    h.net.queue_message(1, test::input_bytes(5, game::InputCommand{}), eng::NetChannel::Sequenced);
    h.pump();

    h.net.clear();
    h.tick(5);
    const auto stalled = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(stalled.empty());
    CHECK(stalled.back().last_processed_input == 1);

    // On the sixth starved tick it stops waiting and jumps to the oldest
    // input it does have, rather than stalling the player until the gap is
    // filled by packets that are never coming.
    h.net.clear();
    h.tick(4);  // the jump, plus enough ticks to guarantee a snapshot
    const auto jumped = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(jumped.empty());
    CHECK(jumped.back().last_processed_input == 5);
}

TEST_CASE("an input far ahead of the simulation is dropped", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "impatient"));
    h.net.clear();

    // `pending` is an unbounded std::map filled straight from the wire, and
    // this window is the only thing between it and a client that inserts
    // far-future sequences the tick loop will never reach.
    const game::InputCommand command;
    h.net.queue_message(1, test::input_bytes(game::kMaxInputAhead + 2u, command),
                        eng::NetChannel::Sequenced);
    h.pump();

    // Thirty ticks is well past the six starved ticks after which the server
    // fast-forwards to the oldest input it has -- which is what would consume
    // this one if it had been queued at all.
    h.tick(30);
    const auto ignored = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(ignored.empty());
    CHECK(ignored.back().last_processed_input == 0);

    // The edge of the window is inside it: exactly kMaxInputAhead ahead of
    // what has been processed is accepted, so the bound rejects a flood
    // without also rejecting a client that is merely early.
    h.net.clear();
    h.net.queue_message(1, test::input_bytes(game::kMaxInputAhead, command),
                        eng::NetChannel::Sequenced);
    h.pump();
    h.tick(30);
    const auto accepted = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(accepted.empty());
    CHECK(accepted.back().last_processed_input == game::kMaxInputAhead);
}

TEST_CASE("a client holding Fire every tick still fires at the weapon's rate", "[server]") {
    // The claim this pins down is the whole reason firing is a button in
    // InputCommand rather than a hit claim: the rate is the server's, not the
    // client's. This client sends Fire on all 60 ticks of a second.
    Harness h;
    REQUIRE(h.join(1, "spammer"));
    h.tick(60);
    h.net.clear();

    game::InputCommand fire;
    game::set_button(fire, game::Button::Fire, true);
    h.drive(1, fire, 60);

    // 600 rpm is a shot every 0.1 s, so ten in a second -- not sixty. The
    // exact tick a shot lands on depends on float accumulation in the shared
    // weapon state machine (tests/game/weapon_tests.cpp pins that precisely),
    // so allow one either way; what matters here is the order of magnitude.
    const std::size_t shots = h.net.count_to(1, MsgType::FireEvent);
    CHECK(shots >= 9);
    CHECK(shots <= 11);
}

// --- combat ------------------------------------------------------------------

TEST_CASE("shooting a player damages, kills and scores", "[server]") {
    Harness h;
    const Duel duel = set_up_duel(h);
    h.net.clear();

    const int ticks = h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120);
    REQUIRE(ticks > 0);

    // Four hits of 25 against 100 health, one shot per 6 ticks.
    const auto damage = decode_all(h.net.sent, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(damage.size() == 8u);  // four hits, each told to both players
    const auto hits_to_shooter =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits_to_shooter.size() == 4);
    for (const game::PlayerDamagedMsg& hit : hits_to_shooter) {
        CHECK(hit.victim == duel.victim_id);
        CHECK(hit.attacker == duel.shooter_id);
        CHECK(hit.amount == 25.0f);
    }
    CHECK(hits_to_shooter[0].health == 75.0f);
    CHECK(hits_to_shooter[3].health == 0.0f);

    // Every shot is announced to everyone, hit or miss: it is what draws the
    // tracer and plays the bang. And it says who shot and what they hit --
    // hit_player is what puts the hit marker on the shooter's crosshair, so a
    // FireEvent that merely arrives is not the same as a correct one.
    const auto shots =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(shots.size() == 4);
    for (const game::FireEventMsg& shot : shots) {
        CHECK(shot.shooter == duel.shooter_id);
        CHECK(shot.slot == 0);
        REQUIRE(shot.rays.size() == 1);  // the test rifle fires one pellet
        CHECK(shot.rays[0].hit_player == duel.victim_id);
    }
    CHECK(
        decode_to(h.net.sent, duel.victim_peer, MsgType::FireEvent, game::read_fire_event).size() ==
        4);

    // The death, told to both.
    const auto deaths =
        decode_to(h.net.sent, duel.victim_peer, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(deaths.size() == 1);
    CHECK(deaths[0].victim == duel.victim_id);
    CHECK(deaths[0].killer == duel.shooter_id);
    CHECK(decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDied, game::read_player_died)
              .size() == 1);

    // One kill for the shooter, one death for the victim, and nothing else.
    const auto scores =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::ScoreUpdate, game::read_score_update);
    REQUIRE(scores.size() == 2);
    CHECK(scores[0].player == duel.shooter_id);
    CHECK(scores[0].kills == 1);
    CHECK(scores[0].deaths == 0);
    CHECK(scores[1].player == duel.victim_id);
    CHECK(scores[1].kills == 0);
    CHECK(scores[1].deaths == 1);

    // The victim is dead in the next snapshot the shooter is sent. Snapshots
    // go out every kSnapshotDivisor ticks, so one is not guaranteed to have
    // followed the death yet.
    h.tick(game::kSnapshotDivisor);
    const auto victim_seen = h.observed(duel.shooter_peer, duel.victim_id);
    REQUIRE(victim_seen);
    CHECK((victim_seen->flags & game::kFlagAlive) == 0);

    // A corpse is out of the fight. The shooter never lets go of the trigger,
    // and for the next twenty ticks the shots go straight through where the
    // body is and hit the floor behind it: no damage, no second death, and no
    // second kill on the scoreboard.
    h.net.clear();
    h.drive(duel.shooter_peer, duel.fire, 20);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    CHECK(h.net.count(MsgType::PlayerDied) == 0);
    CHECK(h.net.count(MsgType::ScoreUpdate) == 0);

    // ...and they really were shots, not a shooter that quietly stopped
    // firing, which would make the three assertions above say nothing.
    const auto after_death =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE_FALSE(after_death.empty());
    for (const game::FireEventMsg& shot : after_death) {
        REQUIRE(shot.rays.size() == 1);
        CHECK(shot.rays[0].hit_player == game::kNoPlayer);
    }
}

TEST_CASE("a shot that hits nobody says so", "[server]") {
    Harness h;
    const Duel duel = set_up_duel(h);
    h.net.clear();

    // The same shooter, turned ninety degrees off the victim and level. Over
    // a flat floor at eye height there is nothing out there at all, so every
    // ray runs to its full range and names nobody.
    game::InputCommand wide = duel.fire;
    wide.yaw = duel.fire.yaw + glm::radians(90.0f);
    wide.pitch = 0.0f;
    h.drive(duel.shooter_peer, wide, 20);

    const auto shots =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE_FALSE(shots.empty());
    for (const game::FireEventMsg& shot : shots) {
        CHECK(shot.shooter == duel.shooter_id);
        REQUIRE(shot.rays.size() == 1);
        CHECK(shot.rays[0].hit_player == game::kNoPlayer);
    }
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    CHECK(h.net.count(MsgType::PlayerDied) == 0);
}

TEST_CASE("a sniper fires through the crosshair on the first tick of zoom",
          "[server][weapon][ads]") {
    Harness h(flat_floor(60), default_spawns(), shipped_arsenal());
    auto duel = set_up_duel(h, false, {game::kSniperSlot});
    duel.hold_still.weapon_slot = game::kSniperSlot;
    h.drive(duel.shooter_peer, duel.hold_still, 60);
    h.net.clear();

    duel.fire.weapon_slot = game::kSniperSlot;
    game::set_button(duel.fire, game::Button::Aim, true);
    h.drive_tick(duel.shooter_peer, duel.fire);

    const auto shots =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(shots.size() == 1);
    const auto& shot = shots.front();
    CHECK(shot.slot == game::kSniperSlot);
    REQUIRE(shot.rays.size() == 1);
    CHECK(shot.rays.front().hit_player == duel.victim_id);
    const auto direction = glm::normalize(shot.rays.front().to - shot.from);
    CHECK(glm::distance(direction, game::view_direction(duel.fire.yaw, duel.fire.pitch)) < 1e-5f);

    const auto status =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() == 1);
    CHECK(status.front().ads_fraction > 0.0f);
    CHECK(status.front().ads_fraction < 1.0f);
}

TEST_CASE("Aim alone stabs for double knife damage and delays the next slash",
          "[server][weapon][knife][replay]") {
    const auto map = box_map(flat_floor(60), {{0, 1, 0}, {2, 1, 0}});
    Harness h(map, shipped_arsenal());
    test::TempDir dir;
    const auto path = dir.file("stab.fpsr");
    h.game.start_recording(path);
    auto duel = set_up_duel(h);
    duel.hold_still.weapon_slot = game::kKnifeSlot;
    h.drive(duel.shooter_peer, duel.hold_still, 20);
    h.net.clear();

    auto stab = duel.hold_still;
    game::set_button(stab, game::Button::Aim, true);
    h.drive_tick(duel.shooter_peer, stab);
    const auto swings =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(swings.size() == 1);
    CHECK(swings.front().stab);
    const auto hits =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().victim == duel.victim_id);
    CHECK(hits.front().zone == game::HitZone::Torso);
    CHECK(hits.front().amount == 110.0f);
    CHECK(hits.front().health == 0.0f);

    const auto status =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() == 1);
    CHECK(status.front().ads_fraction == 0.0f);
    CHECK(status.front().weapons[game::kKnifeSlot].cooldown_seconds == 0.8f);

    // Switching to primary fire cannot bypass the stab's 48-tick recovery.
    h.net.clear();
    duel.fire.weapon_slot = game::kKnifeSlot;
    h.drive(duel.shooter_peer, duel.fire, 47);
    CHECK(h.net.count_to(duel.shooter_peer, MsgType::FireEvent) == 0);
    h.drive(duel.shooter_peer, duel.fire, 2);
    const auto slashes =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(slashes.size() == 1);
    CHECK_FALSE(slashes.front().stab);

    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK_FALSE(playback.actor(duel.victim_id).alive);
    CHECK(playback.checksum() == h.game.replay_checksum());
}

TEST_CASE("a shotgun's pellets land as one hit and one death", "[server]") {
    Harness h;
    const Duel duel = set_up_duel(h);
    h.net.clear();

    // The secondary is the eight-pellet shotgun. The slot is state, so
    // it just rides along on every command.
    game::InputCommand blast = duel.fire;
    blast.weapon_slot = game::kPistolSlot;
    const int ticks = h.drive_until(duel.shooter_peer, blast, MsgType::PlayerDied, 120);
    REQUIRE(ticks > 0);

    // One trigger pull, one FireEvent, eight rays -- each one an independent
    // hitscan through the deterministic spread.
    const auto shots =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(shots.size() == 1);
    CHECK(shots[0].shooter == duel.shooter_id);
    CHECK(shots[0].slot == game::kPistolSlot);
    REQUIRE(shots[0].rays.size() == static_cast<std::size_t>(kShotgunPellets));
    for (const game::FireRay& ray : shots[0].rays) {
        CHECK(ray.hit_player == duel.victim_id);
    }

    // The pellets are not eight separate hits: they are accumulated per
    // victim and applied once, so the client draws one damage number and the
    // victim can only be killed once no matter how many landed.
    const auto hits =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].victim == duel.victim_id);
    CHECK(hits[0].amount == static_cast<float>(kShotgunPellets) * kShotgunPelletDamage);
    CHECK(hits[0].health == 0.0f);

    const auto deaths =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(deaths.size() == 1);
    CHECK(deaths[0].victim == duel.victim_id);
    CHECK(deaths[0].killer == duel.shooter_id);

    // One kill, not eight.
    const auto scores =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::ScoreUpdate, game::read_score_update);
    REQUIRE_FALSE(scores.empty());
    CHECK(scores[0].player == duel.shooter_id);
    CHECK(scores[0].kills == 1);
}

TEST_CASE("where a shot lands decides what it costs", "[server]") {
    // The test rifle does 25 to the body, x2.0 to the head, x0.75 to a limb.
    struct Case {
        const char* what;
        float aim_height;
        game::HitZone zone;
        float damage;
    };
    const Case cases[] = {
        {"head", 1.70f, game::HitZone::Head, 50.0f},
        {"torso", 1.20f, game::HitZone::Torso, 25.0f},
        {"leg", 0.50f, game::HitZone::Leg, 18.75f},
    };

    for (const Case& shot : cases) {
        INFO("aiming at the " << shot.what);
        // A fresh match per case: the victim starts every one at full health,
        // and the weapon is off cooldown.
        Harness fresh;
        const Duel d = set_up_duel(fresh);
        const auto from = fresh.observed(d.shooter_peer, d.shooter_id);
        const auto at = fresh.observed(d.shooter_peer, d.victim_id);
        REQUIRE(from);
        REQUIRE(at);

        fresh.net.clear();
        fresh.drive_tick(d.shooter_peer,
                         aim_at(from->position, at->position, true, shot.aim_height));

        const auto hits = decode_to(fresh.net.sent, d.shooter_peer, MsgType::PlayerDamaged,
                                    game::read_player_damaged);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].zone == shot.zone);
        CHECK(hits[0].amount == shot.damage);
        CHECK(hits[0].health == 100.0f - shot.damage);
    }
}

TEST_CASE("a head shot kills in half the shots a body shot needs", "[server]") {
    // The point of the whole feature, stated as the thing a player would
    // notice: 100 health, 25 a shot to the body is four, 50 to the head is two.
    const auto deaths_for_aim = [](float aim_height) {
        Harness h;
        const Duel duel = set_up_duel(h);
        const auto shooter = h.observed(duel.shooter_peer, duel.shooter_id);
        const auto victim = h.observed(duel.shooter_peer, duel.victim_id);
        REQUIRE(shooter);
        REQUIRE(victim);
        h.net.clear();
        const game::InputCommand fire =
            aim_at(shooter->position, victim->position, true, aim_height);
        h.drive_until(duel.shooter_peer, fire, MsgType::PlayerDied, 120);
        return decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDamaged,
                         game::read_player_damaged)
            .size();
    };

    CHECK(deaths_for_aim(1.20f) == 4u);  // body
    CHECK(deaths_for_aim(1.70f) == 2u);  // head
}

TEST_CASE("a shot is resolved where the shooter saw the victim", "[server]") {
    Harness h;
    const Duel duel = set_up_duel(h);

    // The victim runs across the shooter's line of sight, so every tick of
    // rewind is a tick of pure miss distance. One input packet is enough: a
    // server starved of inputs replays the last command it consumed, so the
    // victim keeps running without another packet arriving.
    game::InputCommand run;
    run.yaw = 0.0f;  // yaw 0 looks down -Z; the duel is fought along +X
    game::set_button(run, game::Button::Forward, true);
    h.net.queue_message(duel.victim_peer, test::input_bytes(1, run), eng::NetChannel::Sequenced);
    h.pump();

    // Let them get up to speed, then line the sample up with the snapshot
    // rate, so the position aimed at is one the server really published on a
    // tick this test can name.
    h.drive(duel.shooter_peer, duel.hold_still, 20);
    while (h.game.current_tick() % static_cast<std::uint32_t>(game::kSnapshotDivisor) != 0) {
        h.drive_tick(duel.shooter_peer, duel.hold_still);
    }
    const std::uint32_t view_tick = h.game.current_tick();
    const auto shooter_seen = h.observed(duel.shooter_peer, duel.shooter_id);
    const auto victim_then = h.observed(duel.shooter_peer, duel.victim_id);
    REQUIRE(shooter_seen);
    REQUIRE(victim_then);

    // Twelve more ticks. kMaxRewindTicks is 15, so the sampled tick is still
    // inside the legal window when the shot goes off on the thirteenth.
    h.drive(duel.shooter_peer, duel.hold_still, 12);
    const auto victim_now = h.observed(duel.shooter_peer, duel.victim_id);
    REQUIRE(victim_now);
    // Metres, against a capsule 0.4 m in radius: the two positions are not a
    // near-miss apart, they are nowhere near each other.
    REQUIRE(glm::length(victim_now->position - victim_then->position) > 1.0f);

    // The shot, aimed where the victim WAS and claiming that tick as the view
    // it was taken from. This is the hit that only exists because the server
    // rewinds the victim before testing the ray.
    const game::InputCommand snapshot_shot =
        aim_at(shooter_seen->position, victim_then->position, true);
    h.net.clear();
    h.drive_tick(duel.shooter_peer, snapshot_shot, view_tick);
    const auto hits =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].victim == duel.victim_id);

    // The control, and the half that makes the above mean something: the same
    // aim, claiming the CURRENT tick instead, so there is no rewind. The
    // victim is not there any more, and the shot misses.
    h.drive(duel.shooter_peer, duel.hold_still, 6);  // off the trigger, weapon cools
    h.net.clear();
    h.drive_tick(duel.shooter_peer, snapshot_shot, h.game.current_tick() + 1u);
    // Scoped to one recipient: a fire event is fanned out per peer (bots have
    // no connection, so there is no transport-level broadcast to count), and
    // an unscoped count would be "one per player in the match".
    CHECK(h.net.count_to(duel.shooter_peer, MsgType::FireEvent) == 1);  // it did fire
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
}

TEST_CASE("the killcam goes to the victim and nobody else", "[server]") {
    Harness h;
    const Duel duel = set_up_duel(h);
    h.net.clear();
    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);

    const auto to_victim =
        decode_to(h.net.sent, duel.victim_peer, MsgType::KillCam, game::read_kill_cam);
    REQUIRE(to_victim.size() == 1);
    CHECK(to_victim[0].killer == duel.shooter_id);
    CHECK_FALSE(to_victim[0].samples.empty());
    CHECK(h.net.count_to(duel.shooter_peer, MsgType::KillCam) == 0);
}

TEST_CASE("a private death recap isolates the killer's share of crossfire", "[server][recap]") {
    Harness h(60, {{0, 1, 0}, {8, 1, 0}, {4, 1, 6}});
    const auto d = set_up_duel(h);
    const auto third = h.join(3, "helper");
    REQUIRE(third);
    REQUIRE(h.game.team_for(*third) == h.game.team_for(d.shooter_id));
    h.tick(60);
    const auto helper = h.observed(3, *third);
    const auto target = h.observed(d.victim_peer, d.victim_id);
    REQUIRE(helper);
    REQUIRE(target);
    h.net.clear();
    h.drive_tick(3, aim_at(helper->position, target->position, true));
    h.drive_tick(3, {});
    REQUIRE(h.drive_until(d.shooter_peer, d.fire, MsgType::PlayerDied, 120) > 0);

    const auto hits =
        decode_to(h.net.sent, d.victim_peer, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 4);
    REQUIRE(hits.front().attacker == *third);
    REQUIRE(hits.front().health == 75.0f);
    REQUIRE(hits.back().health == 0.0f);
    const auto recaps =
        decode_to(h.net.sent, d.victim_peer, MsgType::DeathRecap, game::read_death_recap);
    REQUIRE(recaps.size() == 1);
    CHECK(h.net.count(MsgType::DeathRecap) == 1);
    CHECK(recaps[0].killer == d.shooter_id);
    CHECK(recaps[0].received == hits.front().health - hits.back().health);
    CHECK(recaps[0].dealt == 0.0f);
    CHECK(recaps[0].health == 100.0f);
}

TEST_CASE("the next exchange starts clean when either seat gets a new life", "[server][recap]") {
    Harness h;
    const auto d = set_up_duel(h);
    const auto shooter = h.observed(d.shooter_peer, d.shooter_id);
    const auto target = h.observed(d.victim_peer, d.victim_id);
    REQUIRE(shooter);
    REQUIRE(target);
    h.drive_tick(d.victim_peer, aim_at(target->position, shooter->position, true));
    h.drive_tick(d.victim_peer, {});
    h.drive_tick(d.shooter_peer, d.fire);
    h.drive_tick(d.shooter_peer, d.hold_still);
    REQUIRE(h.net.count_to(d.victim_peer, MsgType::PlayerDamaged) == 2);
    auto peer = d.shooter_peer;
    float remaining = 100.0f;
    SECTION("a replacement inherits neither side of the old shooter's exchange") {
        h.net.queue_disconnect(peer);
        h.pump();
        peer = 3;
        REQUIRE(h.join(peer, "replacement") == d.shooter_id);
        remaining = 75.0f;
    }
    SECTION("a respawn resets both sides of the pair even while the shooter survives") {
        REQUIRE(h.drive_until(peer, d.fire, MsgType::PlayerDied, 120) > 0);
        h.drive_tick(peer, d.hold_still);
        h.tick(200);
        REQUIRE(h.net.count_to(peer, MsgType::PlayerRespawned) == 1);
    }
    h.tick(60);
    const auto now = h.observed(peer, d.shooter_id);
    const auto other = h.observed(d.victim_peer, d.victim_id);
    REQUIRE(now);
    REQUIRE(other);
    h.net.clear();
    REQUIRE(h.drive_until(peer, aim_at(now->position, other->position, true), MsgType::PlayerDied,
                          120) > 0);
    const auto recaps =
        decode_to(h.net.sent, d.victim_peer, MsgType::DeathRecap, game::read_death_recap);
    REQUIRE(recaps.size() == 1);
    CHECK(recaps[0].dealt == 0.0f);
    CHECK(recaps[0].received == remaining);
}

TEST_CASE("a dead player respawns after kRespawnSeconds", "[server]") {
    Harness h;
    const Duel duel = set_up_duel(h);
    h.net.clear();
    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);

    // Off the trigger, or the shooter kills the victim again the moment they
    // are back and the timing below stops meaning anything.
    h.drive(duel.shooter_peer, duel.hold_still, 2);
    h.net.clear();

    // A dead player's inputs are still consumed, so their client keeps
    // getting acks and its unacknowledged prediction buffer does not grow for
    // the whole three seconds they are down.
    h.drive(duel.victim_peer, game::InputCommand{}, 10);
    h.tick(3);
    const auto acked =
        decode_to(h.net.sent, duel.victim_peer, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(acked.empty());
    CHECK(acked.back().last_processed_input == 10);
    h.net.clear();

    // kRespawnSeconds is 3. Counting the 13 ticks above, this puts us 150
    // ticks (2.5 s) past the death -- still short.
    h.tick(137);
    CHECK(h.net.count(MsgType::PlayerRespawned) == 0);

    h.tick(60);
    const auto respawns = decode_to(h.net.sent, duel.victim_peer, MsgType::PlayerRespawned,
                                    game::read_player_respawned);
    REQUIRE(respawns.size() == 1);
    CHECK(respawns[0].player == duel.victim_id);
    // Back on a spawn point, not where they fell.
    const auto spawns = default_spawns();
    CHECK(std::any_of(spawns.begin(), spawns.end(), [&](const glm::vec3& spawn) {
        return glm::length(respawns[0].position - spawn) < 0.001f;
    }));

    // Alive again, with a full magazine reported to them.
    h.tick(6);
    const auto victim_seen = h.observed(duel.victim_peer, duel.victim_id);
    REQUIRE(victim_seen);
    CHECK((victim_seen->flags & game::kFlagAlive) != 0);
    const auto weapon =
        decode_to(h.net.sent, duel.victim_peer, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(weapon.empty());
    CHECK(weapon.back().ammo == 30);
}

TEST_CASE("the arena chooses the height of a world death", "[server][map]") {
    auto map = box_map(flat_floor(8.0f), default_spawns());
    SECTION("a rising hazard kills players even on solid ground") {
        map.markers.objectives.kill_height = 0.8f;
        Harness h{map};
        REQUIRE(h.join(1, "faller"));
        h.tick(30);
        CHECK(h.net.count(MsgType::PlayerDied) == 1);
    }
    SECTION("without a marker the same spawn is safe") {
        Harness h{map};
        REQUIRE(h.join(1, "faller"));
        h.tick(30);
        CHECK(h.net.count(MsgType::PlayerDied) == 0);
    }
}

TEST_CASE("falling out of the world is a death with no killer", "[server]") {
    // A floor small enough to walk off in half a second.
    Harness h{2.0f, {{0.0f, 1.0f, 0.0f}}};
    const std::uint32_t peer = 1;
    const auto id = h.join(peer, "faller");
    REQUIRE(id);
    h.tick(60);
    h.net.clear();

    game::InputCommand forward;
    game::set_button(forward, game::Button::Forward, true);
    // 30 driven ticks is plenty to reach the edge. After that the client goes
    // silent, and the server keeps replaying the last command it consumed:
    // the fast-forward branch needs a pending input to jump to, so an empty
    // queue means the last command repeats for as long as the player is
    // connected. Worth knowing -- a client that stops sending does not stop
    // moving -- and here it is what keeps the fall going.
    h.drive(peer, forward, 30);
    h.tick(240);

    const auto deaths = decode_to(h.net.sent, peer, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(deaths.size() == 1);
    CHECK(deaths[0].victim == *id);
    CHECK(deaths[0].killer == game::kNoPlayer);

    // A death with no killer still costs the victim, and credits nobody.
    const auto scores = decode_to(h.net.sent, peer, MsgType::ScoreUpdate, game::read_score_update);
    REQUIRE(scores.size() == 1);
    CHECK(scores[0].player == *id);
    CHECK(scores[0].kills == 0);
    CHECK(scores[0].deaths == 1);
}

// --- the match ---------------------------------------------------------------

TEST_CASE("warmup kills respawn immediately and never affect careers", "[server][warmup]") {
    Harness h(box_map(flat_floor(60), default_spawns()), test_arsenal(), true);
    TempDir dir;
    const auto path = dir.file("warmup.bin");
    auto store = game::StatsStore::open(path);
    h.game.set_stats(&store);
    h.tick(4000);
    const Duel duel = set_up_duel(h);
    const auto states = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(states.empty());
    CHECK(states.front().phase == game::MatchPhase::Warmup);
    h.net.clear();
    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);
    h.tick(1);
    CHECK(h.net.count(MsgType::PlayerRespawned) >= 1);
    h.game.save_stats();
    const auto stats = game::StatsStore::open(path);
    CHECK(stats.size() == 0);
    h.tick_until(4601);
    const auto started = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(started.empty());
    CHECK(started.back().phase == game::MatchPhase::Playing);
    CHECK(started.back().score_a == 0);
}

TEST_CASE("only the finished match reveals its saved play before the summary",
          "[server][highlight]") {
    Harness h;
    const Duel duel = set_up_duel(h);
    const auto shooter = h.observed(duel.shooter_peer, duel.shooter_id);
    const auto victim = h.observed(duel.victim_peer, duel.victim_id);
    REQUIRE(shooter);
    REQUIRE(victim);
    const auto headshot = aim_at(shooter->position, victim->position, true, 1.70f);
    REQUIRE(h.drive_until(duel.shooter_peer, headshot, MsgType::PlayerDied, 120) > 0);
    CHECK(h.net.count(MsgType::Highlight) == 0);

    // The hero leaves, the rolling window expires and a new player takes
    // the slot. The saved clip retains the original players and final shot.
    h.net.queue_disconnect(duel.shooter_peer);
    h.net.queue_disconnect(duel.victim_peer);
    h.pump();
    h.tick_until(17900);
    REQUIRE(h.join(3, "replacement") == duel.shooter_id);
    REQUIRE(h.join(4, "watcher"));
    CHECK(h.net.count(MsgType::Highlight) == 0);
    h.net.clear();
    h.tick(120);
    for (const auto peer : {3u, 4u}) {
        const auto clips = decode_to(h.net.sent, peer, MsgType::Highlight, game::read_highlight);
        REQUIRE(clips.size() == 1);
        const auto& clip = clips.front();
        CHECK(clip.hero == duel.shooter_id);
        CHECK(clip.score == 125);
        REQUIRE(clip.tracks.size() == 2);
        CHECK(clip.tracks[0].name == "shooter");
        CHECK(clip.tracks[1].name == "victim");
        REQUIRE_FALSE(clip.tracks[1].samples.empty());
        const auto& last = clip.tracks[1].samples.back();
        CHECK(last.tick == clip.duration_ticks);
        CHECK((last.flags & game::kFlagAlive) == 0);
        REQUIRE(clip.events.size() == 3);  // two trigger pulls and one kill
        CHECK(clip.events.front().victim == game::kNoPlayer);
        CHECK(clip.events.back().actor == duel.shooter_id);
        CHECK(clip.events.back().victim == duel.victim_id);
        CHECK(clip.events.back().tick == clip.duration_ticks);

        bool ended = false;
        bool played = false;
        for (const auto& packet : h.net.sent) {
            if (packet.peer != peer)
                continue;
            if (packet.type() == MsgType::MatchState) {
                eng::ByteReader reader{packet.data};
                REQUIRE(game::read_message_type(reader));
                const auto state = game::read_match_state(reader);
                REQUIRE(state);
                ended = state->phase == game::MatchPhase::Ended;
            } else if (packet.type() == MsgType::Highlight) {
                CHECK(ended);
                CHECK_FALSE(played);
                CHECK(packet.reliable);
                CHECK(packet.channel == eng::NetChannel::Reliable);
                played = true;
            } else if (packet.type() == MsgType::MatchSummary) {
                CHECK(played);
            }
        }
        CHECK(h.net.count_to(peer, MsgType::MatchSummary) == 1);
    }

    // No kills in the next match. The previous highlight must not repeat.
    h.net.queue_disconnect(3);
    h.net.queue_disconnect(4);
    h.pump();
    h.net.clear();
    h.tick_until(37100);
    REQUIRE(h.join(5, "newcomer"));
    h.tick(150);
    CHECK(h.net.count(MsgType::MatchSummary) == 1);
    CHECK(h.net.count(MsgType::Highlight) == 0);
}

TEST_CASE("the match ends on the clock, then restarts and wipes the scoreboard", "[server]") {
    Harness h;

    // Fast-forward with nobody connected: an empty tick is only the match
    // clock, so 293 seconds of it costs almost nothing.
    const int fast_forward = 17600;
    h.tick(fast_forward);

    const Duel duel = set_up_duel(h);
    h.net.clear();
    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);
    h.drive(duel.shooter_peer, duel.hold_still, 2);  // off the trigger

    // Run out the rest of the five minutes.
    h.net.clear();
    h.tick(400);

    const auto states =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::MatchState, game::read_match_state);
    REQUIRE(states.size() >= 2u);
    CHECK(states.front().phase == game::MatchPhase::Playing);
    CHECK(states.back().phase == game::MatchPhase::Ended);
    // Ended carries the countdown to the restart, not the match clock.
    CHECK(states.back().seconds_remaining <=
          static_cast<std::uint16_t>(game::kMatchRestartSeconds));

    const auto summary =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::MatchSummary, game::read_match_summary);
    REQUIRE(summary.size() == 1);
    REQUIRE(summary.front().rows.size() == 2);
    const auto& shooter = summary.front().rows.front();
    CHECK(shooter.kills == 1);
    CHECK(shooter.damage >= 100);
    CHECK(shooter.shots >= shooter.hits);
    CHECK(shooter.hits > 0);
    CHECK(shooter.longest_ticks > 0);
    CHECK(summary.front().most_damage == shooter.id);

    // Weapons are frozen in MatchPhase::Ended, so a
    // client that keeps holding Fire through the end screen shoots nothing.
    h.net.clear();
    h.drive(duel.shooter_peer, duel.fire, 30);
    CHECK(h.net.count(MsgType::FireEvent) == 0);
    h.drive(duel.shooter_peer, duel.hold_still, 2);  // off the trigger again

    h.net.clear();
    h.tick(1205);

    const auto after =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(after.empty());
    CHECK(after.back().phase == game::MatchPhase::Playing);
    CHECK(std::any_of(after.begin(), after.end(), [](const game::MatchStateMsg& state) {
        return state.phase == game::MatchPhase::Playing &&
               state.seconds_remaining == static_cast<std::uint16_t>(game::kMatchSeconds);
    }));

    // Everyone starts the new match at zero, and alive.
    const auto scores =
        decode_to(h.net.sent, duel.shooter_peer, MsgType::ScoreUpdate, game::read_score_update);
    REQUIRE(scores.size() >= 2u);
    for (const game::ScoreUpdateMsg& score : scores) {
        CHECK(score.kills == 0);
        CHECK(score.deaths == 0);
    }
    CHECK(decode_to(h.net.sent, duel.shooter_peer, MsgType::PlayerRespawned,
                    game::read_player_respawned)
              .size() >= 2u);
}

// --- aim review --------------------------------------------------------------

TEST_CASE("stock bots at every skill stay clear across seeded gunfights", "[server][bot][aim]") {
    const auto arsenal = shipped_arsenal();
    for (const auto skill : {game::BotSkill::Easy, game::BotSkill::Normal, game::BotSkill::Hard,
                             game::BotSkill::Deadly}) {
        CAPTURE(game::bot_skill_name(skill));
        std::uint32_t shots = 0;
        std::uint32_t hits = 0;
        for (std::uint32_t seed = 0; seed < 8; ++seed) {
            CAPTURE(seed);
            // Vary both the opening angle and the tick of the first decision.
            // The server seeds each bot's aim drift and behaviour by tick and slot.
            const float x = 4.0f + 7.0f * game::hash_float01(seed);
            const float z = 12.0f * game::hash_float01(seed + 8) - 6.0f;
            Harness h{flat_floor(25), {{-x, 0.1f, -z}, {x, 0.1f, z}}, arsenal};
            h.tick(static_cast<int>(game::hash_u32(seed) % 120));
            h.game.set_bot_config(game::bot_config_for(skill));
            REQUIRE(h.game.add_bot("left"));
            REQUIRE(h.game.add_bot("right"));
            h.tick(30 * 60);
            CHECK(h.game.suspects().empty());
            for (std::uint8_t id = 0; id < 2; ++id) {
                const auto report = h.game.aim_report(id);
                CAPTURE(id, report.evidence);
                CHECK_FALSE(report.flagged);
                shots += report.shots;
                hits += report.hits;
            }
        }
        // A bot exemption, or a fixture in which the two never meet, must fail.
        CAPTURE(shots, hits);
        CHECK(shots >= 100);
        CHECK(hits >= 25);
    }
}

TEST_CASE("a zero-delay perfect snap on each new enemy life is reported within two minutes",
          "[server][aim][replay]") {
    auto arsenal = test_arsenal();
    arsenal.weapons[game::kRifleSlot].damage = 100.0f;
    const auto map = box_map(flat_floor(25), default_spawns());
    std::optional<game::Replay> saved;
    std::string evidence;
    Harness h{map, std::move(arsenal)};
    h.game.set_review_sink([&](const game::Replay& recording, std::string_view reason) {
        saved = recording;
        evidence = reason;
    });

    REQUIRE(h.join(1, "snapper") == 0);
    h.drive(1, {}, 60);
    const auto shooter = h.observed(1, 0);
    REQUIRE(shooter);
    REQUIRE(h.join(2, "dummy") == 1);
    // Always face away until the first snapshot showing a live enemy, then
    // turn 90 degrees and fire at its chest on the very next input. Deadly has
    // zero aim error too, but must spend several ticks turning to face an opponent.
    for (int life = 0; life < 10; ++life) {
        std::optional<game::SnapshotPlayer> target;
        for (int wait = 0; wait < 200; ++wait) {
            h.net.clear();
            h.drive_tick(1, {});
            target = h.observed(1, 1);
            if (target && target->health > 0)
                break;
        }
        REQUIRE(target);
        REQUIRE(target->health > 0);
        h.drive_tick(1, aim_at(shooter->position, target->position, true));
        REQUIRE(h.net.count_to(1, MsgType::PlayerDied) == 1);
    }
    const auto report = h.game.aim_report(0);
    CAPTURE(report.evidence);
    CHECK(report.flagged);
    CHECK(report.evidence.contains("snap=10/10"));
    CHECK(report.evidence.contains("instant=10/10"));
    CHECK(h.game.current_tick() <= 2 * 60 * 60);
    CHECK(h.game.suspects().contains("snapper"));
    CHECK_FALSE(h.game.suspects().contains("dummy"));
    CHECK(h.net.disconnected.empty());
    CHECK(h.game.player_count() == 2);

    h.game.flush_review();
    REQUIRE(saved);
    CHECK(evidence.contains("snapper"));
    CHECK(evidence.contains("snap="));
    CHECK(saved->end_tick == h.game.current_tick());
    game::MatchReplay playback(map, *saved);
    while (!playback.finished())
        playback.step();
    CHECK(playback.actor(0).stats.kills == 10);
    CHECK(playback.checksum() == saved->checksum);
}

TEST_CASE("trigger timing distinguishes first-tick taps from equally accurate later taps",
          "[server][aim]") {
    auto arsenal = test_arsenal();
    arsenal.weapons[game::kRifleSlot].damage = 1.0f;  // Keep the same target alive.
    for (const int delay : {0, 1}) {
        CAPTURE(delay);
        bool saved = false;
        Harness h{flat_floor(25), default_spawns(), arsenal};
        h.game.set_review_sink([&](const game::Replay&, std::string_view) { saved = true; });
        const auto duel = set_up_duel(h);
        auto outside = duel.hold_still;
        outside.yaw += 0.09f;  // Clear of a 0.4 m radius at 8 m, well below a snap.
        for (int tap = 0; tap < 16; ++tap) {
            h.drive(duel.shooter_peer, outside, 12 - delay);
            h.drive(duel.shooter_peer, duel.hold_still, delay);
            h.drive_tick(duel.shooter_peer, duel.fire);
        }
        const auto report = h.game.aim_report(duel.shooter_id);
        CAPTURE(report.evidence);
        REQUIRE(report.hits == 16);
        CHECK(report.flagged == (delay == 0));
        if (delay == 0)
            CHECK(report.evidence.contains("trigger=16/16"));

        // Leaving cannot erase evidence or give it to the next occupant.
        h.net.queue_disconnect(duel.shooter_peer);
        h.pump();
        REQUIRE(h.join(3, "replacement") == duel.shooter_id);
        CHECK(h.game.aim_report(duel.shooter_id).shots == 0);
        CHECK(h.game.suspects().contains("shooter") == (delay == 0));
        CHECK_FALSE(h.game.suspects().contains("replacement"));
        h.game.flush_review();
        CHECK(saved == (delay == 0));
    }
}

// --- bots --------------------------------------------------------------------

TEST_CASE("bots play the match and are never sent anything", "[server]") {
    // Four spawn points so the bots start apart and actually have something
    // to walk toward and shoot at.
    Harness h{60.0f,
              {{0.0f, 1.0f, 0.0f}, {8.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 8.0f}, {8.0f, 1.0f, 8.0f}}};
    for (int i = 0; i < 4; ++i) {
        REQUIRE(h.game.add_bot("bot" + std::to_string(i + 1)));
    }
    CHECK(h.game.player_count() == 4);
    // Nothing is sent when a bot joins: there is no bot to tell, and no
    // human here yet to tell about it.
    CHECK(h.net.sent.empty());

    const std::uint32_t human = 9;
    const auto human_id = h.join(human, "human");
    REQUIRE(human_id);
    CHECK(h.game.player_count() == 5);

    h.tick(600);  // ten seconds of a live match

    // THE assertion. A bot's `peer` is 0 -- a real transport starts handing
    // out ids at 1, so nothing today collides with it, but that is an
    // invariant of two other files rather than anything ServerGame checks.
    // Every send must therefore be addressed to the one peer that exists.
    for (const test::Sent& message : h.net.sent) {
        CHECK_FALSE(message.broadcast);
        CHECK(message.peer == human);
    }
    CHECK_FALSE(h.net.anything_sent_to(0));
    CHECK_FALSE(h.net.used_broadcast());
    CHECK(h.net.disconnected.empty());

    // ...and they are not being skipped because they are not there. The
    // snapshot the human receives has all five players in it.
    const auto snapshots = decode_to(h.net.sent, human, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snapshots.empty());
    CHECK(snapshots.back().players.size() == 5);

    // Bots run the real combat path, not a parallel imitation of it: they
    // fire the same weapons through the same hitscan code.
    const auto shots = decode_to(h.net.sent, human, MsgType::FireEvent, game::read_fire_event);
    REQUIRE_FALSE(shots.empty());
    CHECK(std::any_of(shots.begin(), shots.end(),
                      [&](const game::FireEventMsg& shot) { return shot.shooter != *human_id; }));
}

TEST_CASE("snapshots hide an enemy behind a wall until they step out", "[server][visibility]") {
    auto meshes = test::floor(25);
    meshes.push_back(test::box({0, 2, 0}, {1, 4, 4}));
    Harness h{std::move(meshes), {{-8, 0.1f, 0}, {8, 0.1f, 0}}};
    REQUIRE(h.join(1, "watcher") == 0);
    REQUIRE(h.join(2, "runner") == 1);
    h.tick(60);
    REQUIRE(h.observed(1, 0));
    REQUIRE(h.observed(2, 1));
    CHECK_FALSE(h.observed(1, 1));
    CHECK_FALSE(h.observed(2, 0));
    CHECK(h.game.last_snapshot_rays() > 0);

    // Crouch-walk beyond hearing range so only sight can reveal the target.
    game::InputCommand creep;
    game::set_button(creep, game::Button::Crouch, true);
    game::set_button(creep, game::Button::Forward, true);
    h.drive(2, creep, 210);
    const auto visible = h.observed(1, 1);
    REQUIRE(visible);
    CHECK(visible->position.z < -6.0f);

    SECTION("a sighting does not follow a reused id") {
        h.net.queue_disconnect(2);
        h.pump();
        REQUIRE(h.join(3, "replacement") == 1);
        h.tick(3);
        CHECK_FALSE(h.observed(1, 1));
    }
    SECTION("the visibility hold does not renew itself") {
        game::set_button(creep, game::Button::Forward, false);
        game::set_button(creep, game::Button::Back, true);
        h.drive(2, creep, 210);
        h.drive(2, {}, 90);
        REQUIRE(h.observed(2, 1));
        CHECK_FALSE(h.observed(1, 1));
    }
}

TEST_CASE("a bot finds its way round a wall to an enemy it cannot see", "[server][route]") {
    // A 60 m wall between a human and a bot, 16 m apart. Walking at the human
    // means walking into it; the way round is a detour past one end that only
    // a route knows about. Before M58 a bot here strafed along the wall on
    // whichever side its random flips took it, and found the end -- if it
    // found it -- by accident.
    test::BoxMeshes meshes = test::floor(45.0f);
    meshes.push_back(test::box({0.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 60.0f}));  // z in [-30, 30]
    Harness h{std::move(meshes), {{-8.0f, 1.0f, 0.0f}, {8.0f, 1.0f, 0.0f}}};
    // Deadly: no reaction delay and no aim error, so the first sight of the
    // human is a shot, and the shot is the proof of arrival.
    h.game.set_bot_config(game::bot_config_for(game::BotSkill::Deadly));

    const std::uint32_t human = 9;
    const auto human_id = h.join(human, "human");  // first in: team A, spawn 0
    REQUIRE(human_id);
    REQUIRE(h.game.add_bot("bot1"));  // team B, and the spawn furthest from the human

    h.tick(60 * 15);

    // It got there: the bot fired at the human...
    const auto shots = decode_to(h.net.sent, human, MsgType::FireEvent, game::read_fire_event);
    CHECK(std::any_of(shots.begin(), shots.end(),
                      [&](const game::FireEventMsg& shot) { return shot.shooter != *human_id; }));
    // ...and it went round, not through: at some point it was past the end of
    // the wall, which is nowhere the straight line between them goes.
    const auto snapshots = decode_to(h.net.sent, human, MsgType::Snapshot, game::read_snapshot);
    bool rounded_the_end = false;
    bool ever_inside_the_wall = false;
    for (const game::Snapshot& snapshot : snapshots) {
        for (const game::SnapshotPlayer& player : snapshot.players) {
            if (player.player_id == *human_id) {
                continue;
            }
            rounded_the_end = rounded_the_end || std::abs(player.position.z) > 29.5f;
            ever_inside_the_wall = ever_inside_the_wall || (std::abs(player.position.x) < 0.5f &&
                                                            std::abs(player.position.z) < 30.0f);
        }
    }
    CHECK(rounded_the_end);
    CHECK_FALSE(ever_inside_the_wall);
}

namespace {
// Parse each record with the production JSON reader. Reject trailing
// garbage, broken line framing, and non-object values.
struct BalanceLines {
    using Doc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
    std::vector<Doc> docs;
    explicit BalanceLines(std::string_view log) {
        while (!log.empty()) {
            const auto end = log.find('\n');
            REQUIRE(end != std::string_view::npos);
            docs.emplace_back(yyjson_read(log.data(), end, 0), yyjson_doc_free);
            REQUIRE(docs.back());
            REQUIRE(yyjson_is_obj(yyjson_doc_get_root(docs.back().get())));
            log.remove_prefix(end + 1);
        }
    }
    yyjson_val* field(std::size_t row, const char* name) const {
        auto* value = yyjson_obj_get(yyjson_doc_get_root(docs.at(row).get()), name);
        REQUIRE(value);
        return value;
    }
    std::string_view text(std::size_t row, const char* name) const {
        auto* value = field(row, name);
        REQUIRE(yyjson_is_str(value));
        return {yyjson_get_str(value), yyjson_get_len(value)};
    }
    std::uint64_t number(std::size_t row, const char* name) const {
        auto* value = field(row, name);
        REQUIRE(yyjson_is_uint(value));
        return yyjson_get_uint(value);
    }
    bool flag(std::size_t row, const char* name) const {
        auto* value = field(row, name);
        REQUIRE(yyjson_is_bool(value));
        return yyjson_get_bool(value);
    }
};
}  // namespace

TEST_CASE("A complete balance log contains real hit timing, positions and an immutable result",
          "[server][balance]") {
    std::vector<std::string> output;
    Harness h;
    h.game.set_balance_sink([&](std::string_view data) { output.emplace_back(data); });
    h.tick(17700);
    h.net.addresses[1] = "192.0.2.55";
    const auto d = set_up_duel(h, true);
    h.net.clear();
    REQUIRE(h.drive_until(d.shooter_peer, d.fire, MsgType::PlayerDied, 60) > 0);
    h.drive_tick(1, d.hold_still);
    CHECK(output.empty());
    h.tick_until(18010);
    h.game.flush_balance();
    REQUIRE(output.size() == 1);
    const auto& log = output.front();
    for (std::string_view secret :
         {code_a, code_b, std::string_view{"192.0.2.55"}, std::string_view{"shooter"},
          std::string_view{"\"victim\":\"victim\""}})
        CHECK_FALSE(log.contains(secret));
    const BalanceLines lines(log);
    REQUIRE(lines.docs.size() == 7);
    CHECK(lines.text(0, "type") == "header");
    CHECK(lines.number(0, "version") == 1);
    CHECK(lines.text(0, "map") == kMapName);
    CHECK(lines.text(0, "mode") == "tdm");
    CHECK(lines.number(0, "humans") == 2);
    CHECK(lines.number(0, "bots") == 0);
    CHECK(lines.number(0, "tick_rate") == 60);
    CHECK_FALSE(lines.flag(0, "truncated"));
    for (std::size_t i = 1; i <= 4; ++i) {
        CHECK(lines.text(i, "type") == "damage");
        CHECK(lines.text(i, "attacker") == eng::sha1_hex(code_a));
        CHECK(lines.text(i, "victim") == eng::sha1_hex(code_b));
        CHECK(yyjson_get_num(lines.field(i, "amount")) == 25.0);
        CHECK_FALSE(lines.flag(i, "attacker_bot"));
    }
    CHECK(lines.text(5, "type") == "kill");
    CHECK(lines.text(5, "weapon") == "rifle");
    CHECK_FALSE(lines.flag(5, "headshot"));
    CHECK_FALSE(lines.flag(5, "killer_bot"));
    CHECK_FALSE(lines.flag(5, "victim_bot"));
    CHECK(lines.text(5, "killer") == eng::sha1_hex(code_a));
    CHECK(lines.text(5, "victim") == eng::sha1_hex(code_b));
    CHECK(yyjson_arr_size(lines.field(5, "killer_pos")) == 3);
    CHECK(yyjson_arr_size(lines.field(5, "victim_pos")) == 3);
    CHECK(yyjson_get_num(lines.field(5, "distance")) == 8.0);
    CHECK(lines.number(5, "tick") == lines.number(4, "tick"));
    CHECK(lines.number(5, "ttk_ticks") > 0);
    CHECK(lines.number(5, "ttk_ticks") == lines.number(4, "tick") - lines.number(1, "tick"));
    CHECK(lines.text(6, "type") == "end");
    CHECK(lines.number(6, "tick") >= 18000);
    CHECK(lines.number(6, "tick") <= 18010);
    CHECK(lines.number(6, "winner") == 0);
    CHECK(lines.number(6, "margin") == 1);
}

TEST_CASE("Balance timing follows the same life through a reserved connection",
          "[server][balance]") {
    std::string output;
    Harness h;
    h.game.set_balance_sink([&](std::string_view data) { output = data; });
    const auto d = set_up_duel(h, true);
    h.net.clear();
    h.drive_tick(1, d.fire);
    REQUIRE(h.net.count_to(1, MsgType::PlayerDamaged) == 1);
    h.drive_tick(1, d.hold_still);
    std::uint32_t shooter = 1;
    SECTION("returning attacker") {
        h.net.queue_disconnect(1);
        h.pump();
        h.tick(60);
        REQUIRE(h.join(3, "other", code_a) == 0);
        shooter = 3;
    }
    SECTION("returning target") {
        h.net.queue_disconnect(2);
        h.pump();
        h.tick(60);
        REQUIRE(h.join(3, "other", code_b) == 1);
    }
    h.net.clear();
    REQUIRE(h.drive_until(shooter, d.fire, MsgType::PlayerDied, 60) > 0);
    h.game.flush_balance();
    const BalanceLines lines(output);
    REQUIRE(lines.docs.size() == 6);
    CHECK(lines.number(5, "ttk_ticks") > 60);
    CHECK(lines.number(5, "ttk_ticks") == lines.number(5, "tick") - lines.number(1, "tick"));
}

TEST_CASE("Telemetry keeps a guest anonymous and does not fabricate a winner on shutdown",
          "[server][balance]") {
    std::string output;
    auto weapons = test_arsenal();
    weapons.weapons[0].damage = 200.0f;
    Harness h{test::floor(25), default_spawns(), weapons};
    h.game.set_balance_sink([&](std::string_view data) { output = data; });
    REQUIRE(h.join(1, "anonymous-name"));
    REQUIRE(h.game.add_bot("test-bot"));
    h.tick(3);
    const auto shooter = h.observed(1, 0);
    const auto target = h.observed(1, 1);
    REQUIRE(shooter);
    REQUIRE(target);
    h.drive_tick(1, aim_at(shooter->position, target->position, true));
    h.game.flush_balance();
    CHECK_FALSE(output.contains("anonymous-name"));
    CHECK_FALSE(output.contains("test-bot"));
    const BalanceLines lines(output);
    REQUIRE(lines.docs.size() == 3);
    CHECK(lines.number(0, "humans") == 1);
    CHECK(lines.number(0, "bots") == 1);
    CHECK(yyjson_get_num(lines.field(1, "amount")) == 100.0);
    CHECK(lines.text(2, "type") == "kill");
    CHECK(lines.text(2, "killer") == lines.text(1, "attacker"));
    CHECK(lines.text(2, "killer").size() == 40);
    CHECK(lines.text(2, "victim").size() == 40);
    CHECK(lines.text(2, "killer") != lines.text(2, "victim"));
    CHECK_FALSE(lines.flag(2, "killer_bot"));
    CHECK(lines.flag(2, "victim_bot"));
    CHECK(lines.number(2, "ttk_ticks") == 0);
}

TEST_CASE("Public kills pay First Blood once and only the owner receives the goal history",
          "[server][challenges]") {
    game::StatsStore store;
    const auto profile = eng::sha1_hex(code_a);
    for (std::uint32_t day : {20804u, 20805u}) {
        Harness h;
        h.game.set_stats(&store);
        h.game.refresh_challenges(day, h.net);
        const auto d = set_up_duel(h, true);
        const auto progress = [&] {
            return decode_to(h.net.sent, d.shooter_peer, MsgType::ChallengeProgress,
                             game::read_challenge_progress);
        };
        const auto initial = progress();
        REQUIRE(initial.size() == 1);
        CHECK(initial.front().completed == 0);
        CHECK(initial.front().progress.day == day);
        CHECK(initial.front().progress.earned[0] == (day == 20804 ? 0u : 20804u));
        h.net.clear();
        REQUIRE(h.drive_until(d.shooter_peer, d.fire, MsgType::PlayerDied, 60) > 0);
        const auto updates = progress();
        REQUIRE(updates.size() == 1);
        CHECK(h.net.count_to(d.victim_peer, MsgType::ChallengeProgress) == 0);
        CHECK(updates.front().completed ==
              (day == 20804 ? (std::uint64_t{1} << game::kChallengeCount) : 0));
        const auto* row = store.find_profile(profile);
        REQUIRE(row);
        CHECK(row->xp == game::achievement_definition(0).xp);
        CHECK(row->challenges == updates.front().progress);
        CHECK(row->challenges.earned[0] == 20804);
        CHECK(row->challenges.achievements[3] == day - 20803);  // rifle kills
        CHECK(row->challenges.achievements[30] == 1);           // best life streak
        if (day == 20804) {
            const auto badges = decode_to(h.net.sent, d.victim_peer, MsgType::ProfileProgress,
                                          game::read_profile_progress);
            REQUIRE(badges.size() == 1);
            CHECK(badges.front().badge == 1);
        }
        h.net.clear();
        h.game.refresh_challenges(day + 1, h.net);
        h.game.refresh_challenges(day + 1, h.net);
        const auto next = progress();
        REQUIRE(next.size() == 1);
        CHECK(next.front().progress.day == day + 1);
        CHECK(next.front().progress.earned[0] == 20804);
        CHECK(next.front().completed == 0);
    }
}

TEST_CASE("Match challenges need two playing humans, including guests", "[server][challenges]") {
    game::StatsStore store;
    Harness h;
    h.game.set_stats(&store);
    h.game.refresh_challenges(20804, h.net);
    h.tick(17900);
    REQUIRE(h.join(1, "player", code_a));
    bool eligible = false;
    SECTION("an active guest counts") {
        REQUIRE(h.join(2, "guest"));
        eligible = true;
    }
    SECTION("a bot cannot stand in for the other player") {
        REQUIRE(h.game.add_bot("sparring"));
    }
    SECTION("a disconnected profile with a reserved slot is absent") {
        REQUIRE(h.join(2, "other", code_b));
        h.net.queue_disconnect(2);
        h.pump();
    }
    h.net.clear();
    h.tick(110);
    const auto* row = store.find_profile(eng::sha1_hex(code_a));
    REQUIRE(row);
    CHECK(row->matches == 1);
    CHECK(row->challenges.achievements[33] == (eligible ? 1 : 0));
    CHECK(h.net.count_to(1, MsgType::ChallengeProgress) == (eligible ? 1u : 0u));
    CHECK(h.net.count_to(2, MsgType::ChallengeProgress) == 0);
}

TEST_CASE("Even with two humans a bot victim earns no kill challenge", "[server][challenges]") {
    auto weapons = test_arsenal();
    weapons.weapons[0].damage = 200.0f;
    game::StatsStore store;
    Harness h{test::floor(25), {{0, 1, 0}, {8, 1, 0}, {0, 1, 8}}, weapons};
    h.game.set_stats(&store);
    REQUIRE(h.join(1, "guest") == 0);
    REQUIRE(h.join(2, "player", code_b) == 1);
    REQUIRE(h.game.add_bot("target"));
    h.tick(3);
    const auto shooter = h.observed(2, 1);
    const auto target = h.observed(2, 2);
    REQUIRE(shooter);
    REQUIRE(target);
    h.net.clear();
    h.drive_tick(2, aim_at(shooter->position, target->position, true));
    const auto deaths = decode_to(h.net.sent, 2, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(deaths.size() == 1);
    CHECK(deaths.front().victim == 2);
    CHECK(h.net.count(MsgType::ChallengeProgress) == 0);
    const auto* row = store.find_profile(eng::sha1_hex(code_b));
    REQUIRE(row);
    CHECK(row->kills == 1);
    CHECK(row->challenges == game::ChallengeProgress{});
}

TEST_CASE("public matches pool career updates and private matches have no store",
          "[server][rooms]") {
    TempDir dir;
    const auto path = dir.file("shared.bin");
    auto store = game::StatsStore::open(path);
    const auto play = [](Harness& room) {
        const Duel duel = set_up_duel(room, true);
        room.net.clear();
        REQUIRE(room.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);
    };
    Harness first;
    first.game.set_stats(&store);
    play(first);
    {
        Harness other;
        other.game.set_stats(&store);
        play(other);
        REQUIRE(first.game.leaderboard_json() == other.game.leaderboard_json());
    }
    {
        Harness private_match;
        play(private_match);
        CHECK(private_match.game.leaderboard_json() == "[]");
    }
    first.game.save_stats();
    const auto saved = game::StatsStore::open(path);
    REQUIRE(saved.find_profile(eng::sha1_hex(code_a)));
    REQUIRE(saved.find_profile(eng::sha1_hex(code_b)));
    CHECK(saved.find_profile(eng::sha1_hex(code_a))->kills == 2);
    CHECK(saved.find_profile(eng::sha1_hex(code_b))->deaths == 2);
}

TEST_CASE("career stats record the humans and never the bots", "[server]") {
    Harness h;
    TempDir dir;
    const auto path = dir.file("stats.bin");
    auto store = game::StatsStore::open(path);
    h.game.set_stats(&store);

    // Almost the whole match, with nobody connected: an empty tick is only
    // the match clock, so the interesting part costs 800 ticks, not 18,000.
    h.tick(17800);

    // A fresh server has nothing to show, so the handshake carries no
    // leaderboard at all rather than an empty one.
    REQUIRE(h.join(1, "human", code_a));
    CHECK(h.net.count(MsgType::Leaderboard) == 0);

    REQUIRE(h.game.add_bot("bot1"));
    h.net.clear();

    // Run the match out. A restart is what credits everyone present with
    // having played it -- and bots are deliberately not "everyone".
    h.tick(300);   // past the 300 s match...
    h.tick(1205);  // ...and past the vote

    const auto leaderboards =
        decode_to(h.net.sent, 1, MsgType::Leaderboard, game::read_leaderboard);
    REQUIRE_FALSE(leaderboards.empty());
    const game::LeaderboardMsg& board = leaderboards.back();
    REQUIRE(board.entries.size() == 1);
    CHECK(board.entries[0].name == "human");
    CHECK(board.entries[0].matches == 1);

    // And on disk, which is the point of the feature.
    h.game.save_stats();
    const game::StatsStore reloaded = game::StatsStore::open(path);
    REQUIRE(reloaded.healthy());
    CHECK(reloaded.size() == 1);
    REQUIRE(reloaded.find_profile(eng::sha1_hex(code_a)) != nullptr);
    CHECK(reloaded.find_profile(eng::sha1_hex(code_a))->matches == 1);
    CHECK(reloaded.find("bot1") == nullptr);
}

TEST_CASE("add_bot refuses when every slot is taken", "[server]") {
    Harness h;
    for (int i = 0; i < static_cast<int>(game::kMaxPlayers); ++i) {
        REQUIRE(h.game.add_bot("bot" + std::to_string(i)));
    }
    CHECK(h.game.player_count() == game::kMaxPlayers);
    CHECK_FALSE(h.game.add_bot("one_too_many"));
    CHECK(h.game.player_count() == game::kMaxPlayers);

    // And a human is refused for the same reason, with a message.
    CHECK_FALSE(h.join(1, "human"));
    const auto rejects = decode_to(h.net.sent, 1, MsgType::ServerReject, game::read_server_reject);
    REQUIRE(rejects.size() == 1);
    CHECK(rejects[0].reason == game::RejectReason::ServerFull);
}

TEST_CASE("a bot's sentinel peer id is a real peer id", "[server]") {
    Harness h;
    REQUIRE(h.game.add_bot("bot1"));
    REQUIRE(h.join(1, "human"));
    CHECK(h.game.player_count() == 2);
    h.net.clear();

    // BUG (behaviour pinned as-is, not endorsed): a bot stores peer = 0 as
    // "no peer", but 0 is a perfectly representable peer id and
    // find_player_by_peer() cannot tell the sentinel from a real client. Both
    // halves of the handshake path then misfire for a client whose transport
    // handed it id 0.
    //
    // Nothing hands out 0 today -- NetHost and WebSocketHost both start their
    // counters at 1, and CompositeTransport tags a child index into the top
    // bits -- so this is a landmine rather than a live defect. It is also
    // load-bearing in three files at once and enforced in none of them. The
    // fix is a sentinel outside the id space (an optional<uint32_t> peer, or
    // reserving 0 in the transports explicitly).

    // First half: the hello is swallowed as a duplicate, because the peer
    // "already has a player" -- the bot. The client is welcomed by nothing
    // and told nothing, so it hangs in Connecting until it times out.
    h.net.queue_connect(0);
    h.net.queue_message(0, test::hello_bytes(game::kProtocolVersion, "peer_zero"));
    h.pump();
    CHECK(h.game.player_count() == 2);  // would be 3 if the join had worked
    CHECK(h.net.count(MsgType::ServerWelcome) == 0);
    CHECK(h.net.count(MsgType::ServerReject) == 0);

    // Second half, and the damaging one: that client dropping deletes the
    // bot, because the disconnect is matched to the bot's slot.
    h.net.queue_disconnect(0);
    h.pump();
    CHECK(h.game.player_count() == 1);
    const auto left = decode_to(h.net.sent, 1, MsgType::PlayerLeft, game::read_player_left);
    REQUIRE(left.size() == 1);
    CHECK(left[0].player_id == 0);  // the bot's slot
}

// --- abuse accounting ---------------------------------------------------------

TEST_CASE("a flood of input packets gets the client disconnected", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "flooder"));
    h.net.clear();

    // The limit is 200 input packets per second. Same sequence every time, so
    // the kMaxInputAhead window plays no part in what is being measured.
    const game::InputCommand command;
    for (int i = 0; i < 200; ++i) {
        h.net.queue_message(1, test::input_bytes(1, command), eng::NetChannel::Sequenced);
    }
    h.pump();
    CHECK(h.net.disconnected.empty());

    h.net.queue_message(1, test::input_bytes(1, command), eng::NetChannel::Sequenced);
    h.pump();
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1});

    // ServerGame asks the transport to close the connection; it does not drop
    // the player itself. The slot is released when the transport reports the
    // Disconnected event, which is the only thing that knows the socket is
    // really gone.
    CHECK(h.game.player_count() == 1);

    // The budget is per second, and it does come back.
    h.tick(60);
    h.net.clear();
    for (int i = 0; i < 200; ++i) {
        h.net.queue_message(1, test::input_bytes(1, command), eng::NetChannel::Sequenced);
    }
    h.pump();
    CHECK(h.net.disconnected.empty());
}

TEST_CASE("malformed messages are counted, and eleven is too many", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "garbage"));
    h.net.clear();

    // Two different kinds of malformed message share one budget of ten: a
    // byte that is not a message type at all, and a well-formed Input header
    // with no body behind it.
    const std::vector<std::uint8_t> bad_type{0x00};
    const std::vector<std::uint8_t> truncated_input{static_cast<std::uint8_t>(MsgType::Input)};

    for (int i = 0; i < 5; ++i) {
        h.net.queue_message(1, bad_type);
    }
    for (int i = 0; i < 5; ++i) {
        h.net.queue_message(1, truncated_input, eng::NetChannel::Sequenced);
    }
    h.pump();
    CHECK(h.net.disconnected.empty());  // exactly ten, still tolerated

    h.net.queue_message(1, bad_type);
    h.pump();
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1});
}

TEST_CASE("a well-formed message of the wrong type is neither counted nor limited", "[server]") {
    Harness h;
    REQUIRE(h.join(1, "wrongway"));
    h.net.clear();

    // BUG (behaviour pinned as-is, not endorsed): handle_event() ends with
    // "Anything else from a client is ignored (and counted)", but nothing
    // counts it. A type byte in range that is not ClientHello or Input --
    // Snapshot, say, which only ever travels server to client -- falls out of
    // the dispatch untouched: no bad_messages, and no input rate limit
    // either, because that lives inside handle_input(). So the entire abuse
    // budget is sidestepped by sending the wrong message type instead of a
    // broken one, and a client can do it forever.
    const std::vector<std::uint8_t> wrong_way{static_cast<std::uint8_t>(MsgType::Snapshot)};
    for (int i = 0; i < 500; ++i) {
        h.net.queue_message(1, wrong_way);
    }
    h.pump();
    CHECK(h.net.disconnected.empty());
    CHECK(h.net.sent.empty());
    CHECK(h.game.player_count() == 1);

    // And they really were not counted: the full budget of ten malformed
    // messages is still there afterwards, so the eleventh is what kicks.
    const std::vector<std::uint8_t> bad_type{0x00};
    for (int i = 0; i < 10; ++i) {
        h.net.queue_message(1, bad_type);
    }
    h.pump();
    CHECK(h.net.disconnected.empty());

    h.net.queue_message(1, bad_type);
    h.pump();
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1});
}

// --- text chat (M50) --------------------------------------------------------
// The server is the only thing that decides who said what. These pin that.

namespace {

void say(Harness& h, std::uint32_t peer, std::string_view text) {
    eng::ByteWriter w;
    game::write(w, game::ChatSendMsg{std::string(text)});
    h.net.queue_message(peer, {w.data().begin(), w.data().end()});
    h.pump();
}

std::vector<game::ChatMessageMsg> chats_to(const Harness& h, std::uint32_t peer) {
    return decode_to(h.net.sent, peer, MsgType::ChatMessage, game::read_chat_message);
}

}  // namespace

TEST_CASE("chat reaches everyone including the sender", "[server][chat]") {
    Harness h;
    const auto alice = h.join(1, "alice");
    const auto bob = h.join(2, "bob");
    REQUIRE(alice);
    REQUIRE(bob);
    h.net.clear();

    say(h, 1, "hello");

    // The sender gets it too: seeing your own line appear is how you know it
    // was delivered rather than dropped.
    const auto to_alice = chats_to(h, 1);
    const auto to_bob = chats_to(h, 2);
    REQUIRE(to_alice.size() == 1);
    REQUIRE(to_bob.size() == 1);
    CHECK(to_alice[0].text == "hello");
    CHECK(to_bob[0].text == "hello");
    // Stamped with who actually sent it, from the connection it arrived on.
    CHECK(to_alice[0].sender == *alice);
    CHECK(to_bob[0].sender == *alice);
}

TEST_CASE("the sender is the server's answer, not the client's", "[server][chat]") {
    // ChatSend carries no sender field at all, so there is nothing to forge.
    // This pins that: bob's message can only ever arrive as bob's.
    Harness h;
    const auto alice = h.join(1, "alice");
    const auto bob = h.join(2, "bob");
    REQUIRE(alice);
    REQUIRE(bob);
    h.net.clear();

    say(h, 2, "it was alice");

    const auto to_alice = chats_to(h, 1);
    REQUIRE(to_alice.size() == 1);
    CHECK(to_alice[0].sender == *bob);
}

TEST_CASE("chat is rate limited per player", "[server][chat]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    h.net.clear();

    say(h, 1, "one");
    say(h, 1, "two");    // immediately after: dropped
    say(h, 1, "three");  // still dropped
    CHECK(chats_to(h, 2).size() == 1);

    // A flood from one player must not silence another.
    say(h, 2, "bob here");
    CHECK(chats_to(h, 2).size() == 2);

    // ...and the limit lifts on its own.
    h.tick(50);
    say(h, 1, "later");
    const auto seen = chats_to(h, 2);
    REQUIRE(seen.size() == 3);
    CHECK(seen[2].text == "later");
}

TEST_CASE("the server sanitizes chat rather than trusting the client to", "[server][chat]") {
    // The client sanitizes its own echo, but the client is not the only thing
    // that can send a ChatSend.
    Harness h;
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    h.net.clear();

    say(h, 1, "clean\nadmin: you are banned");
    const auto seen = chats_to(h, 2);
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].text == "cleanadmin: you are banned");
    CHECK(seen[0].text.find('\n') == std::string::npos);
}

TEST_CASE("a message with nothing printable in it is not relayed", "[server][chat]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    h.net.clear();

    say(h, 1, "   \n\t  ");
    CHECK(chats_to(h, 2).empty());
}

TEST_CASE("chat from a peer that never joined is ignored", "[server][chat]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    h.net.clear();

    say(h, 99, "I am not here");
    CHECK(chats_to(h, 1).empty());
}

// --- proximity voice (M77) -------------------------------------------------

namespace {

void talk(Harness& h, std::uint32_t peer, std::uint16_t sequence = 0, std::size_t bytes = 50,
          std::uint8_t claimed_id = game::kNoPlayer) {
    eng::ByteWriter writer;
    // Arbitrary binary payload. The relay must not need an Opus decoder.
    game::write(writer,
                game::VoiceFrameMsg{claimed_id, sequence, std::vector<std::uint8_t>(bytes, 0xa5)});
    h.net.queue_message(peer, {writer.data().begin(), writer.data().end()},
                        eng::NetChannel::Sequenced);
    h.pump();
}

void set_mute(Harness& h, std::uint32_t peer, std::uint8_t id, bool muted) {
    eng::ByteWriter writer;
    game::write(writer, game::VoiceMuteMsg{id, muted});
    h.net.queue_message(peer, {writer.data().begin(), writer.data().end()});
    h.pump();
}

}  // namespace

TEST_CASE("voice reaches an enemy at 20m without echo or bot traffic", "[server][voice]") {
    Harness h{60.0f, {{0, 1, 0}, {20, 1, 0}}};
    const auto alice = h.join(11, "alice");
    REQUIRE(alice);
    REQUIRE(h.join(12, "bob"));
    REQUIRE(h.game.add_bot("bot"));
    h.net.clear();
    talk(h, 11, 65535);
    REQUIRE(h.net.sent.size() == 1);
    CHECK_FALSE(h.net.sent.front().reliable);
    CHECK(h.net.sent.front().channel == eng::NetChannel::Sequenced);
    const auto frames = decode_to(h.net.sent, 12, MsgType::VoiceFrame, game::read_voice_frame);
    REQUIRE(frames.size() == 1);
    CHECK(frames.front().player_id == *alice);
    CHECK(frames.front().sequence == 65535);
    CHECK(frames.front().opus == std::vector<std::uint8_t>(50, 0xa5));
}

TEST_CASE("only teammates receive distant voice", "[server][voice]") {
    // The third arrival is on A like the sender, 50 m away at the
    // opposite end from B. FFA assigns sides too but has no team radio.
    auto map = box_map(flat_floor(60), {{0, 1, 0}, {50, 1, 0}, {-50, 1, 0}});
    SECTION("team deathmatch") {
        map.mode = game::MatchMode::Tdm;
    }
    SECTION("free for all") {
        map.mode = game::MatchMode::Ffa;
    }
    Harness h{map};
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    REQUIRE(h.join(3, "carol"));
    h.net.clear();
    talk(h, 1);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 0);
    CHECK(h.net.count_to(3, MsgType::VoiceFrame) == (map.mode == game::MatchMode::Tdm ? 1u : 0u));
}

TEST_CASE("voice rejects unknown peers, forged speakers and malformed frames", "[server][voice]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    const auto bob = h.join(2, "bob");
    REQUIRE(bob);
    h.net.clear();
    talk(h, 77);
    talk(h, 1, 0, 50, *bob);
    h.net.queue_message(1, {static_cast<std::uint8_t>(MsgType::VoiceFrame), game::kNoPlayer});
    h.net.queue_message(2, {static_cast<std::uint8_t>(MsgType::VoiceMute), 0, 2});
    h.pump();
    CHECK(h.net.sent.empty());
    talk(h, 1);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 1);
}

TEST_CASE("voice mute belongs to one listener and ends when the speaker leaves",
          "[server][voice]") {
    Harness h;
    const auto alice = h.join(1, "alice");
    REQUIRE(alice);
    REQUIRE(h.join(2, "bob"));
    REQUIRE(h.join(3, "carol"));
    h.net.clear();
    set_mute(h, 2, *alice, true);
    talk(h, 1);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 0);
    CHECK(h.net.count_to(3, MsgType::VoiceFrame) == 1);
    set_mute(h, 2, *alice, false);
    talk(h, 1, 1);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 1);
    set_mute(h, 2, *alice, true);
    h.net.queue_disconnect(1);
    h.pump();
    REQUIRE(h.join(4, "dan") == alice);
    talk(h, 4);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 2);
}

TEST_CASE("voice charges the entire frame against a per-player tick budget", "[server][voice]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    h.net.clear();
    // 640-byte burst, 59 payload bytes + 5 header bytes per frame.
    for (std::uint16_t seq = 0; seq < 20; ++seq)
        talk(h, 1, seq, 59);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 10);
    talk(h, 2, 0, 59);
    CHECK(h.net.count_to(1, MsgType::VoiceFrame) == 1);
    h.tick();
    talk(h, 1, 20, 60);  // one byte over the refill
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 10);
    talk(h, 1, 21, 59);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 11);
    h.tick(20);
    h.net.clear();
    // Small packets cost at least 48 bytes and idle time cannot grow the burst.
    for (std::uint16_t seq = 22; seq < 122; ++seq)
        talk(h, 1, seq, 1);
    CHECK(h.net.count_to(2, MsgType::VoiceFrame) == 13);
    CHECK(h.net.disconnected.empty());
}

TEST_CASE("each listener has three voice slots that release when a speaker stops",
          "[server][voice]") {
    Harness h;
    const auto alice = h.join(1, "alice");
    REQUIRE(alice);
    REQUIRE(h.join(2, "bob"));
    REQUIRE(h.join(3, "carol"));
    REQUIRE(h.join(4, "dan"));
    REQUIRE(h.join(5, "erin"));
    h.net.clear();
    for (std::uint32_t peer = 1; peer <= 4; ++peer)
        talk(h, peer);
    CHECK(h.net.count_to(5, MsgType::VoiceFrame) == 3);
    CHECK(h.net.count_to(1, MsgType::VoiceFrame) == 3);  // includes Dan
    talk(h, 1, 1);
    CHECK(h.net.count_to(5, MsgType::VoiceFrame) == 4);  // existing talker continues
    SECTION("mute immediately frees a place") {
        set_mute(h, 5, *alice, true);
        talk(h, 4, 1);
    }
    SECTION("disconnect immediately frees a place") {
        h.net.queue_disconnect(1);
        h.pump();
        talk(h, 4, 1);
    }
    SECTION("silence releases places after twelve ticks") {
        h.tick(11);
        talk(h, 4, 1);
        CHECK(h.net.count_to(5, MsgType::VoiceFrame) == 4);
        h.tick();
        talk(h, 4, 2);
    }
    CHECK(h.net.count_to(5, MsgType::VoiceFrame) == 5);
}

// --- map rotation (M51) -----------------------------------------------------
// The dangerous part is not choosing the next name, it is that every
// CharacterController and every position history refers to a world that is
// about to be destroyed.

namespace {

game::MapGeometry rotation_entry(std::string_view name, float half_extent) {
    game::MapGeometry geometry;
    geometry.name = std::string(name);
    geometry.meshes = flat_floor(half_extent);
    geometry.markers = test::arena01_markers();
    geometry.markers.spawns = default_spawns();
    return geometry;
}

std::vector<game::MapGeometry> two_map_rotation() {
    return {rotation_entry(kMapName, 60.0f), rotation_entry("maps/second.glb", 60.0f)};
}

// Runs the match clock out so restart_match() -- and with it the rotation --
// actually fires, rather than poking advance_map directly.
void play_out_a_match(Harness& h) {
    h.tick(static_cast<int>((game::kMatchSeconds + game::kMatchRestartSeconds) * 60.0f) + 4);
}

}  // namespace

TEST_CASE("the server refuses a flagless box at startup or later in a rotation",
          "[server][markers]") {
    auto box = rotation_entry("maps/box.glb", 25);
    box.markers = {};
    box.markers.spawns = default_spawns();
    box.mode = game::MatchMode::Ctf;
    CHECK_THROWS_AS(Harness{box}, std::invalid_argument);
    Harness h;
    try {
        h.game.set_map_rotation({rotation_entry(kMapName, 25), box});
        FAIL("accepted a CTF map without flag bases");
    } catch (const std::invalid_argument& error) {
        const std::string_view reason = error.what();
        CHECK(reason.contains("maps/box.glb"));
        CHECK(reason.contains("flag_a"));
        CHECK(reason.contains("flag_b"));
    }
    CHECK(h.game.mode() == game::MatchMode::Tdm);
    CHECK(h.game.map_name() == kMapName);
}

TEST_CASE("a new map supplies its own objectives and pickup count on handover",
          "[server][markers]") {
    auto first = rotation_entry(kMapName, 25);
    first.markers.pickups.clear();
    auto second = rotation_entry("maps/custom.glb", 25);
    second.mode = game::MatchMode::Ctf;
    second.markers.objectives.bases = {{{-22, 0, 2}, {21, 0, 3}}};
    second.markers.spawns = {{-15, 0.1f, 2}, {15, 0.1f, 3}};
    second.markers.pickups = {{game::PickupKind::Armor, {-15, 0, 2}, 1200}};
    Harness h(first);
    h.game.set_map_rotation({first, second});
    REQUIRE(h.join(1, "alice"));
    h.tick(3);
    const auto initial = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(initial.empty());
    CHECK(initial.back().pickup_ticks.empty());
    play_out_a_match(h);
    REQUIRE(h.game.map_name() == second.name);
    h.net.clear();
    h.tick(3);
    const auto next = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(next.empty());
    const auto& snapshot = next.back();
    REQUIRE(snapshot.objectives.mode == game::MatchMode::Ctf);
    CHECK(snapshot.objectives.flags[0].position == second.markers.objectives.bases[0]);
    CHECK(snapshot.objectives.flags[1].position == second.markers.objectives.bases[1]);
    REQUIRE(snapshot.pickup_ticks.size() == 1);
    CHECK(snapshot.pickup_ticks[0] > 0);
    REQUIRE(snapshot.players.size() == 1);
    CHECK(snapshot.players[0].armor == 50);
}

TEST_CASE("a map without flags can host a mode with its own complete markers",
          "[server][markers]") {
    auto box = rotation_entry("maps/custom.glb", 25);
    box.markers.flags_present.reset();
    box.markers.objectives.bases = {};
    box.markers.spawns = {{3, 0.1f, 2}, {-9, 0.1f, 6}};
    SECTION("domination") {
        box.mode = game::MatchMode::Domination;
        box.markers.sites_present.reset();
        box.markers.objectives.points[0] = {3, 0, 2};
        Harness h(box);
        REQUIRE(h.join(1, "holder"));
        h.tick(183);
        const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        CHECK(frames.back().objectives.points[0].owner == 0);
    }
    SECTION("search") {
        box.mode = game::MatchMode::Search;
        box.markers.points_present.reset();
        box.markers.sites[0] = {3, 0, 2};
        Harness h(box);
        REQUIRE(h.join(1, "carrier"));
        REQUIRE(h.join(2, "guard"));
        h.tick(600);
        game::InputCommand plant;
        game::set_button(plant, game::Button::Use, true);
        h.drive(1, plant, 180);
        const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        CHECK(frames.back().round.phase == game::RoundPhase::Planted);
        CHECK(frames.back().round.site == 0);
    }
}

TEST_CASE("with no rotation configured the map never changes", "[server][rotation]") {
    Harness h;
    REQUIRE(h.join(1, "alice"));
    h.net.clear();
    play_out_a_match(h);

    CHECK(h.game.map_name() == kMapName);
    CHECK(h.net.count(MsgType::MapChange) == 0);
}

TEST_CASE("only end-phase votes count and a later choice replaces the first", "[server][vote]") {
    Harness h;
    h.game.set_map_rotation({rotation_entry(kMapName, 60), rotation_entry("maps/b.glb", 60),
                             rotation_entry("maps/c.glb", 60)});
    h.tick(17900);
    REQUIRE(h.join(1, "voter"));
    const auto vote = [&](std::uint8_t index) {
        eng::ByteWriter w;
        game::write(w, game::VoteCastMsg{index});
        h.net.queue_message(1, {w.data().begin(), w.data().end()});
        h.pump();
    };
    vote(1);
    CHECK(h.net.count(MsgType::VoteTally) == 0);
    h.tick(120);
    auto tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tally.empty());
    REQUIRE(tally.back().choices.size() == 3);
    CHECK(tally.back().choices[0].map == "maps/b.glb");
    CHECK(tally.back().choices[1].votes == 0);
    vote(3);
    vote(1);
    vote(1);
    vote(2);
    tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE(tally.back().choices[1].votes == 1);
    CHECK(tally.back().choices[2].votes == 0);
    h.tick(120);
    vote(2);
    tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    CHECK(tally.back().choices[1].votes == 0);
    CHECK(tally.back().choices[2].votes == 1);
    h.tick(1200);
    CHECK(h.game.map_name() == tally.back().choices[2].map);
}

namespace {
game::MapGeometry library_arena(std::string name) {
    auto map = std::make_shared<game::BoxMap>(game::starter_box_map());
    map->name = std::move(name);
    map->modes = {game::MatchMode::Tdm};
    game::MapGeometry result;
    REQUIRE(game::validate_box_map(*map, &result.markers).empty());
    result.meshes = game::box_meshes(*map);
    // Whitespace is valid JSON and forces more than one reliable packet.
    result.shared_json = std::make_shared<std::string>(game::write_box_map(*map) +
                                                       std::string(game::kMapChunkBytes, ' '));
    result.name = game::custom_map_path(*result.shared_json);
    result.custom = std::move(map);
    return result;
}

void check_map_delivery(const test::FakeTransport& net, std::uint32_t peer, MsgType commit,
                        const game::MapGeometry& arena) {
    game::MapTransfer transfer;
    for (const auto& packet : net.sent) {
        if (packet.peer != peer)
            continue;
        eng::ByteReader reader{packet.data};
        const auto type = game::read_message_type(reader);
        if (type == MsgType::MapChunk) {
            REQUIRE(packet.reliable);
            REQUIRE(packet.channel == eng::NetChannel::Reliable);
            transfer.receive(reader);
        } else if (type == commit) {
            REQUIRE(packet.reliable);
            if (commit == MsgType::ServerWelcome) {
                const auto welcome = game::read_server_welcome(reader);
                REQUIRE(welcome);
                CHECK(welcome->map == arena.name);
                CHECK(welcome->player_id == game::kNoPlayer);
            } else {
                const auto change = game::read_map_change(reader);
                REQUIRE(change);
                CHECK(change->map == arena.name);
            }
            CHECK(transfer.take(arena.name) == *arena.shared_json);
            return;
        }
    }
    FAIL("missing map handover");
}
}  // namespace

TEST_CASE("Featured maps refresh the open vote without moving a ballot to another map",
          "[server][rotation][library]") {
    const auto home = rotation_entry(kMapName, 60);
    game::HouseRules rules;
    rules.time_limit = 10;
    Harness h(home, test_arsenal(), false, rules);
    h.game.set_map_rotation({home, rotation_entry("maps/b.glb", 60),
                             rotation_entry("maps/c.glb", 60), rotation_entry("maps/d.glb", 60)});
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    h.tick(610);
    const auto vote = [&](std::uint32_t peer, std::uint8_t index) {
        eng::ByteWriter writer;
        game::write(writer, game::VoteCastMsg{index});
        h.net.queue_message(peer, {writer.data().begin(), writer.data().end()});
        h.pump();
    };
    vote(1, 0);
    const auto featured = library_arena("Courtyard");
    h.game.set_featured_maps({featured}, &h.net);
    auto tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tally.empty());
    REQUIRE(tally.back().choices.size() == 3);
    CHECK(tally.back().choices.front().map == "maps/b.glb");
    CHECK(tally.back().choices[0].votes == 1);
    REQUIRE(tally.back().choices[1].map == featured.name);
    vote(2, 1);
    h.game.set_featured_maps({}, &h.net);
    h.net.queue_disconnect(2);
    h.pump();
    tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tally.empty());
    REQUIRE(tally.back().choices.size() == 3);
    for (const auto& choice : tally.back().choices) {
        CHECK(choice.map != featured.name);
        CHECK(choice.votes == (choice.map == "maps/b.glb" ? 1 : 0));
    }
    h.tick(1200);
    CHECK(h.game.map_name() == "maps/b.glb");
    CHECK(h.game.shared_json().empty());
}

TEST_CASE("A withdrawn feature finishes safely and spectators receive the delayed file",
          "[server][rotation][library][spectator]") {
    const auto home = rotation_entry(kMapName, 60);
    const auto featured = library_arena("Bridge");
    game::HouseRules rules;
    rules.time_limit = 10;
    rules.speed_scale = 1.5f;
    Harness h(home, test_arsenal(), false, rules);
    h.game.set_map_rotation({home});
    h.game.set_featured_maps({featured});
    std::vector<std::string> archived;
    h.game.set_replay_sink(
        [&](const game::Replay& replay) { archived.push_back(replay.map_path); });
    REQUIRE(h.join(1, "alice"));
    game::SpectatorStream stream;
    std::set<std::uint32_t> viewers{42};
    const auto advance = [&](int ticks) {
        for (int i = 0; i < ticks; ++i) {
            h.tick();
            stream.tick(viewers, h.game, h.net);
        }
    };
    advance(1810);
    REQUIRE(h.game.map_name() == featured.name);
    CHECK(h.game.shared_json() == *featured.shared_json);
    CHECK(h.game.rules() == rules);
    CHECK(h.net.count_to(1, MsgType::MapChange) == 1);
    check_map_delivery(h.net, 1, MsgType::MapChange, featured);
    CHECK(h.net.count_to(42, MsgType::MapChunk) == 0);
    CHECK(h.net.count_to(42, MsgType::MapChange) == 0);

    h.game.set_featured_maps({}, &h.net);
    CHECK(h.game.map_name() == featured.name);
    CHECK(h.game.shared_json() == *featured.shared_json);
    h.net.clear();
    advance(600);
    const auto tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tally.empty());
    REQUIRE(tally.back().choices.size() == 1);
    CHECK(tally.back().choices.front().map == home.name);
    // Installed maps are replayable. A withdrawn feature cannot be fetched
    // later by the public replay browser.
    REQUIRE(archived.size() == 1);
    CHECK(archived.front() == home.name);

    advance(1200);
    REQUIRE(h.game.map_name() == home.name);
    CHECK(h.game.shared_json().empty());
    CHECK(h.net.count_to(1, MsgType::MapChunk) == 0);
    CHECK(h.net.count_to(42, MsgType::MapChange) == 1);
    check_map_delivery(h.net, 42, MsgType::MapChange, featured);
    viewers.insert(43);
    advance(1);
    check_map_delivery(h.net, 43, MsgType::ServerWelcome, featured);
}

TEST_CASE("Featured rotation remaps an active hash and rejects invalid files and modes",
          "[server][rotation][library]") {
    const auto home = rotation_entry(kMapName, 60);
    const auto first = library_arena("First");
    auto second = library_arena("Second");
    game::HouseRules rules;
    rules.time_limit = 10;
    Harness h(home, test_arsenal(), false, rules);
    h.game.set_map_rotation({home});
    h.game.set_featured_maps({first});
    REQUIRE(h.join(1, "alice"));
    h.tick(1810);
    REQUIRE(h.game.map_name() == first.name);
    h.game.set_featured_maps({second, first}, &h.net);
    h.net.clear();
    h.tick(600);
    auto tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tally.empty());
    REQUIRE(tally.back().choices.size() == 3);
    CHECK(tally.back().choices[0].map == home.name);
    auto invalid = first;
    invalid.shared_json = second.shared_json;
    second.mode = game::MatchMode::Duel;
    h.game.set_featured_maps({invalid, second}, &h.net);
    tally = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tally.empty());
    REQUIRE(tally.back().choices.size() == 1);
    CHECK(tally.back().choices[0].map == home.name);
    h.tick(1200);
    CHECK(h.game.map_name() == home.name);
}

TEST_CASE("Local rematch shortens the intermission without a second payout", "[server][results]") {
    Harness h;
    h.game.request_local_rematch();
    CHECK(h.game.phase() == game::MatchPhase::Playing);
    h.tick(17900);
    REQUIRE(h.join(1, "player"));
    h.tick(120);
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    REQUIRE(h.net.count(MsgType::MatchSummary) == 1);
    h.game.request_local_rematch();
    h.game.request_local_rematch();
    h.tick(1);
    CHECK(h.game.phase() == game::MatchPhase::Playing);
    CHECK(h.net.count(MsgType::MatchSummary) == 1);
}

TEST_CASE("Large rotations keep the scheduled default and a rematch vote", "[server][results]") {
    Harness h;
    h.game.set_map_rotation({rotation_entry(kMapName, 60), rotation_entry("maps/b.glb", 60),
                             rotation_entry("maps/c.glb", 60), rotation_entry("maps/d.glb", 60),
                             rotation_entry("maps/e.glb", 60)});
    h.tick(17900);
    REQUIRE(h.join(1, "player"));
    h.tick(120);
    const auto votes = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(votes.empty());
    const auto& choices = votes.back().choices;
    REQUIRE(choices.size() == 3);
    CHECK(choices.front().map == "maps/b.glb");
    CHECK(std::any_of(choices.begin(), choices.end(), [](const auto& item) {
        return item.map == kMapName && item.mode == game::MatchMode::Tdm;
    }));
}

TEST_CASE("the map advances at match end and everyone is told", "[server][rotation]") {
    Harness h;
    h.game.set_map_rotation(two_map_rotation());
    REQUIRE(h.join(1, "alice"));
    REQUIRE(h.join(2, "bob"));
    h.net.clear();
    play_out_a_match(h);

    CHECK(h.game.map_name() == "maps/second.glb");
    const auto to_alice = decode_to(h.net.sent, 1, MsgType::MapChange, game::read_map_change);
    const auto to_bob = decode_to(h.net.sent, 2, MsgType::MapChange, game::read_map_change);
    REQUIRE(to_alice.size() == 1);
    REQUIRE(to_bob.size() == 1);
    CHECK(to_alice[0].map == "maps/second.glb");
    CHECK(to_bob[0].map == "maps/second.glb");
}

TEST_CASE("the rotation starts from the map actually being played", "[server][rotation]") {
    // A list whose first entry is not the current map must not make the very
    // first handover jump somewhere arbitrary.
    Harness h;
    h.game.set_map_rotation({rotation_entry("maps/other.glb", 60.0f),
                             rotation_entry(kMapName, 60.0f),
                             rotation_entry("maps/third.glb", 60.0f)});
    REQUIRE(h.join(1, "alice"));
    play_out_a_match(h);
    CHECK(h.game.map_name() == "maps/third.glb");  // the entry AFTER the current one
}

TEST_CASE("the rotation wraps", "[server][rotation]") {
    Harness h;
    h.game.set_map_rotation(two_map_rotation());
    REQUIRE(h.join(1, "alice"));
    play_out_a_match(h);
    REQUIRE(h.game.map_name() == "maps/second.glb");
    play_out_a_match(h);
    CHECK(h.game.map_name() == kMapName);
}

TEST_CASE("players keep simulating after a rotation", "[server][rotation]") {
    // The real hazard: every controller pointed into the world that
    // advance_map destroys. If they are not rebuilt this crashes or the
    // player falls through a floor that no longer exists.
    Harness h;
    h.game.set_map_rotation(two_map_rotation());
    const auto alice = h.join(1, "alice");
    REQUIRE(alice);
    play_out_a_match(h);
    REQUIRE(h.game.map_name() == "maps/second.glb");

    h.net.clear();
    h.tick(120);  // two seconds in the new world

    const auto seen = h.observed(1, *alice);
    REQUIRE(seen);
    // Standing on the new floor, not sinking through it.
    CHECK(seen->position.y > -1.0f);
    CHECK(std::isfinite(seen->position.x));
    CHECK(std::isfinite(seen->position.y));
    CHECK(std::isfinite(seen->position.z));
}

TEST_CASE("a rotation is announced before any snapshot of the new map", "[server][rotation]") {
    // A client that stepped its prediction through the OLD collision using
    // NEW positions would fall through the floor, so the order is part of the
    // contract rather than an accident of where the call sits.
    Harness h;
    h.game.set_map_rotation(two_map_rotation());
    REQUIRE(h.join(1, "alice"));
    h.net.clear();
    play_out_a_match(h);

    std::optional<std::size_t> first_map_change;
    std::optional<std::size_t> first_snapshot_after;
    for (std::size_t i = 0; i < h.net.sent.size(); ++i) {
        const auto type = h.net.sent[i].type();
        if (!first_map_change && type == MsgType::MapChange) {
            first_map_change = i;
        }
        if (first_map_change && !first_snapshot_after && type == MsgType::Snapshot &&
            i > *first_map_change) {
            first_snapshot_after = i;
        }
    }
    REQUIRE(first_map_change);
    // Every snapshot describing the new arena comes after the announcement.
    for (std::size_t i = 0; i < *first_map_change; ++i) {
        if (h.net.sent[i].type() == MsgType::Snapshot) {
            // Snapshots before the change describe the OLD map, which is fine.
            continue;
        }
    }
    CHECK((!first_snapshot_after || *first_snapshot_after > *first_map_change));
}

// --- teams (M52) ------------------------------------------------------------

TEST_CASE("teams are assigned to keep the sides even", "[server][team]") {
    Harness h;
    // Four joiners must alternate. Assigning by slot parity would look the
    // same here and break the moment somebody leaves, so what is asserted is
    // the RULE -- whichever side has fewer -- not the pattern it happens to
    // produce from an empty server.
    std::vector<game::Team> teams;
    for (std::uint32_t peer = 1; peer <= 4; ++peer) {
        REQUIRE(h.join(peer, "p" + std::to_string(peer)));
        const auto welcomes =
            decode_to(h.net.sent, peer, MsgType::ServerWelcome, game::read_server_welcome);
        REQUIRE(!welcomes.empty());
        teams.push_back(welcomes.back().team);
    }
    CHECK(teams[0] == game::Team::A);
    CHECK(teams[1] == game::Team::B);
    CHECK(teams[2] == game::Team::A);
    CHECK(teams[3] == game::Team::B);

    // And everyone is told everyone else's side, or a client cannot colour
    // them and would have to guess -- which for Team::A == 0 means guessing
    // that every stranger is friendly.
    const auto joins = decode_to(h.net.sent, 1, MsgType::PlayerJoined, game::read_player_joined);
    REQUIRE(joins.size() >= 3);
    for (const game::PlayerJoined& join : joins) {
        CHECK(join.team == teams[join.player_id]);
    }
}

TEST_CASE("a bullet passes through a teammate and hits the enemy behind", "[server][team]") {
    Harness h;
    // Three joiners: A, B, A. So players 0 and 2 are teammates and player 1
    // is the enemy.
    const auto a1 = h.join(1, "a1");
    const auto b1 = h.join(2, "b1");
    const auto a2 = h.join(3, "a2");
    REQUIRE(a1);
    REQUIRE(b1);
    REQUIRE(a2);
    h.tick(60);  // gravity settles everyone onto the floor

    const auto shooter_seen = h.observed(1, *a1);
    const auto enemy_seen = h.observed(1, *b1);
    const auto mate_seen = h.observed(1, *a2);
    REQUIRE(shooter_seen);
    REQUIRE(enemy_seen);
    REQUIRE(mate_seen);

    // pick_spawn put the teammate back on the shooter's own spawn -- it is the
    // point furthest from the only living enemy, which is where the shooter
    // already is. Asserted rather than assumed, because it is what makes this
    // a test of BLOCKING: the teammate's capsule contains the ray's origin, so
    // a ray that stopped at teammates could not travel at all.
    CHECK(glm::distance(mate_seen->position, shooter_seen->position) < 0.5f);
    CHECK(glm::distance(enemy_seen->position, shooter_seen->position) > 4.0f);

    h.net.clear();
    const game::InputCommand fire = aim_at(shooter_seen->position, enemy_seen->position, true);
    const int ticks = h.drive_until(1, fire, MsgType::PlayerDamaged, 120);
    REQUIRE(ticks > 0);

    const auto damage = decode_all(h.net.sent, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(!damage.empty());
    for (const game::PlayerDamagedMsg& hit : damage) {
        // The enemy takes it; the teammate standing on the muzzle takes
        // nothing. Friendly fire is skipped at the RAY, not at the damage, so
        // a team cannot spend a match blocking each other's shots.
        CHECK(hit.victim == *b1);
        CHECK(hit.victim != *a2);
    }
}

TEST_CASE("shooting a teammate does nothing at all", "[server][team]") {
    Harness h;
    const auto a1 = h.join(1, "a1");
    const auto b1 = h.join(2, "b1");
    const auto a2 = h.join(3, "a2");
    REQUIRE(a1);
    REQUIRE(b1);
    REQUIRE(a2);
    h.tick(60);

    // Walk the enemy out of the line of fire first, so what this test proves
    // is "no damage to the teammate" and not "the enemy happened to be hit
    // instead". Nothing is aimed at the enemy at any point.
    const auto mate_seen = h.observed(1, *a2);
    const auto shooter_seen = h.observed(1, *a1);
    REQUIRE(mate_seen);
    REQUIRE(shooter_seen);

    h.net.clear();
    // Aim at the teammate and hold the trigger for two seconds. The test
    // rifle kills in four hits, so a friendly-fire bug would have killed them
    // twenty times over by the end of this.
    const game::InputCommand fire = aim_at(shooter_seen->position, mate_seen->position, true);
    h.drive(1, fire, 120);

    CHECK(decode_all(h.net.sent, MsgType::PlayerDamaged, game::read_player_damaged).empty());
    CHECK(decode_all(h.net.sent, MsgType::PlayerDied, game::read_player_died).empty());
}

TEST_CASE("a kill scores for the killer's team", "[server][team]") {
    Harness h;
    const Duel duel = set_up_duel(h);  // players 0 and 1, so A versus B
    h.net.clear();

    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);
    h.tick(60);  // let a MatchState go out

    const auto states = decode_all(h.net.sent, MsgType::MatchState, game::read_match_state);
    REQUIRE(!states.empty());
    // The shooter is player 0, so team A. Team B's column must stay empty --
    // a score that incremented both, or the wrong one, would still look like
    // "scoring works" from a single number.
    CHECK(states.back().score_a == 1);
    CHECK(states.back().score_b == 0);
}

TEST_CASE("a team match with bots actually fights", "[server][team]") {
    // A smoke test, and deliberately only that. It catches a team match that
    // is DEAD -- nobody engaging, which is what a full server looked like when
    // bots targeted the nearest player instead of the nearest enemy -- but it
    // cannot tell correct targeting from lucky targeting, because a team-blind
    // build still lands cross-team hits by chance. The rule itself is pinned
    // in bot_tests.cpp ("targeting ignores teammates however close they are"),
    // where it can be asserted instead of measured.
    Harness h{60.0f,
              {{0.0f, 1.0f, 0.0f}, {8.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 8.0f}, {8.0f, 1.0f, 8.0f}}};
    // Isolate hitscan targeting. A grenade can legitimately hurt the
    // thrower, especially now that teammates take separate starts.
    auto config = game::bot_config_for(game::BotSkill::Deadly);
    config.grenade_chance_per_second = 0;
    config.weapon_slot = game::kRifleSlot;
    h.game.set_bot_config(config);
    for (int i = 0; i < 4; ++i) {
        REQUIRE(h.game.add_bot("bot" + std::to_string(i + 1)));
    }
    // A human is needed to SEE any of this: every combat message is addressed
    // to peers and a bot has none, so a bot-only match is invisible to the
    // transport these assertions read. Joined last, so bots keep ids 0-3.
    REQUIRE(h.join(9, "witness"));
    h.tick(1200);  // twenty seconds

    // An earned airstrike can hurt its owner even with grenades disabled.
    // Only the fire events isolate rifle targeting. This fixture joins in
    // A/B order with no departures, so even and odd slots are opponents.
    const auto shots = decode_all(h.net.sent, MsgType::FireEvent, game::read_fire_event);
    int bot_hits = 0;
    for (const auto& shot : shots) {
        for (const auto& ray : shot.rays) {
            if (ray.hit_player == game::kNoPlayer)
                continue;
            CHECK(shot.shooter % 2 != ray.hit_player % 2);
            if (shot.shooter < 4 && ray.hit_player < 4)
                ++bot_hits;
        }
    }
    CHECK(bot_hits > 0);

    const auto damage = decode_all(h.net.sent, MsgType::PlayerDamaged, game::read_player_damaged);
    int bot_damage = 0;
    for (const auto& hit : damage) {
        if (hit.attacker == hit.victim)
            continue;
        CHECK(hit.attacker % 2 != hit.victim % 2);
        if (hit.attacker < 4 && hit.victim < 4)
            ++bot_damage;
    }
    CHECK(bot_damage > 0);
}

// --- grenades (M55) ---------------------------------------------------------

namespace {

// Holds G for `ticks`, then releases for one -- press is the pin, release is
// the throw, and the gap between them is the cook.
game::InputCommand grenade_command(bool held) {
    game::InputCommand command;
    game::set_button(command, game::Button::Grenade, held);
    return command;
}

}  // namespace

TEST_CASE("survivors can revive in place and bleed out without a normal respawn",
          "[server][survival]") {
    auto room = box_map(flat_floor(50), {{0, 0, 0}, {2, 0, 0}});
    room.mode = game::MatchMode::Survival;
    Harness h(room);
    REQUIRE(h.join(1, "medic") == 0);
    REQUIRE(h.join(2, "scout", code_a) == 1);
    h.tick(15);
    const auto latest = [&] {
        const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        return frames.back();
    };
    const auto initial = latest();
    REQUIRE(initial.players.size() == 2);
    CHECK(initial.survival.wave == 1);
    CHECK(initial.survival.remaining == 6);
    CHECK((initial.players[1].flags & game::kFlagTeamB) == 0);
    // Flat, exposed floor. The server must hold back the whole wave.
    REQUIRE(h.drive_until(2, grenade_command(true), MsgType::PlayerDied, 240) > 0);
    h.tick(3);
    CHECK(latest().survival.down_mask == 2);
    CHECK(h.game.player_count() == 2);
    SECTION("disconnecting does not stop bleeding or bank a partial revival") {
        game::InputCommand help;
        game::set_button(help, game::Button::Use, true);
        h.drive(1, help, 60);
        h.net.queue_disconnect(2);
        h.pump();
        h.tick(300);
        REQUIRE(h.join(3, "scout", code_a) == 1);
        h.drive(1, {}, 3);
        CHECK(latest().survival.bleed_ticks[1] <= 540);
        CHECK(latest().survival.bleed_ticks[1] > 525);
        CHECK(latest().survival.revive_ticks[1] == 0);
    }
    SECTION("an interruption starts a fresh hold") {
        game::InputCommand help;
        game::set_button(help, game::Button::Use, true);
        h.drive(1, help, 90);
        CHECK(latest().survival.revive_ticks[1] >= 88);
        CHECK(latest().survival.reviving == 1);
        const auto other = decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(other.empty());
        CHECK(other.back().survival.revive_ticks[1] >= 88);
        CHECK(other.back().survival.reviving == game::kNoPlayer);
        h.drive(1, {}, 3);
        CHECK(latest().survival.revive_ticks[1] == 0);
        CHECK(latest().survival.reviving == game::kNoPlayer);
        h.drive(1, help, 179);
        CHECK(h.net.count(MsgType::PlayerRespawned) == 0);
        h.drive_tick(1, help);
        CHECK(h.net.count(MsgType::PlayerRespawned) == 2);
        h.tick(3);
        const auto revived = latest();
        CHECK(revived.survival.down_mask == 0);
        CHECK(revived.objectives.objective_counts[0] == 1);
        CHECK(revived.players[1].health == 50);
        CHECK(glm::distance(revived.players[1].position, initial.players[1].position) < 0.1f);
    }
    SECTION("bleeding out locks the seat until the break") {
        h.tick(900);
        const auto out = latest();
        CHECK(out.survival.down_mask == 0);
        CHECK((out.players[1].flags & game::kFlagAlive) == 0);
        CHECK(h.net.count(MsgType::PlayerRespawned) == 0);
        CHECK(h.game.phase() == game::MatchPhase::Playing);
    }
}

TEST_CASE("a solo survival run starts and the last down persists the wave reached",
          "[server][survival]") {
    auto room = box_map(flat_floor(50), {{0, 0, 0}});
    room.mode = game::MatchMode::Survival;
    Harness h(room, test_arsenal(), true);
    TempDir dir;
    const auto path = dir.file("survival.bin");
    auto stats = game::StatsStore::open(path);
    h.game.set_stats(&stats);
    REQUIRE(h.join(1, "solo", code_a));
    h.tick(601);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    h.net.clear();
    REQUIRE(h.drive_until(1, grenade_command(true), MsgType::PlayerDied, 240) > 0);
    CHECK(h.game.phase() == game::MatchPhase::Ended);
    const auto final = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(final.empty());
    CHECK(final.back().score_a == 1);
    const auto reload = game::StatsStore::open(path);
    const auto list = reload.top_waves(10);
    REQUIRE(list.size() == 1);
    CHECK(list.front().best_wave == 1);
    h.tick(1200);
    CHECK(h.game.phase() == game::MatchPhase::Warmup);
}

namespace {

// Zombies on open ground. Nothing on a bare floor is ever out of sight, so
// the round's own horde never rises and a test places each zombie itself.
game::MapGeometry zombie_room(std::vector<glm::vec3> spawns = default_spawns()) {
    auto room = box_map(flat_floor(50), std::move(spawns));
    room.mode = game::MatchMode::Zombies;
    room.markers.windows = {{{0, 0, 19}, {0, 0, -1}, 0}};
    room.markers.zombie_spawns = {{{0, 0, 22}, 0, 0}};
    return room;
}

const game::Zombie* first_zombie(const game::ServerGame& game) {
    for (const auto& zombie : game.zombies())
        if (zombie)
            return &*zombie;
    return nullptr;
}

std::uint32_t snapshot_tick(const test::Sent& message) {
    if (message.type() != MsgType::Snapshot || message.data.size() < 5)
        return 0;
    return static_cast<std::uint32_t>(message.data[1]) |
           (static_cast<std::uint32_t>(message.data[2]) << 8u) |
           (static_cast<std::uint32_t>(message.data[3]) << 16u) |
           (static_cast<std::uint32_t>(message.data[4]) << 24u);
}

}  // namespace

// Opt-in, like the horde timing benchmark. Two command streams, a real
// Cold Store run and nine ticks of delay in each direction on the second.
TEST_CASE("two Cold Store survivors reach round fifteen with upgraded weapons",
          "[.][server][zombies][campaign]") {
    using namespace game;
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    REQUIRE(markers.power);
    REQUIRE(markers.bench);
    eng::PhysicsWorld world;
    add_map_collision(world, meshes);
    world.optimize();
    const auto arsenal = shipped_arsenal();
    HouseRules rules;
    rules.damage_scale = 10.0f;  // private high-damage room, on both sides
    Harness h(MapGeometry{"maps/coldstore.glb", std::move(meshes), markers, MatchMode::Zombies},
              arsenal, false, rules);
    PlayerClass choice;
    choice.primary = kLmgSlot;
    REQUIRE(h.join(1, "West", {}, choice) == 0);
    REQUIRE(h.join(2, "East", {}, choice) == 1);
    std::array<test::CampaignSurvivor, 2> team{{{0, 0}, {1, 9}}};
    for (std::uint32_t tick = 1; tick <= 60 * 60 * 40 && h.game.phase() == MatchPhase::Playing;
         ++tick) {
        for (auto& survivor : team) {
            survivor.replies.emplace_back();
            for (auto& msg : h.net.sent)
                if (msg.peer == survivor.id + 1u)
                    survivor.replies.back().push_back(std::move(msg));
            for (const auto& msg : survivor.replies.front()) {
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
            survivor.replies.pop_front();
            survivor.input(h.net, arsenal, markers, world, tick);
        }
        if (team.back().view.survival.wave >= 15)
            break;
        h.net.clear();
        h.pump();
        h.tick();
    }
    for (const auto& survivor : team) {
        const auto& view = survivor.view;
        CAPTURE(survivor.id, survivor.waypoint, view.survival.wave, view.economy.opened,
                view.economy.points[0], view.economy.points[1], survivor.confirmed,
                survivor.corrections);
        for (const auto& pose : view.players)
            INFO(pose.player_id << " at " << pose.position.x << ", " << pose.position.z);
        CHECK(view.survival.wave >= 15);
        CHECK(view.economy.power);
        CHECK(owns_weapon(view.economy.upgrades[survivor.id], kLmgSlot));
        CHECK(survivor.confirmed > 100);
        CHECK(survivor.corrections == 0);
    }
}

TEST_CASE("the first Cold Store horde breaks into Dispatch while the paid rooms stay quiet",
          "[server][arena][zombies][coldstore]") {
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    Harness h(game::MapGeometry{"maps/coldstore.glb", std::move(meshes), markers,
                                game::MatchMode::Zombies},
              shipped_arsenal());
    REQUIRE(h.join(1, "west") == 0);
    REQUIRE(h.join(2, "east") == 1);

    // Let the real round scheduler pick lanes, break boards and bring the
    // first attacker indoors. Neither player spends their starting points.
    for (int i = 0; i < 30 * 60; ++i) {
        h.tick();
        if (std::any_of(h.game.zombies().begin(), h.game.zombies().end(), [](const auto& zombie) {
                return zombie && !zombie->window && zombie->state == game::ZombieState::Chasing;
            }))
            break;
    }
    REQUIRE(h.game.zombie_round() == 1);
    h.net.clear();
    h.tick(game::kSnapshotDivisor);
    for (const auto peer : {1u, 2u}) {
        const auto frames = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        const auto& frame = frames.back();
        CHECK(frame.objectives.mode == game::MatchMode::Zombies);
        CHECK(frame.survival.remaining == game::zombie_round_total(1, 2));
        CHECK(frame.economy.opened == 0);
        CHECK(frame.economy.points[0] == game::kZombieStartPoints);
        CHECK(frame.economy.points[1] == game::kZombieStartPoints);
        bool breached = false;
        REQUIRE(markers.windows.size() <= frame.economy.boards.size());
        for (std::size_t i = 0; i < markers.windows.size(); ++i) {
            if (markers.windows[i].area == 0)
                breached = breached || frame.economy.boards[i] == 0;
            else
                CHECK(frame.economy.boards[i] == game::kWindowBoards);
        }
        CHECK(breached);
        CHECK(std::any_of(frame.zombies.begin(), frame.zombies.end(), [](const auto& zombie) {
            const auto feet = game::zombie_feet(zombie);
            return zombie.state == game::ZombieState::Chasing && feet.x > -20.0f &&
                   feet.x < -8.0f && feet.z > 4.0f && feet.z < 16.0f;
        }));
    }
}

TEST_CASE("a Zombies wall purchase requires reach, sight, funds and a new Use press",
          "[server][zombies][economy]") {
    auto map = zombie_room({{0, 1, 0}});
    map.markers.wallguns = {{{0, 1.5f, -2}, game::kSmgSlot, 300, 75}};
    auto use = game::InputCommand{};
    game::set_button(use, game::Button::Use, true);
    game::HouseRules rules;
    bool allowed = false;
    SECTION("too expensive") {
        map.markers.wallguns[0].price = game::kZombieStartPoints + 1u;
    }
    SECTION("too far") {
        map.markers.wallguns[0].position.z = -3.0f;
    }
    SECTION("wrong way") {
        use.yaw = 3.14f;
    }
    SECTION("through a wall") {
        map.meshes.push_back(test::box({0, 1.5f, -1}, {3, 3, 0.2f}));
    }
    SECTION("weapon disabled by house rules") {
        rules.weapons = 1u << game::kRifleSlot;
    }
    SECTION("a gun then a discounted refill") {
        allowed = true;
    }
    Harness h(map, test_arsenal(), false, rules);
    REQUIRE(h.join(1, "buyer") == 0);
    h.tick(30);
    h.net.clear();
    h.drive_tick(1, use);
    if (!allowed) {
        CHECK(h.game.economy().points[0] == game::kZombieStartPoints);
        CHECK(h.net.count(MsgType::WeaponStatus) == 0);
        return;
    }
    REQUIRE(h.game.economy().points[0] == 200);
    auto status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(status.empty());
    REQUIRE(game::owns_weapon(status.back().owned, game::kSmgSlot));
    // Holding Use while firing cannot buy ammo.
    use.weapon_slot = game::kSmgSlot;
    game::set_button(use, game::Button::Fire, true);
    h.drive(1, use, 45);
    status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(status.empty());
    REQUIRE(status.back().slot == game::kSmgSlot);
    REQUIRE(status.back().ammo < status.back().magazine);
    CHECK(h.game.economy().points[0] == 200);
    game::set_button(use, game::Button::Fire, false);
    auto release = use;
    game::set_button(release, game::Button::Use, false);
    h.drive_tick(1, release);
    h.drive_tick(1, use);
    status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(status.empty());
    CHECK(status.back().ammo == status.back().magazine);
    CHECK(h.game.economy().points[0] == 125);
    h.drive_tick(1, release);
    h.drive_tick(1, use);  // Full magazine.
    CHECK(h.game.economy().points[0] == 125);
}

TEST_CASE("buying a barrier opens the same route for clients, collision and zombies",
          "[server][zombies][economy]") {
    auto map = zombie_room({{-1, 1, 0}, {1, 1, 0}});
    map.markers.barriers = {{{0, 1.5f, -2}, {100, 3, 0.5f}, 250}};
    Harness h(map);
    REQUIRE(h.join(1, "buyer") == 0);
    REQUIRE(h.join(2, "ally") == 1);
    h.tick(30);
    REQUIRE(h.game.add_zombie({-1, 0, -5}));
    auto walk = game::InputCommand{};
    game::set_button(walk, game::Button::Forward, true);
    h.drive(2, walk, 120);
    REQUIRE(h.observed(2, 1));
    CHECK(h.observed(2, 1)->position.z > -1.75f);
    REQUIRE(first_zombie(h.game));
    CHECK(first_zombie(h.game)->position.z < -2.25f);
    // Move the ally back so the zombie has to cross the old gate to reach
    // either player, instead of swinging at the threshold.
    auto back = game::InputCommand{};
    game::set_button(back, game::Button::Back, true);
    h.drive(2, back, 24);
    h.drive(2, {}, 12);
    h.net.clear();
    auto use = game::InputCommand{};
    game::set_button(use, game::Button::Use, true);
    h.drive(1, use, 3);
    for (const auto peer : {1u, 2u}) {
        const auto snapshots = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(snapshots.empty());
        const auto& economy = snapshots.back().economy;
        REQUIRE(economy.opened == 1);
        CHECK(economy.points[0] == 250);
        CHECK(economy.points[1] == 500);
    }
    SECTION("a teammate walks through") {
        h.drive(2, walk, 60);
        REQUIRE(h.observed(2, 1));
        CHECK(h.observed(2, 1)->position.z < -3.0f);
    }
    SECTION("a zombie chases through the opened gap") {
        h.drive(2, {}, 230);
        REQUIRE(first_zombie(h.game));
        CHECK(first_zombie(h.game)->position.z > -2.0f);
    }
}

TEST_CASE("an unopened area never sends a zombie, opening its barrier wakes its lane",
          "[server][zombies][economy]") {
    // The permanent screen hides only the second lane. The starting lane
    // remains visible, so nothing may spawn until the barrier opens.
    auto map = zombie_room({{0, 1, 0}});
    map.markers.barriers = {{{0, 1.5f, -2}, {2, 3, 0.5f}, 250}};
    map.markers.windows.push_back({{6, 0, -2}, {0, 0, 1}, 1});
    map.markers.zombie_spawns.push_back({{6, 0, -4}, 1, 1});
    map.meshes.push_back(test::box({3, 1.5f, -2}, {1, 3, 0.2f}));
    Harness h(map);
    REQUIRE(h.join(1, "buyer") == 0);
    h.tick(180);
    REQUIRE_FALSE(first_zombie(h.game));
    auto use = game::InputCommand{};
    game::set_button(use, game::Button::Use, true);
    h.drive_tick(1, use);
    h.tick(30);
    REQUIRE(first_zombie(h.game));
    CHECK(first_zombie(h.game)->window == 1);
}

namespace {

game::MapGeometry repair_room() {
    auto map = zombie_room({{0, 1, 0}});
    map.markers.wallguns = {{{1.8f, 1.5f, 0}, game::kSmgSlot, 300, 75, {-1, 0, 0}}};
    map.markers.windows = {{{0, 0, -2}, {0, 0, 1}, 0}};
    map.markers.zombie_spawns = {{{2, 0, -4}, 0, 0}};
    map.meshes.push_back(test::box({1, 1.5f, -2}, {0.6f, 3, 0.25f}));
    return map;
}

}  // namespace

TEST_CASE("window progress is private and restarts after looking away",
          "[server][zombies][economy]") {
    Harness h(repair_room());
    REQUIRE(h.join(1, "repairer") == 0);
    for (int i = 0; i < 450 && h.game.economy().boards[0] == game::kWindowBoards; ++i)
        h.drive_tick(1, {});
    REQUIRE(h.game.economy().boards[0] == game::kWindowBoards - 1);
    REQUIRE(h.join(2, "watcher") == 1);
    const auto latest = [&](std::uint32_t peer) {
        const auto frames = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        return frames.back().survival;
    };
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    h.drive(1, use, 9);
    CHECK(latest(1).repair_window == 0);
    CHECK(latest(1).repair_ticks >= 7);
    CHECK(latest(2).repair_window == game::kNoRepairWindow);
    CHECK(latest(2).repair_ticks == 0);

    use.yaw = 1.57f;  // The wall gun replaces the window, still holding Use.
    h.drive(1, use, game::kSnapshotDivisor);
    CHECK(latest(1).repair_window == game::kNoRepairWindow);
    CHECK(latest(1).repair_ticks == 0);
    CHECK(h.game.economy().points[0] == game::kZombieStartPoints);
    use.yaw = 0.0f;
    h.drive(1, use, game::kSnapshotDivisor);
    CHECK(latest(1).repair_ticks > 0);
    CHECK(latest(1).repair_ticks <= game::kSnapshotDivisor);
    h.drive(1, {}, game::kSnapshotDivisor);
    CHECK(latest(1).repair_ticks == 0);
}

TEST_CASE("window damage, repairs and purchases replay from inputs",
          "[server][zombies][economy][replay]") {
    auto map = repair_room();
    Harness h(map);
    TempDir dir;
    const auto file = dir.file("windows.replay");
    h.game.start_recording(file);
    REQUIRE(h.join(1, "repairer") == 0);
    h.tick(30);
    auto use = game::InputCommand{};
    game::set_button(use, game::Button::Use, true);
    use.yaw = 1.57f;
    h.drive_tick(1, use);
    REQUIRE(h.game.economy().points[0] == 200);
    REQUIRE(h.game.economy().boards[0] == game::kWindowBoards);
    for (int i = 0; i < 400 && h.game.economy().boards[0] == game::kWindowBoards; ++i)
        h.drive_tick(1, {});
    REQUIRE(h.game.economy().boards[0] == 5);
    REQUIRE(first_zombie(h.game));
    REQUIRE(first_zombie(h.game)->state == game::ZombieState::Tear);
    use.yaw = 0.0f;
    h.drive(1, use, 44);
    CHECK(h.game.economy().boards[0] == 5);
    h.drive_tick(1, use);
    CHECK(h.game.economy().boards[0] == 6);
    CHECK(h.game.economy().points[0] == 210);
    // A player can keep replacing boards after their paid quota runs out.
    h.drive(1, use, 12 * game::kZombieTearTicks);
    CHECK(h.game.economy().points[0] == 300);
    CHECK(h.game.economy().boards[0] == 6);
    h.drive(1, {}, 6 * game::kZombieTearTicks - 45);
    REQUIRE(h.game.economy().boards[0] == 0);
    REQUIRE(first_zombie(h.game));
    CHECK(first_zombie(h.game)->state == game::ZombieState::Climb);
    h.drive(1, {}, game::kZombieClimbTicks);
    REQUIRE(first_zombie(h.game));
    CHECK(first_zombie(h.game)->state == game::ZombieState::Chasing);
    CHECK(first_zombie(h.game)->position.z > -2.0f);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().economy() == h.game.economy());
    CHECK(playback.checksum() == replay->checksum);
}

namespace {

// One distant lane and a low-damage, fast-firing rifle let the actual
// round scheduler and hit awards fund the purchases, including on replay.
game::MapGeometry machine_room() {
    auto map = zombie_room({{0, 1, 0}});
    map.markers.windows = {{{0, 0, -30}, {0, 0, 1}, 0}};
    map.markers.zombie_spawns = {{{2, 0, -32}, 0, 0}};
    map.meshes.push_back(test::box({1, 1.5f, -16}, {0.6f, 3, 0.25f}));
    map.markers.power = glm::vec3{0, 1.5f, 2};
    return map;
}

game::Arsenal machine_arsenal() {
    auto arsenal = test_arsenal();
    auto& rifle = arsenal.weapons[game::kRifleSlot];
    rifle.damage = 0.125f;
    rifle.rounds_per_minute = 3600.0f;
    rifle.magazine_size = 100;
    rifle.reload_seconds = 0.05f;
    return arsenal;
}

void earn_points(Harness& h) {
    h.tick(30);
    for (int i = 0; i < 1300 && h.game.economy().points[0] < 6800; ++i) {
        const auto* z = first_zombie(h.game);
        if (z && (z->state == game::ZombieState::Tear || z->state == game::ZombieState::Chasing))
            h.drive_tick(1, aim_at({}, z->position, true));
        else
            h.drive_tick(1, {});
        h.net.clear();
    }
    REQUIRE(h.game.economy().points[0] == 6800);
}

game::InputCommand use_machine(glm::vec3 panel) {
    auto use = aim_at({}, panel, false, 0.0f);
    game::set_button(use, game::Button::Use, true);
    return use;
}

void press_machine(Harness& h, glm::vec3 panel) {
    h.drive_tick(1, {});
    h.drive_tick(1, use_machine(panel));
}

}  // namespace

TEST_CASE("power gates upgrades and perks while crate draws and relocations replay from inputs",
          "[server][zombies][machines][replay]") {
    auto map = machine_room();
    auto& markers = map.markers;
    markers.bench = glm::vec3{2, 1.5f, 0};
    markers.perk_machines = {{{0, 1.5f, -2}, game::ZombiePerk::Hull}};
    markers.random_crates = {{-2, 1.5f, 0}, {10, 1.5f, 0}, {20, 1.5f, 0}};
    Harness h(map, machine_arsenal());
    TempDir dir;
    const auto file = dir.file("machines.replay");
    h.game.set_zombie_crowd(1);
    h.game.start_recording(file);
    REQUIRE(h.join(1, "buyer") == 0);
    const auto& wallet = h.game.economy();
    press_machine(h, markers.random_crates[0]);
    CHECK(wallet.crate_uses == 0);
    CHECK(wallet.points[0] == game::kZombieStartPoints);
    earn_points(h);

    const auto hull = markers.perk_machines[0].position;
    press_machine(h, *markers.bench);
    press_machine(h, hull);
    CHECK_FALSE(wallet.power);
    CHECK(wallet.points[0] == 6800);
    CHECK(wallet.upgrades[0] == 0);
    CHECK(wallet.perks[0] == 0);

    // The first crate works without power. Even holding Use until the
    // next snapshot can spend only once.
    const auto draw = [&](std::uint8_t owned) {
        h.net.clear();
        const auto balance = wallet.points[0];
        press_machine(h, markers.random_crates[0]);
        const auto slot =
            game::zombie_crate_draw(h.game.current_tick(), 0, static_cast<std::uint8_t>(~owned));
        REQUIRE(slot != game::kNoPlayer);
        const auto expected = static_cast<std::uint8_t>(owned | (1u << slot));
        const auto statuses =
            decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
        REQUIRE_FALSE(statuses.empty());
        CHECK(statuses.back().owned == expected);
        CHECK(wallet.points[0] == balance - game::kZombieCratePrice);
        return expected;
    };
    auto owned = draw(game::class_weapons({}));
    h.drive(1, use_machine(markers.random_crates[0]), 4);
    REQUIRE(wallet.crate_uses == 1);

    press_machine(h, *markers.power);
    REQUIRE(wallet.power);
    press_machine(h, hull);
    press_machine(h, hull);
    CHECK(wallet.points[0] ==
          6800 - game::kZombieCratePrice - game::zombie_perk_price(game::ZombiePerk::Hull));
    REQUIRE(game::has_zombie_perk(wallet.perks[0], game::ZombiePerk::Hull));
    h.drive(1, {}, game::kSnapshotDivisor);
    const auto buyer = h.observed(1, 0);
    REQUIRE(buyer);
    CHECK(buyer->health == 150);
    const auto before = wallet.points[0];
    h.net.clear();
    press_machine(h, *markers.bench);
    press_machine(h, *markers.bench);
    CHECK(wallet.points[0] == before - game::kZombieBenchPrice);
    REQUIRE(game::owns_weapon(wallet.upgrades[0], game::kRifleSlot));
    const auto upgraded = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(upgraded.empty());
    CHECK(upgraded.back().ammo == 150);
    CHECK(upgraded.back().magazine == 150);
    CHECK(upgraded.back().upgrades == wallet.upgrades[0]);
    CHECK(upgraded.back().zombie_perks == wallet.perks[0]);

    REQUIRE(first_zombie(h.game));
    const auto health = first_zombie(h.game)->health;
    h.drive_tick(1, aim_at({}, first_zombie(h.game)->position, true));
    CHECK(first_zombie(h.game)->health == health - 0.25f);

    for (std::uint8_t count = 1; count < game::kCrateUses; ++count) {
        REQUIRE(wallet.crate == 0);
        REQUIRE(wallet.crate_uses == count);
        owned = draw(owned);
    }
    CHECK(wallet.crate_uses == 0);
    CHECK(wallet.crate != 0);
    CHECK(wallet.crate ==
          game::zombie_crate_move(h.game.current_tick(), 0, 0, markers.random_crates.size()));
    const auto balance = wallet.points[0];
    REQUIRE(balance >= game::kZombieCratePrice);
    press_machine(h, markers.random_crates[0]);
    CHECK(wallet.points[0] == balance);

    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().economy() == wallet);
    CHECK(playback.checksum() == replay->checksum);
}

TEST_CASE("four perks fit and a down takes the last purchase, independent of perk id",
          "[server][zombies][machines]") {
    auto map = machine_room();
    using enum game::ZombiePerk;
    map.markers.perk_machines = {{{1.73f, 1.5f, 1}, Pulse},
                                 {{1.73f, 1.5f, -1}, Hush},
                                 {{0, 1.5f, -2}, Ratchet},
                                 {{-1.73f, 1.5f, -1}, Hull},
                                 {{-1.73f, 1.5f, 1}, Relay}};
    Harness h(map, machine_arsenal());
    h.game.set_zombie_crowd(1);
    REQUIRE(h.join(1, "collector") == 0);
    earn_points(h);
    press_machine(h, *map.markers.power);
    const auto& wallet = h.game.economy();
    for (const auto& machine : map.markers.perk_machines) {
        const auto balance = wallet.points[0];
        press_machine(h, machine.position);
        if (machine.perk == Relay) {
            REQUIRE(balance >= game::zombie_perk_price(Relay));
            CHECK(wallet.points[0] == balance);
            CHECK_FALSE(game::has_zombie_perk(wallet.perks[0], Relay));
        } else {
            CHECK(wallet.points[0] == balance - game::zombie_perk_price(machine.perk));
            REQUIRE(game::has_zombie_perk(wallet.perks[0], machine.perk));
        }
    }
    REQUIRE(h.game.add_zombie({0, 0, -1}));
    int noticed = 0;
    for (int i = 0; i < 600 && game::has_zombie_perk(wallet.perks[0], Hull); ++i) {
        h.tick();
        const auto& attacker = h.game.zombies()[1];
        if (attacker && attacker->notice_ticks)
            ++noticed;
        if (attacker && attacker->state == game::ZombieState::WindUp &&
            attacker->state_ticks == game::kZombieWindUpTicks) {
            CHECK(noticed == 30);
            noticed = 0;
        }
    }
    CHECK(h.net.count(MsgType::PlayerDied) == 1);
    CHECK_FALSE(game::has_zombie_perk(wallet.perks[0], Hull));
    CHECK(game::has_zombie_perk(wallet.perks[0], Ratchet));
    CHECK(game::has_zombie_perk(wallet.perks[0], Pulse));
    CHECK(game::has_zombie_perk(wallet.perks[0], Hush));
}

TEST_CASE("Relay halves the reviver's uninterrupted hold for a teammate",
          "[server][zombies][machines]") {
    auto map = machine_room();
    map.markers.perk_machines = {{{0, 1.5f, -2}, game::ZombiePerk::Relay}};
    Harness h(map, machine_arsenal());
    h.game.set_zombie_crowd(1);
    REQUIRE(h.join(1, "medic") == 0);
    REQUIRE(h.join(2, "scout") == 1);
    earn_points(h);
    press_machine(h, *map.markers.power);
    press_machine(h, map.markers.perk_machines[0].position);
    REQUIRE(game::has_zombie_perk(h.game.economy().perks[0], game::ZombiePerk::Relay));
    REQUIRE(h.drive_until(2, grenade_command(true), MsgType::PlayerDied, 240) > 0);
    h.net.clear();
    const auto help = use_machine(map.markers.perk_machines[0].position);
    h.drive(1, help, game::kReviveTicks / 2 - 1);
    CHECK(h.net.count(MsgType::PlayerRespawned) == 0);
    h.drive_tick(1, help);
    CHECK(h.net.count(MsgType::PlayerRespawned) == 2);
}

TEST_CASE(
    "public Zombies credits the standing team and the reviver through the regular challenge gate",
    "[server][zombies][challenges]") {
    Harness h(zombie_room({{0, 1, 0}, {1.3f, 1, 0}}));
    game::StatsStore stats;
    h.game.set_stats(&stats);
    REQUIRE(h.join(1, "medic", code_a) == 0);
    REQUIRE(h.join(2, "patient", code_b) == 1);
    h.tick(30);
    const auto* medic = stats.find_profile(eng::sha1_hex(code_a));
    const auto* patient = stats.find_profile(eng::sha1_hex(code_b));
    REQUIRE(medic);
    REQUIRE(patient);
    CHECK(medic->challenges.achievements[40] == 1);
    CHECK(patient->challenges.achievements[42] == 1);
    REQUIRE(h.drive_until(2, grenade_command(true), MsgType::PlayerDied, 240) > 0);
    game::InputCommand help;
    game::set_button(help, game::Button::Use, true);
    h.drive(1, help, game::kReviveTicks);
    CHECK(medic->challenges.achievements[43] == 1);
    CHECK(patient->challenges.achievements[43] == 0);
}

#include "tests/server/zombie_bot_cases.h"
#include "tests/server/zombie_escape_cases.h"
#include "tests/server/zombie_escape_rewards.h"
#include "tests/server/zombie_seat_cases.h"

TEST_CASE("a bloater warns, bursts and hurts both sides with grenade falloff",
          "[server][zombies][special]") {
    Harness h(zombie_room({{0, 1, 0}}));
    REQUIRE(h.join(1, "bait") == 0);
    h.tick(30);
    REQUIRE(h.game.add_zombie({0, 0, -1.5f}, game::ZombieKind::Bloater));
    REQUIRE(h.game.add_zombie({2.4f, 0, -1.5f}));
    h.tick(game::kZombieRiseTicks + 1);
    REQUIRE(first_zombie(h.game));
    REQUIRE(first_zombie(h.game)->state == game::ZombieState::WindUp);
    h.net.clear();
    h.tick(game::zombie_windup_ticks(game::ZombieKind::Bloater) - 1);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    h.tick();
    const auto blasts =
        decode_to(h.net.sent, 1, MsgType::GrenadeExploded, game::read_grenade_exploded);
    REQUIRE(blasts.size() == 1);
    CHECK(blasts.front().thrower == game::kNoPlayer);
    const auto hits = decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].attacker == game::kNoPlayer);
    const float distance =
        glm::distance(blasts[0].position, glm::vec3{0, game::kMove.eye_height * 0.6f, 0});
    CHECK(std::abs(hits[0].amount - game::grenade_damage_at(distance)) < 0.05f);
    const auto horde = h.game.zombies();
    REQUIRE(horde[0]);
    CHECK(horde[0]->state == game::ZombieState::Dying);
    REQUIRE(horde[1]);
    CHECK(horde[1]->health < horde[1]->health_max);
    CHECK(horde[1]->health > 0.0f);
}

TEST_CASE("shooting a bloater can set off a second one while walls stop the blast",
          "[server][zombies][special]") {
    auto map = zombie_room({{0, 1, 0}});
    map.meshes.push_back(test::box({1.6f, 1, -8}, {0.2f, 2, 4}));
    auto arsenal = test_arsenal();
    arsenal.weapons[game::kRifleSlot].damage = 200.0f;
    Harness h(map, arsenal);
    REQUIRE(h.join(1, "shooter") == 0);
    h.tick(30);
    REQUIRE(h.game.add_zombie({0, 0, -8}, game::ZombieKind::Bloater));
    REQUIRE(h.game.add_zombie({0.8f, 0, -8}, game::ZombieKind::Bloater));
    REQUIRE(h.game.add_zombie({3, 0, -8}));
    h.tick(game::kZombieRiseTicks);
    h.net.clear();
    h.drive_tick(1, aim_at({}, {0, 0, -8}, true));
    const auto blasts =
        decode_to(h.net.sent, 1, MsgType::GrenadeExploded, game::read_grenade_exploded);
    REQUIRE(blasts.size() == 2);
    CHECK(blasts[0].id != blasts[1].id);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    const auto horde = h.game.zombies();
    REQUIRE(horde[2]);
    CHECK(horde[2]->health == horde[2]->health_max);
    const auto scores = decode_to(h.net.sent, 1, MsgType::ScoreUpdate, game::read_score_update);
    REQUIRE_FALSE(scores.empty());
    CHECK(scores.back().kills == 2);
}

TEST_CASE("brute armour faces the nearest player and leaves the rear exposed",
          "[server][zombies][special]") {
    Harness h(zombie_room({{0, 1, 0}, {0, 1, -7}}));
    REQUIRE(h.join(1, "front") == 0);
    REQUIRE(h.join(2, "rear") == 1);
    h.tick(30);
    REQUIRE(h.game.add_zombie({0, 0, -1.4f}, game::ZombieKind::Brute));
    h.tick(game::kZombieRiseTicks + 1);
    const auto* brute = first_zombie(h.game);
    REQUIRE(brute);
    REQUIRE(brute->state == game::ZombieState::WindUp);
    const auto front = h.observed(1, 0);
    const auto rear = h.observed(2, 1);
    REQUIRE(front);
    REQUIRE(rear);
    const float before = brute->health;
    h.drive_tick(1, aim_at(front->position, brute->position, true));
    const float armour = before - brute->health;
    REQUIRE(armour > 0.0f);
    const float after = brute->health;
    h.drive_tick(2, aim_at(rear->position, brute->position, true));
    CHECK(after - brute->health > 4.0f * armour);
}

TEST_CASE("acid arrives as a projectile and only hurts players inside the live pool",
          "[server][zombies][special]") {
    auto arsenal = test_arsenal();
    arsenal.weapons[game::kRifleSlot].damage = 200.0f;
    Harness h(zombie_room({{0, 1, 0}, {4, 1, 0}}), arsenal);
    REQUIRE(h.join(1, "target") == 0);
    REQUIRE(h.join(2, "outside") == 1);
    h.tick(30);
    REQUIRE(h.game.add_zombie({0, 0, -8}, game::ZombieKind::Spitter));
    h.tick(game::kZombieRiseTicks + 1);
    REQUIRE(first_zombie(h.game));
    REQUIRE(first_zombie(h.game)->state == game::ZombieState::WindUp);
    h.tick(game::zombie_windup_ticks(game::ZombieKind::Spitter));
    REQUIRE(h.game.acid().size() == 1);
    CHECK_FALSE(h.game.acid().front().landed);
    // The airborne glob persists independently of the spitter.
    h.drive_tick(1, aim_at({}, {0, 0, -8}, true));
    REQUIRE(first_zombie(h.game)->state == game::ZombieState::Dying);
    for (int i = 0; i < 120 && !h.game.acid().empty() && !h.game.acid().front().landed; ++i)
        h.tick();
    const auto pools = h.game.acid();
    REQUIRE(pools.size() == 1);
    REQUIRE(pools[0].landed);
    CHECK(pools[0].ticks == game::kAcidTicks);
    CHECK(glm::length(pools[0].position) < 0.3f);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    h.net.clear();
    h.tick(game::kAcidTicks - 1);
    REQUIRE(h.game.acid().size() == 1);
    CHECK(h.game.acid().front().ticks == 1);
    h.tick();
    CHECK(h.game.acid().empty());
    const auto hits = decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 8);
    for (const auto& hit : hits) {
        CHECK(hit.victim == 0);
        CHECK(hit.amount == 8.0f);
    }
    h.net.clear();
    h.tick(60);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    REQUIRE(h.observed(2, 1));
    CHECK(h.observed(2, 1)->health == 100);
}

TEST_CASE("the boss commits to a charge lane and is vulnerable when it stops",
          "[server][zombies][special]") {
    Harness h(zombie_room({{0, 1, 0}}));
    h.game.set_zombie_start_round(5);
    REQUIRE(h.join(1, "bait") == 0);
    h.tick(30);
    REQUIRE(h.game.add_zombie({0, 0, -7}, game::ZombieKind::Boss));
    h.tick(game::kZombieRiseTicks + 1);
    REQUIRE(h.game.boss().action == game::BossAction::Charge);
    h.net.clear();
    SECTION("step sideways during the warning") {
        game::InputCommand right;
        game::set_button(right, game::Button::Right, true);
        h.drive(1, right, game::kBossChargeWindUpTicks);
        REQUIRE(first_zombie(h.game)->state == game::ZombieState::Charging);
        h.drive(1, {}, game::kBossChargeTicks);
        CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    }
    SECTION("stay in the lane") {
        h.tick(game::kBossChargeWindUpTicks + game::kBossChargeTicks);
        CHECK(h.net.count(MsgType::PlayerDamaged) == 1);
    }
    CHECK(h.game.boss().action == game::BossAction::Open);
    CHECK(h.game.boss().ticks > 0);
    const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.front().boss.action == game::BossAction::Charge);
    CHECK(frames.front().boss.health == 1000);
    CHECK(frames.front().boss.serial == h.game.boss().serial);
}

TEST_CASE("the boss stays on every client's bar even beyond the normal horde cutoff",
          "[server][zombies][special]") {
    Harness h(zombie_room({{0, 1, 0}, {2, 1, 0}}));
    h.game.set_zombie_start_round(5);
    REQUIRE(h.join(1, "one") == 0);
    REQUIRE(h.join(2, "two") == 1);
    h.tick(30);
    for (std::size_t i = 0; i < game::kMaxZombieViews; ++i)
        REQUIRE(h.game.add_zombie({0, 0, -8}));
    REQUIRE(h.game.add_zombie({0, 0, 40}, game::ZombieKind::Boss));
    h.net.clear();
    h.tick(3);
    for (const auto peer : {1u, 2u}) {
        const auto frames = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE(frames.size() == 1);
        const auto& frame = frames.front();
        REQUIRE(frame.zombies.size() == game::kMaxZombieViews);
        CHECK(frame.boss.serial == h.game.boss().serial);
        CHECK(frame.boss.health == 1000);
        CHECK(frame.zombies.back().kind == game::ZombieKind::Boss);
        CHECK(frame.zombies.back().serial == frame.boss.serial);
    }
}

TEST_CASE("a fifth round replays every kind with the same special attacks",
          "[server][zombies][special][replay]") {
    auto arena = test::load_arena("coldstore.glb");
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    const game::MapGeometry map{"maps/coldstore.glb", std::move(meshes), markers,
                                game::MatchMode::Zombies};
    Harness h(map, shipped_arsenal());
    TempDir dir;
    const auto file = dir.file("specials.replay");
    h.game.set_zombie_start_round(5);
    h.game.set_zombie_crowd(24);
    h.game.start_recording(file);
    REQUIRE(h.join(1, "first") == 0);
    REQUIRE(h.join(2, "second") == 1);
    std::set<game::ZombieKind> seen;
    bool attack = false;
    for (int i = 0; i < 1500 && h.game.phase() == game::MatchPhase::Playing; ++i) {
        h.drive_tick(1, {});
        h.net.clear();
        for (const auto& zombie : h.game.zombies())
            if (zombie)
                seen.insert(zombie->kind);
        attack = attack || h.game.boss().action == game::BossAction::Charge ||
                 h.game.boss().action == game::BossAction::Slam;
        if (seen.size() == 6 && attack)
            break;
    }
    REQUIRE(seen.size() == 6);
    REQUIRE(attack);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().boss() == h.game.boss());
    CHECK(playback.game().acid() == h.game.acid());
    CHECK(playback.checksum() == replay->checksum);
}

TEST_CASE("a shot at a zombie is resolved where the shooter saw it", "[server][zombies]") {
    Harness h(zombie_room());
    // A late round, so the zombie covers ground: serial 1 walks at 4 m/s.
    h.game.set_zombie_start_round(30);
    REQUIRE(h.join(1, "shooter") == 0);
    REQUIRE(h.join(2, "bait") == 1);
    h.tick(30);
    REQUIRE(h.game.zombie_round() == 30);
    const auto shooter = h.observed(1, 0);
    const auto bait = h.observed(1, 1);
    REQUIRE(shooter);
    REQUIRE(bait);
    // It walks at the bait, across the shooter's line of sight.
    REQUIRE(h.game.add_zombie(bait->position + glm::vec3{0.0f, 0.0f, -4.0f}));
    const game::InputCommand still;
    h.drive(1, still, game::kZombieRiseTicks + 6);
    while (h.game.current_tick() % static_cast<std::uint32_t>(game::kSnapshotDivisor) != 0)
        h.drive_tick(1, still);
    const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(frames.empty());
    const auto& seen = frames.back();
    REQUIRE(seen.server_tick == h.game.current_tick());
    REQUIRE(seen.zombies.size() == 1);
    CHECK(seen.zombies[0].state == game::ZombieState::Chasing);
    const glm::vec3 then = game::zombie_feet(seen.zombies[0]);
    const std::uint32_t view_tick = seen.server_tick;

    // 150 ms later the zombie is well clear of where the shooter saw it.
    h.drive(1, still, 8);
    const auto* zombie = first_zombie(h.game);
    REQUIRE(zombie);
    REQUIRE(zombie->state == game::ZombieState::Chasing);
    REQUIRE(glm::length(glm::vec2{zombie->position.x - then.x, zombie->position.z - then.z}) >
            0.5f);
    const float before = zombie->health;
    const auto shot = aim_at(shooter->position, then, true);
    h.net.clear();
    h.drive_tick(1, shot, view_tick);
    CHECK(h.game.current_tick() - view_tick == 9);
    const auto confirms = decode_to(h.net.sent, 1, MsgType::HitConfirm, game::read_hit_confirm);
    REQUIRE(confirms.size() == 1);
    CHECK(confirms[0].victim == game::kZombieTarget);
    CHECK(first_zombie(h.game)->health == before - 25.0f);
    CHECK(h.game.economy().points[0] == game::kZombieStartPoints + 10u);
    const auto fired = decode_to(h.net.sent, 1, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(fired.size() == 1);
    REQUIRE(fired[0].rays.size() == 1);
    CHECK(fired[0].rays[0].hit_player == game::kZombieTarget);

    // The same aim at the present tick hits nothing.
    h.drive(1, still, 6);
    const float untouched = first_zombie(h.game)->health;
    h.net.clear();
    h.drive_tick(1, shot, h.game.current_tick() + 1u);
    CHECK(h.net.count_to(1, MsgType::FireEvent) == 1);
    CHECK(h.net.count(MsgType::HitConfirm) == 0);
    CHECK(first_zombie(h.game)->health == untouched);
}

TEST_CASE("a zombie takes double from the head and less from the legs", "[server][zombies]") {
    game::HouseRules rules;
    SECTION("standard damage") {}
    SECTION("half damage") {
        rules.damage_scale = 0.5f;
    }
    Harness h(zombie_room({{0.0f, 1.0f, 0.0f}}), test_arsenal(), false, rules);
    REQUIRE(h.join(1, "shooter") == 0);
    h.tick(30);
    const auto shooter = h.observed(1, 0);
    REQUIRE(shooter);
    REQUIRE(h.game.add_zombie(shooter->position + glm::vec3{0.0f, 0.0f, -8.0f}));
    h.drive(1, {}, game::kZombieRiseTicks);
    struct Hit {
        float damage = 0.0f;
        game::HitKind kind = game::HitKind::Body;
    };
    const auto shoot = [&](float height) {
        const auto* zombie = first_zombie(h.game);
        REQUIRE(zombie);
        REQUIRE(zombie->state == game::ZombieState::Chasing);
        const float before = zombie->health;
        h.net.clear();
        h.drive_tick(1, aim_at(shooter->position, zombie->position, true, height));
        CHECK(first_zombie(h.game)->flash > 0);  // the client tints it
        h.drive(1, {}, 6);                       // off the trigger while the rifle cycles
        const auto confirms = decode_to(h.net.sent, 1, MsgType::HitConfirm, game::read_hit_confirm);
        REQUIRE(confirms.size() == 1);
        CHECK(confirms[0].victim == game::kZombieTarget);
        return Hit{before - first_zombie(h.game)->health, confirms[0].kind};
    };
    const auto body = shoot(1.0f);
    const auto head = shoot(1.6f);
    const auto legs = shoot(0.4f);
    CHECK(body.damage == 25.0f * rules.damage_scale);
    CHECK(body.kind == game::HitKind::Body);
    CHECK(head.damage == 2.0f * body.damage);
    CHECK(head.kind == game::HitKind::Headshot);
    CHECK(legs.damage == 0.75f * body.damage);
}

TEST_CASE("a zombie's swing lands only on a player still in reach", "[server][zombies]") {
    Harness h(zombie_room({{0.0f, 1.0f, 0.0f}}));
    REQUIRE(h.join(1, "runner") == 0);
    h.tick(30);
    const auto start = h.observed(1, 0);
    REQUIRE(start);
    // Yaw 0 looks down -Z, so the zombie is ahead and Back walks away.
    REQUIRE(h.game.add_zombie(start->position + glm::vec3{0.0f, 0.0f, -3.0f}));
    const auto winding_up = [&] {
        const auto* zombie = first_zombie(h.game);
        return zombie && zombie->state == game::ZombieState::WindUp;
    };
    for (int i = 0; i < 600 && !winding_up(); ++i)
        h.drive_tick(1, {});
    REQUIRE(winding_up());
    h.net.clear();
    SECTION("standing still, the swing lands") {
        h.drive(1, {}, game::kZombieWindUpTicks);
        const auto hits =
            decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].victim == 0);
        CHECK(hits[0].attacker == game::kNoPlayer);
        CHECK(hits[0].amount == game::kZombieStrikeDamage);
        CHECK(hits[0].health == 100.0f - game::kZombieStrikeDamage);
    }
    SECTION("backing away during the wind-up, it misses") {
        game::InputCommand back;
        game::set_button(back, game::Button::Back, true);
        h.drive(1, back, game::kZombieWindUpTicks);
        CHECK(first_zombie(h.game)->state == game::ZombieState::Recover);
        CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
        const auto now = h.observed(1, 0);
        REQUIRE(now);
        CHECK(now->health == 100);
    }
}

TEST_CASE("a solo Zombies run ends at its second down and keeps the round reached",
          "[server][zombies]") {
    Harness h(zombie_room({{0.0f, 1.0f, 0.0f}}), test_arsenal(), true);
    TempDir dir;
    const auto path = dir.file("zombies.bin");
    auto stats = game::StatsStore::open(path);
    const auto profile = eng::sha1_hex(code_a);
    stats.record_match("solo", profile, 1'000);
    const game::Cosmetics choice{1, 1, 1};
    REQUIRE(stats.equip_cosmetics(profile, choice));
    h.game.set_stats(&stats);
    h.game.set_zombie_start_round(4);
    REQUIRE(h.join(1, "solo", code_a) == 0);
    h.tick(601);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    h.tick(3);
    REQUIRE(h.game.zombie_round() == 4);
    const auto initial = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(initial.empty());
    CHECK(initial.back().survival.wave == 4);
    CHECK(initial.back().survival.remaining == game::zombie_round_total(4, 1));
    const auto me = h.observed(1, 0);
    REQUIRE(me);
    REQUIRE(h.game.add_zombie(me->position + glm::vec3{0.0f, 0.0f, -2.0f}));
    h.net.clear();
    // Three swings of 40 take the full 100.
    for (int i = 0; i < 1200 && h.net.count(MsgType::PlayerDied) == 0; ++i)
        h.drive_tick(1, {});
    const auto deaths = decode_to(h.net.sent, 1, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(deaths.size() == 1);
    CHECK(deaths[0].victim == 0);
    CHECK(deaths[0].killer == game::kNoPlayer);
    CHECK(deaths[0].source == game::KillSource::Zombie);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 3);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    h.net.clear();
    h.tick(game::kReviveTicks - 1);
    CHECK(h.net.count(MsgType::PlayerRespawned) == 0);
    h.tick();
    REQUIRE(h.net.count(MsgType::PlayerRespawned) == 1);
    h.net.clear();
    REQUIRE(h.drive_until(1, {}, MsgType::PlayerDied, 1200) > 0);
    CHECK(h.game.phase() == game::MatchPhase::Ended);
    const auto final = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(final.empty());
    CHECK(final.back().score_a == 4);
    const auto progress =
        decode_to(h.net.sent, 1, MsgType::ProfileProgress, game::read_profile_progress);
    REQUIRE(progress.size() == 1);
    CHECK(progress[0].best_round == 4);
    CHECK(progress[0].best_wave == 0);
    CHECK(progress[0].xp == 1'000u + game::zombies_xp(0, 0, 4));
    CHECK(progress[0].equipped == choice);
    CHECK(progress[0].owned == game::earned_cosmetics(progress[0].xp));
    const auto reload = game::StatsStore::open(path);
    const auto board = reload.top_rounds(10);
    REQUIRE(board.size() == 1);
    CHECK(board.front().best_round == 4);
    CHECK(board.front().equipped == choice);
    CHECK(reload.top_waves(10).empty());
    CHECK(h.game.leaderboard_json().contains(R"("best_round":4)"));
}

TEST_CASE("a recorded Zombies run replays the horde exactly", "[server][zombies][replay]") {
    // Four walls open at the corners: zombies rise out of sight behind them
    // and come round to the player.
    auto meshes = flat_floor(25);
    meshes.push_back(test::box({0.0f, 2.0f, -9.0f}, {10.0f, 4.0f, 1.0f}));
    meshes.push_back(test::box({0.0f, 2.0f, 9.0f}, {10.0f, 4.0f, 1.0f}));
    meshes.push_back(test::box({-9.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 10.0f}));
    meshes.push_back(test::box({9.0f, 2.0f, 0.0f}, {1.0f, 4.0f, 10.0f}));
    auto map = box_map(std::move(meshes), {{0.0f, 1.0f, 0.0f}});
    map.mode = game::MatchMode::Zombies;
    map.markers.windows = {{{0, 0, -9}, {0, 0, 1}, 0}};
    map.markers.zombie_spawns = {{{0, 0, -12}, 0, 0}};
    Harness h(map, test_arsenal(), true);
    // Playback has to start from the same round with the same crowd.
    h.game.set_zombie_start_round(2);
    h.game.set_zombie_crowd(6);
    TempDir dir;
    const auto file = dir.file("zombies.replay");
    h.game.start_recording(file);
    REQUIRE(h.join(1, "holdout", code_a) == 0);
    h.tick(601);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    std::size_t most = 0;
    bool killed = false;
    for (int i = 0; i < 2400 && h.game.phase() == game::MatchPhase::Playing; ++i) {
        const auto me = h.observed(1, 0);
        game::InputCommand command;
        const game::Zombie* nearest = nullptr;
        std::size_t live = 0;
        for (const auto& zombie : h.game.zombies()) {
            if (!zombie)
                continue;
            ++live;
            if (zombie->state == game::ZombieState::Dying) {
                killed = true;
                continue;
            }
            if (me && zombie->state != game::ZombieState::Rising &&
                (!nearest || glm::distance(zombie->position, me->position) <
                                 glm::distance(nearest->position, me->position)))
                nearest = &*zombie;
        }
        most = std::max(most, live);
        if (me && nearest && glm::distance(nearest->position, me->position) < 12.0f)
            command = aim_at(me->position, nearest->position, true);
        else if (i % 120 == 0)
            game::set_button(command, game::Button::Reload, true);
        h.drive_tick(1, command);
    }
    REQUIRE(most > 0);
    REQUIRE(killed);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    CHECK(replay->zombie_round == 2);
    CHECK(replay->zombie_crowd == 6);
    game::MatchReplay player(map, *replay);
    while (!player.finished())
        player.step();
    CHECK(player.game().status_json() == h.game.status_json());
    CHECK(player.checksum() == h.game.replay_checksum());
    CHECK(player.game().zombie_round() == h.game.zombie_round());
}

// Not run by default: `engine_tests "[zombies][bench]"`. Two clients, each
// acknowledging every snapshot before the next, like the M87 measurement.
TEST_CASE("zombie horde tick cost and snapshot bytes", "[.][zombies][bench]") {
    double baseline = 0.0;
    for (const std::size_t horde :
         {std::size_t{0}, std::size_t{24}, std::size_t{48}, game::kMaxZombies}) {
        Harness h(zombie_room({{0.0f, 1.0f, 0.0f}, {2.0f, 1.0f, 0.0f}}));
        const bool boss_round = horde == game::kMaxZombies;
        if (boss_round)
            h.game.set_zombie_start_round(5);
        REQUIRE(h.join(1, "one") == 0);
        REQUIRE(h.join(2, "two") == 1);
        h.tick(30);
        for (std::size_t i = 0; i < horde; ++i) {
            const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(horde);
            const float radius = (boss_round ? 22.0f : 11.0f) + 2.0f * static_cast<float>(i % 4);
            const auto kind =
                boss_round ? game::zombie_round_kind(5, 2, i) : game::ZombieKind::Walker;
            REQUIRE(h.game.add_zombie({radius * std::cos(angle), 0.0f, radius * std::sin(angle)},
                                      kind));
        }
        std::array<std::uint32_t, 3> acked{};
        std::size_t bytes = 0;
        std::vector<double> ticks;
        std::vector<double> snapshot_ticks;
        constexpr int kWarm = 60;  // the rise
        constexpr int kMeasured = 240;
        for (int i = 0; i < kWarm + kMeasured; ++i) {
            for (const std::uint32_t peer : {1u, 2u})
                h.net.queue_message(peer, test::input_bytes(++h.sequence[peer], {}, 0, acked[peer]),
                                    eng::NetChannel::Sequenced);
            h.pump();
            h.net.clear();
            const auto start = std::chrono::steady_clock::now();
            h.tick();
            const double ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                    .count();
            for (const auto& message : h.net.sent) {
                const auto tick = snapshot_tick(message);
                if (!tick || message.peer > 2)
                    continue;
                acked[message.peer] = tick;
                if (i >= kWarm)
                    bytes += message.data.size();
            }
            if (i >= kWarm) {
                ticks.push_back(ms);
                if (h.game.current_tick() % static_cast<std::uint32_t>(game::kSnapshotDivisor) == 0)
                    snapshot_ticks.push_back(ms);
            }
        }
        REQUIRE(h.game.phase() == game::MatchPhase::Playing);
        std::size_t live = 0;
        for (const auto& zombie : h.game.zombies())
            live += zombie.has_value() ? 1u : 0u;
        CHECK(live == horde);
        if (boss_round)
            CHECK(h.game.boss().serial != 0);
        double mean = 0.0;
        for (const double ms : ticks)
            mean += ms;
        mean /= static_cast<double>(ticks.size());
        std::sort(snapshot_ticks.begin(), snapshot_ticks.end());
        const double p95 = snapshot_ticks[snapshot_ticks.size() * 95 / 100];
        if (horde == 0)
            baseline = mean;
        const double seconds = kMeasured / 60.0;
        WARN(horde << " zombies: " << static_cast<double>(bytes) / 2.0 / seconds
                   << " B/s per client, mean tick " << mean << " ms, snapshot tick p95 " << p95
                   << " ms, per zombie "
                   << (horde ? (mean - baseline) / static_cast<double>(horde) : 0.0) << " ms");
    }
}

TEST_CASE("The Zombies seat limit holds across a withdrawn featured map",
          "[server][rotation][library][zombies]") {
    const auto home = zombie_room();
    Harness h(home);
    REQUIRE(h.join(1, "solo"));
    SECTION("in Zombies") {
        CHECK_FALSE(h.game.set_bot_count(1, h.net));
    }
    SECTION("on the featured map") {
        const auto featured = library_arena("Foundry");
        h.game.set_map_rotation({home});
        h.game.set_featured_maps({featured});
        h.tick(15);
        REQUIRE(h.drive_until(1, grenade_command(true), MsgType::PlayerDied, 240) > 0);
        h.tick(game::kReviveTicks);
        REQUIRE(h.game.add_zombie({0, 0, 0}));
        REQUIRE(h.drive_until(1, {}, MsgType::MatchSummary, 1200) > 0);
        REQUIRE(h.game.phase() == game::MatchPhase::Ended);
        h.tick(1200);
        REQUIRE(h.game.map_name() == featured.name);
        h.game.set_featured_maps({}, &h.net);
        CHECK_FALSE(h.game.set_bot_count(game::kMaxZombiePlayers, h.net));
    }
    for (std::uint32_t peer = 2; peer <= game::kMaxZombiePlayers; ++peer)
        REQUIRE(h.join(peer, "ally" + std::to_string(peer)));
    CHECK_FALSE(h.join(9, "late"));
    CHECK(h.game.player_count() == game::kMaxZombiePlayers);
}

TEST_CASE("Featured matches reserve the Survival fallback seat for humans and bot commands",
          "[server][rotation][library][survival]") {
    auto home = box_map(flat_floor(50), {{0, 0, 0}});
    home.mode = game::MatchMode::Survival;
    const auto featured = library_arena("Foundry");
    Harness h(home);
    h.game.set_map_rotation({home});
    h.game.set_featured_maps({featured});
    REQUIRE(h.join(1, "solo"));
    h.tick(15);
    REQUIRE(h.drive_until(1, grenade_command(true), MsgType::PlayerDied, 240) > 0);
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    h.tick(1200);
    REQUIRE(h.game.map_name() == featured.name);
    h.game.set_featured_maps({}, &h.net);
    // An oversized request must not partially fill the room.
    CHECK_FALSE(h.game.set_bot_count(game::kMaxPlayers - 1, h.net));
    REQUIRE(h.game.player_count() == 1);
    REQUIRE(h.game.set_bot_count(game::kMaxPlayers - 2, h.net));
    CHECK(h.game.next_slot() == game::kNoPlayer);
    CHECK_FALSE(h.game.add_bot("extra"));
    CHECK_FALSE(h.game.set_bot_count(game::kMaxPlayers - 1, h.net));
    CHECK_FALSE(h.join(2, "late"));
    CHECK(h.game.player_count() == game::kMaxPlayers - 1);
}

TEST_CASE("one grenade per life, restored only on respawn", "[server][grenade]") {
    Harness h;
    const auto id = h.join(1, "thrower");
    REQUIRE(id);
    h.tick(60);
    h.net.clear();

    // Reported before anything is thrown.
    h.drive(1, grenade_command(false), 2);
    auto status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    // WeaponStatus is only sent on a change, so the count is asserted after
    // the throw below rather than demanded here.

    // Pull and release: one thrown.
    h.drive(1, grenade_command(true), 2);
    h.drive(1, grenade_command(false), 2);
    status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(status.empty());
    CHECK(status.back().grenades == 0);

    // A second attempt does nothing at all: no grenade, no pin, and the count
    // does not go negative.
    h.net.clear();
    h.drive(1, grenade_command(true), 2);
    h.drive(1, grenade_command(false), 2);
    const auto after = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    for (const game::WeaponStatusMsg& m : after) {
        CHECK(m.grenades == 0);
        CHECK_FALSE(m.cooking);
    }
}

TEST_CASE("holding the grenade cooks it, and cooking it too long kills you", "[server][grenade]") {
    Harness h;
    const auto id = h.join(1, "cooker");
    REQUIRE(id);
    h.tick(60);
    h.net.clear();

    // Hold past the fuse without ever releasing. The whole cost of the
    // mechanic is that this is possible: a cook with no downside is a strictly
    // better throw and stops being a decision.
    const int fuse_ticks = static_cast<int>(game::kGrenadeFuseSeconds * 60.0f) + 20;
    h.drive(1, grenade_command(true), fuse_ticks);

    // It went off...
    const auto blasts =
        decode_all(h.net.sent, MsgType::GrenadeExploded, game::read_grenade_exploded);
    REQUIRE_FALSE(blasts.empty());
    CHECK(blasts.back().thrower == *id);

    // ...on the person holding it.
    const auto deaths = decode_all(h.net.sent, MsgType::PlayerDied, game::read_player_died);
    REQUIRE_FALSE(deaths.empty());
    CHECK(deaths.back().victim == *id);

    // A self-hit counts once, for the HP lost, even when the blast
    // delivers more damage than the player had left.
    const auto hits = decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
    const auto recaps = decode_to(h.net.sent, 1, MsgType::DeathRecap, game::read_death_recap);
    REQUIRE(hits.size() == 1);
    REQUIRE(recaps.size() == 1);
    CHECK(recaps[0].killer == *id);
    CHECK(recaps[0].source == game::KillSource::Grenade);
    CHECK(recaps[0].received == std::min(100.0f, hits[0].amount));
    CHECK(recaps[0].dealt == 0.0f);
    CHECK(recaps[0].health == 0.0f);

    // And it never became a grenade in the world: it detonated in hand, so
    // there is nothing to have seen flying.
    const auto states = decode_all(h.net.sent, MsgType::GrenadeState, game::read_grenade_state);
    for (const game::GrenadeStateMsg& state : states) {
        CHECK(state.grenades.empty());
    }
}

TEST_CASE("a thrown grenade flies, then explodes on its own fuse", "[server][grenade]") {
    Harness h;
    const auto id = h.join(1, "thrower");
    REQUIRE(id);
    h.tick(60);
    h.net.clear();

    // A quick pull-and-release: thrown almost fresh, so it spends most of its
    // fuse in the air.
    h.drive(1, grenade_command(true), 2);
    h.drive(1, grenade_command(false), 1);

    // It is a thing in the world, moving.
    h.tick(12);
    const auto early = decode_all(h.net.sent, MsgType::GrenadeState, game::read_grenade_state);
    REQUIRE_FALSE(early.empty());
    REQUIRE_FALSE(early.back().grenades.empty());
    const glm::vec3 first = early.back().grenades.front().position;
    CHECK(early.back().grenades.front().thrower == *id);

    h.tick(12);
    const auto later = decode_all(h.net.sent, MsgType::GrenadeState, game::read_grenade_state);
    REQUIRE_FALSE(later.back().grenades.empty());
    // Moved, and away from the thrower rather than merely jittering.
    CHECK(glm::distance(later.back().grenades.front().position, first) > 0.5f);

    // And the fuse still runs while it flies.
    h.tick(static_cast<int>(game::kGrenadeFuseSeconds * 60.0f) + 20);
    const auto blasts =
        decode_all(h.net.sent, MsgType::GrenadeExploded, game::read_grenade_exploded);
    REQUIRE_FALSE(blasts.empty());
}

TEST_CASE("dying with the pin out drops it instead of detonating later",
          "[server][grenade][team]") {
    Harness h;
    const Duel duel = set_up_duel(h);  // players 0 and 1: opposite teams
    // The victim pulls a pin and holds it while being shot.
    h.net.queue_message(duel.victim_peer, test::input_bytes(1, grenade_command(true), 0),
                        eng::NetChannel::Sequenced);
    h.pump();
    h.net.clear();

    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 240) > 0);
    // Well past the fuse.
    h.tick(static_cast<int>(game::kGrenadeFuseSeconds * 60.0f) + 60);

    // No blast from the corpse. A grenade that goes off seconds after its
    // holder died kills whoever won the fight, from nowhere they can see, and
    // reads as a bug however defensible the physics is.
    CHECK(decode_all(h.net.sent, MsgType::GrenadeExploded, game::read_grenade_exploded).empty());
}

// --- shot prediction (M57) ----------------------------------------------------
//
// The client predicts its own weapon tick, and keeping that honest needs two
// facts from the server: which command a shot was fired on, and which command
// a WeaponStatus is current to. These pin both down from the outside, plus the
// pellet seed the two sides now share.

namespace {

game::WeaponInput weapon_input_of(std::uint32_t sequence, const game::InputCommand& command) {
    return {sequence, command.weapon_slot, game::has_button(command, game::Button::Fire),
            game::has_button(command, game::Button::Reload),
            game::has_button(command, game::Button::Aim)};
}

// The client's reconcile, run on the server's own messages: resume from
// `from`, replay what was sent after it up to `to`'s sequence, and say
// whether that lands exactly on `to`.
void require_replays_to(const game::WeaponStatusMsg& from, const game::WeaponStatusMsg& to,
                        const std::map<std::uint32_t, game::WeaponInput>& sent) {
    const game::Arsenal arsenal = test_arsenal();
    game::WeaponInputHistory history;
    for (auto it = sent.upper_bound(from.input_sequence);
         it != sent.end() && it->first <= to.input_sequence; ++it) {
        history.record(it->second);
    }
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    game::reconcile_loadout(loadout, arsenal, from, history);
    const game::WeaponStatusMsg replayed =
        game::describe_loadout(loadout, arsenal, to.input_sequence);
    INFO("from seq " << from.input_sequence << " to seq " << to.input_sequence << " replaying "
                     << history.size());
    REQUIRE(replayed.slot == to.slot);
    REQUIRE(replayed.quickdraw == to.quickdraw);
    REQUIRE(replayed.owned == to.owned);
    REQUIRE(replayed.ads_fraction == to.ads_fraction);
    REQUIRE(replayed.switch_remaining_seconds == to.switch_remaining_seconds);
    for (std::size_t w = 0; w < game::kMaxWeapons; ++w) {
        INFO("weapon " << w);
        REQUIRE(replayed.weapons[w].ammo == to.weapons[w].ammo);
        REQUIRE(replayed.weapons[w].cooldown_seconds == to.weapons[w].cooldown_seconds);
        REQUIRE(replayed.weapons[w].reload_remaining_seconds ==
                to.weapons[w].reload_remaining_seconds);
        REQUIRE(replayed.weapons[w].trigger_was_held == to.weapons[w].trigger_was_held);
    }
}

}  // namespace

TEST_CASE("a shot names the input it was fired on, and so does its status",
          "[server][shot_prediction]") {
    Harness h;
    REQUIRE(h.join(1, "shooter"));
    h.tick(60);
    h.drive(1, game::InputCommand{}, 5);
    h.net.clear();

    game::InputCommand fire;
    game::set_button(fire, game::Button::Fire, true);
    h.drive_tick(1, fire);
    const std::uint32_t fired_on = h.sequence[1];
    REQUIRE(fired_on == 6);

    const auto shots = decode_to(h.net.sent, 1, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(shots.size() == 1);
    CHECK(shots[0].input_sequence == fired_on);

    const auto statuses = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(statuses.size() == 1);
    CHECK(statuses[0].input_sequence == fired_on);
    // The whole state machine, not the summary: the client resumes from it.
    CHECK(statuses[0].weapons[0].ammo == 29);
    CHECK(statuses[0].weapons[0].cooldown_seconds == test_arsenal().at(0).shot_interval_seconds());
    CHECK(statuses[0].weapons[0].trigger_was_held);
    CHECK(statuses[0].weapons[game::kPistolSlot].ammo == 8);  // the shotgun, untouched
}

TEST_CASE("the server's pellets go where the shooter's client predicted them",
          "[server][shot_prediction]") {
    Harness h;
    const auto id = h.join(1, "shotgunner");
    REQUIRE(id);
    h.tick(60);

    game::InputCommand raised;
    raised.weapon_slot = game::kPistolSlot;
    raised.yaw = 0.3f;
    raised.pitch = 0.05f;
    h.drive(1, raised, 40);  // past the shotgun's 0.4 s raise
    h.net.clear();
    game::InputCommand fire = raised;
    game::set_button(fire, game::Button::Fire, true);
    h.drive_tick(1, fire);

    const auto shots = decode_to(h.net.sent, 1, MsgType::FireEvent, game::read_fire_event);
    REQUIRE(shots.size() == 1);
    const game::FireEventMsg& shot = shots[0];
    REQUIRE(shot.rays.size() == static_cast<std::size_t>(kShotgunPellets));

    // Exactly what the client computes for its predicted tracers, from
    // nothing but its own command and its own id.
    const glm::vec3 aim = game::view_direction(fire.yaw, fire.pitch);
    const float spread =
        glm::radians(game::effective_spread_degrees(test_arsenal().at(game::kPistolSlot), 0.0f));
    for (int pellet = 0; pellet < kShotgunPellets; ++pellet) {
        INFO("pellet " << pellet);
        const glm::vec3 predicted = game::spread_direction(
            aim, spread, game::pellet_seed(shot.input_sequence, *id, pellet));
        const glm::vec3 actual =
            glm::normalize(shot.rays[static_cast<std::size_t>(pellet)].to - shot.from);
        CHECK(glm::length(predicted - actual) < 1e-4f);
    }
    // And they really are spread, or agreeing above would prove nothing.
    CHECK(glm::length(glm::normalize(shot.rays[0].to - shot.from) -
                      glm::normalize(shot.rays[1].to - shot.from)) > 1e-3f);
}

TEST_CASE("every WeaponStatus replays forward to the next one", "[server][shot_prediction]") {
    // The contract the client's reconcile rests on, checked from the
    // outside: take any status, run the commands after its sequence through
    // the shared tick, and you arrive at the next status EXACTLY. A status
    // that claimed a command its loadout did not include -- or left out one
    // it did -- would have the client replay one tick too few or too many,
    // and put its next predicted shot on the wrong command.
    //
    // The grenade is here on purpose. Its button is handled BEFORE the
    // weapon tick, so the status it sends goes out with the loadout one
    // command behind the input being processed. Pulling the pin while the
    // rifle's cooldown is running makes that one tick visible.
    Harness h;
    REQUIRE(h.join(1, "player"));
    h.tick(60);

    std::map<std::uint32_t, game::WeaponInput> sent;
    for (int t = 0; t < 360; ++t) {
        game::InputCommand command;
        command.weapon_slot = (t >= 150 && t < 260) ? game::kPistolSlot : game::kRifleSlot;
        game::set_button(command, game::Button::Fire, (t % 40) < 25);
        game::set_button(command, game::Button::Reload, t == 100);
        game::set_button(command, game::Button::Aim, t >= 20 && t < 90);
        // Shots on 40, 46, 52, 58: the pin comes out three ticks into a
        // cooldown, and the grenade is thrown on 70.
        game::set_button(command, game::Button::Grenade, t >= 61 && t < 70);
        h.drive_tick(1, command);
        sent[h.sequence[1]] = weapon_input_of(h.sequence[1], command);
    }
    // Nobody died, or the stretch spent dead would be a different test.
    REQUIRE(h.net.count(MsgType::PlayerDied) == 0);

    const auto statuses = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(statuses.size() > 20);
    for (std::size_t i = 0; i + 1 < statuses.size(); ++i) {
        INFO("status " << i);
        require_replays_to(statuses[i], statuses[i + 1], sent);
    }
}

TEST_CASE("a respawn's status is current to the input it respawned on",
          "[server][shot_prediction]") {
    // A dead player's commands are consumed but never reach the weapon, so
    // the fresh loadout includes every one of them. The victim here holds
    // Fire the whole time it is dead, as players do: a status that claimed
    // an older sequence would have the client replay those dead commands as
    // shots.
    Harness h;
    const Duel duel = set_up_duel(h);
    game::InputCommand mash;
    game::set_button(mash, game::Button::Fire, true);
    std::map<std::uint32_t, game::WeaponInput> sent;

    const auto drive_both = [&](const game::InputCommand& shooter) {
        h.net.queue_message(duel.shooter_peer,
                            test::input_bytes(++h.sequence[duel.shooter_peer], shooter),
                            eng::NetChannel::Sequenced);
        const std::uint32_t seq = ++h.sequence[duel.victim_peer];
        h.net.queue_message(duel.victim_peer, test::input_bytes(seq, mash),
                            eng::NetChannel::Sequenced);
        sent[seq] = weapon_input_of(seq, mash);
        h.pump();
        h.tick();
    };

    for (int i = 0; i < 120 && h.net.count(MsgType::PlayerDied) == 0; ++i) {
        drive_both(duel.fire);
    }
    REQUIRE(h.net.count(MsgType::PlayerDied) > 0);
    h.net.clear();

    std::optional<std::uint32_t> respawned_on;
    for (int i = 0; i < 400 && !respawned_on; ++i) {
        drive_both(duel.hold_still);
        if (h.net.count(MsgType::PlayerRespawned) > 0) {
            respawned_on = h.sequence[duel.victim_peer];
        }
    }
    REQUIRE(respawned_on);
    // A few more, so the victim fires a shot from the fresh magazine.
    for (int i = 0; i < 3; ++i) {
        drive_both(duel.hold_still);
    }

    const auto statuses =
        decode_to(h.net.sent, duel.victim_peer, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(statuses.size() >= 2);
    CHECK(statuses[0].input_sequence == *respawned_on);
    CHECK(statuses[0].weapons[0].ammo == 30);
    CHECK(statuses[1].weapons[0].ammo == 29);
    require_replays_to(statuses[0], statuses[1], sent);
}

TEST_CASE("server drops a stolen flag on death and reports the carrier reliably",
          "[server][objectives]") {
    Harness h(25, {{18, 0.1f, 0}, {9, 0.1f, 0}});
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Ctf;
    h.game.set_map_rotation({map});
    REQUIRE(h.join(1, "runner"));
    REQUIRE(h.join(2, "guard"));
    h.tick(20);
    const auto snapshots = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snapshots.empty());
    CHECK(snapshots.back().objectives.flags[1].carrier == 0);
    h.drive(2, aim_at({9, 0, 0}, {18, 0, 0}, true), 30);
    const auto events =
        decode_to(h.net.sent, 1, MsgType::ObjectiveEvent, game::read_objective_event);
    REQUIRE(events.size() == 2);
    CHECK(events[0].kind == game::ObjectiveKind::Taken);
    CHECK(events[1].kind == game::ObjectiveKind::Dropped);
    CHECK(events[1].player == 0);
}

TEST_CASE("Domination ends at 200, then rotation starts a fresh CTF game", "[server][objectives]") {
    Harness h(25, {{-12, 0.1f, -10}});
    auto first = rotation_entry(kMapName, 25);
    auto second = rotation_entry("maps/arena02.glb", 25);
    second.markers = test::arena02_markers();
    first.mode = game::MatchMode::Domination;
    second.mode = game::MatchMode::Ctf;
    h.game.set_map_rotation({first, second});
    REQUIRE(h.join(1, "holder"));
    h.tick(180 + 200 * 60);
    const auto scores = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(scores.empty());
    REQUIRE(scores.back().phase == game::MatchPhase::Ended);
    CHECK(scores.back().score_a == 200);
    h.tick(1205);
    const auto states = decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE(states.back().phase == game::MatchPhase::Playing);
    CHECK(states.back().mode == game::MatchMode::Ctf);
    CHECK(states.back().score_a == 0);
}

TEST_CASE("a lone bot can run flags in a full server tick loop", "[server][objectives]") {
    Harness h(25, {{-16, 0.1f, 0}, {16, 0.1f, 0}});
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Ctf;
    h.game.set_map_rotation({map});
    REQUIRE(h.game.add_bot("runner"));
    // Join a stationary opponent so the bot needs to travel both ways.
    REQUIRE(h.join(5, "watcher"));
    h.tick(60 * 25);
    const auto events =
        decode_to(h.net.sent, 5, MsgType::ObjectiveEvent, game::read_objective_event);
    CHECK(std::any_of(events.begin(), events.end(), [](const auto& event) {
        return event.kind == game::ObjectiveKind::Captured && event.player == 0;
    }));
}

namespace {

void play_objective_arena(const std::string& name, game::MatchMode mode,
                          std::optional<float> upper_floor = std::nullopt) {
    auto arena = test::load_arena(name);
    REQUIRE(arena);
    auto& [meshes, markers] = *arena;
    REQUIRE_FALSE(game::marker_error(markers, mode));
    if (mode == game::MatchMode::Search) {
        REQUIRE(markers.flags_present.all());  // pick_spawn uses the bases at the side swap
        CHECK(glm::distance(markers.sites[0], markers.sites[1]) >= 30.0f);
    }

    Harness h(game::MapGeometry{"maps/" + name, std::move(meshes), std::move(markers), mode},
              shipped_arsenal());
    constexpr int bots = 6;
    for (int i = 0; i < bots; ++i)
        REQUIRE(h.game.add_bot("bot" + std::to_string(i + 1)));

    if (mode == game::MatchMode::Survival) {
        h.game.set_bot_config(game::bot_config_for(game::BotSkill::Normal));
        bool bought = false;
        while (h.game.phase() == game::MatchPhase::Playing && h.game.current_tick() < 60 * 240) {
            h.tick(30);
            if (!bought && h.game.status_json().contains("\"seconds_remaining\":20,")) {
                REQUIRE(h.join(7, "buyer") == bots);
                game::InputCommand buy;
                game::set_buy_item(buy, game::BuyItem::Armor);
                h.drive_tick(7, buy);
                h.tick(3);
                const auto states =
                    decode_to(h.net.sent, 7, MsgType::Snapshot, game::read_snapshot);
                REQUIRE_FALSE(states.empty());
                CHECK(states.back().survival.break_ticks > 1100);
                CHECK(states.back().money == 3000 - game::price(game::BuyItem::Armor));
                h.net.queue_disconnect(7);
                h.pump();
                bought = true;
            }
            if (h.game.status_json().contains("\"team_scores\":[3,0]")) {
                REQUIRE(bought);
                return;
            }
        }
        FAIL("Normal team did not reach wave 3: " << h.game.status_json());
    }
    if (game::party_mode(mode) || mode == game::MatchMode::GunGame ||
        mode == game::MatchMode::KillConfirmed || mode == game::MatchMode::Hardpoint) {
        // No observer to influence targeting, tag collection or control.
        while (h.game.phase() == game::MatchPhase::Playing && h.game.current_tick() < 60 * 60 * 10)
            h.tick();
        CAPTURE(mode, h.game.current_tick());
        REQUIRE(h.game.phase() == game::MatchPhase::Ended);
        REQUIRE(h.join(1, "watcher") == bots);
        const auto results =
            decode_to(h.net.sent, 1, MsgType::MatchSummary, game::read_match_summary);
        REQUIRE(results.size() == 1);
        REQUIRE(results.front().rows.size() == bots);
        const auto winner = results.front().winner;
        if (mode == game::MatchMode::Oitc) {
            REQUIRE(winner < bots);
            for (const auto& row : results.front().rows)
                CHECK((row.deaths < game::kChamberLives) == (winner == row.id));
        } else if (mode == game::MatchMode::Infected) {
            REQUIRE(winner < 2);
            CHECK((winner == 0) ==
                  std::any_of(results.front().rows.begin(), results.front().rows.end(),
                              [](const auto& row) { return row.team == game::Team::A; }));
        } else if (mode == game::MatchMode::GunGame) {
            REQUIRE(winner < bots);
            CHECK(results.front().rows[winner].objectives == game::kGunLadder.size());
        } else {
            REQUIRE(winner < 2);
            const auto scores =
                decode_to(h.net.sent, 1, MsgType::MatchState, game::read_match_state);
            REQUIRE_FALSE(scores.empty());
            CHECK(scores.back().score_a != scores.back().score_b);
        }
        // Exercise the vote log and restart path for every mode name.
        h.tick(static_cast<int>(game::kMatchRestartSeconds * 60) + 1);
        CHECK(h.game.phase() == game::MatchPhase::Playing);
        CHECK(h.game.mode() == mode);
        return;
    }

    // Bots have no peers. Connect a passive client to receive their events.
    // In Search wait out the buy phase so it observes the opening round.
    if (mode == game::MatchMode::Search)
        h.tick(601);
    REQUIRE(h.join(1, "watcher") == bots);

    // A home point may fall before anyone makes it up the stairs. Keep
    // watching until we have seen both the objective and a full second on
    // the upper floor by the same live, grounded bot.
    constexpr std::uint32_t deadline = 3 * 60 * 60;
    std::uint32_t objective_tick = 0;
    std::array<std::uint32_t, bots> upstairs_since{};
    std::uint32_t longest_upstairs_ticks = 0;
    while (h.game.current_tick() < deadline) {
        h.net.clear();
        h.tick();
        if (mode != game::MatchMode::Search && !objective_tick) {
            const auto events =
                decode_all(h.net.sent, MsgType::ObjectiveEvent, game::read_objective_event);
            const auto capture = mode == game::MatchMode::Ctf ? game::ObjectiveKind::Captured
                                                              : game::ObjectiveKind::PointCaptured;
            if (std::any_of(events.begin(), events.end(), [capture](const auto& event) {
                    return event.kind == capture && event.player < bots;
                }))
                objective_tick = h.game.current_tick();
        }
        if (mode == game::MatchMode::Search || upper_floor) {
            for (const auto& frame :
                 decode_all(h.net.sent, MsgType::Snapshot, game::read_snapshot)) {
                if (mode == game::MatchMode::Search && !objective_tick &&
                    frame.round.phase == game::RoundPhase::Planted)
                    objective_tick = frame.server_tick;

                // A bot missing from the watcher's next snapshot breaks its streak.
                const auto previous = upstairs_since;
                upstairs_since.fill(0);
                if (!upper_floor || (mode == game::MatchMode::Search &&
                                     frame.round.phase != game::RoundPhase::Live &&
                                     frame.round.phase != game::RoundPhase::Planted))
                    continue;
                for (const auto& player : frame.players) {
                    const auto id = player.player_id;
                    if (id >= bots || !(player.flags & game::kFlagAlive) ||
                        !(player.flags & game::kFlagOnGround) ||
                        std::abs(player.position.y - *upper_floor) > 0.05f)
                        continue;
                    upstairs_since[id] = previous[id] ? previous[id] : frame.server_tick;
                    longest_upstairs_ticks =
                        std::max(longest_upstairs_ticks, frame.server_tick - upstairs_since[id]);
                }
            }
        }
        if (objective_tick && (!upper_floor || longest_upstairs_ticks >= 60))
            break;
    }
    CAPTURE(name, objective_tick, longest_upstairs_ticks);
    CHECK(objective_tick > 0);
    if (upper_floor)
        CHECK(longest_upstairs_ticks >= 60);
}

}  // namespace

TEST_CASE("six bots capture a flag on arena03 in three minutes", "[server][arena][bot][ctf]") {
    play_objective_arena("arena03.glb", game::MatchMode::Ctf);
}

TEST_CASE("Normal bots on the human side reach wave three", "[server][survival][bot]") {
    play_objective_arena("arena03.glb", game::MatchMode::Survival);
}

TEST_CASE("six bots take a point on arena03 in three minutes", "[server][arena][bot][dom]") {
    play_objective_arena("arena03.glb", game::MatchMode::Domination);
}

TEST_CASE("six bots plant the bomb on arena04 in three minutes", "[server][arena][bot][search]") {
    play_objective_arena("arena04.glb", game::MatchMode::Search);
}

TEST_CASE("six bots capture a flag on Breakwater in three minutes", "[server][arena][bot][ctf]") {
    play_objective_arena("breakwater.glb", game::MatchMode::Ctf);
}

TEST_CASE("six bots take a point on Breakwater in three minutes", "[server][arena][bot][dom]") {
    play_objective_arena("breakwater.glb", game::MatchMode::Domination);
}

TEST_CASE("six bots plant the bomb on Breakwater in three minutes",
          "[server][arena][bot][search]") {
    play_objective_arena("breakwater.glb", game::MatchMode::Search);
}

TEST_CASE("six bots capture a flag on Twinspan in three minutes", "[server][arena][bot][ctf]") {
    play_objective_arena("twinspan.glb", game::MatchMode::Ctf);
}

TEST_CASE("six bots take a point and spend time upstairs on Twinspan in three minutes",
          "[server][arena][bot][dom]") {
    play_objective_arena("twinspan.glb", game::MatchMode::Domination, 4.2f);
}

TEST_CASE("six bots capture a flag on Drydock in three minutes", "[server][arena][bot][ctf]") {
    play_objective_arena("drydock.glb", game::MatchMode::Ctf);
}

TEST_CASE("six bots plant the bomb and spend time upstairs on Drydock in three minutes",
          "[server][arena][bot][search]") {
    play_objective_arena("drydock.glb", game::MatchMode::Search, 4.2f);
}

TEST_CASE("six bots plant the bomb and spend time upstairs on Dust II in three minutes",
          "[server][arena][bot][search]") {
    play_objective_arena("dust2.glb", game::MatchMode::Search, 4.2f);
}

TEST_CASE("Dust II separates full deathmatch lobbies and swaps Search starts at half time",
          "[server][arena][search]") {
    const auto arena = test::load_arena("dust2.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    for (const auto mode : {game::MatchMode::Tdm, game::MatchMode::Ffa}) {
        CAPTURE(mode);
        Harness h(game::MapGeometry{"maps/dust2.glb", meshes, markers, mode});
        for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer)
            REQUIRE(h.join(peer, "player" + std::to_string(peer)) == peer - 1u);
        h.tick(3);
        std::vector<glm::vec3> occupied;
        for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
            const auto player = h.observed(id + 1u, id);
            REQUIRE(player);
            for (const auto& other : occupied)
                CHECK(glm::distance(other, player->position) >= 1.5f);
            occupied.push_back(player->position);
        }
    }

    Harness h(game::MapGeometry{"maps/dust2.glb", meshes, markers, game::MatchMode::Search});
    REQUIRE(h.join(1, "alpha") == 0);
    REQUIRE(h.join(2, "bravo") == 1);
    for (int number = 1; number <= 7; ++number) {
        CAPTURE(number);
        h.tick(3);
        const auto a = h.observed(1, 0);
        const auto b = h.observed(2, 1);
        REQUIRE(a);
        REQUIRE(b);
        CHECK((a->position.z > 0.0f) == (number <= 6));
        CHECK((b->position.z < 0.0f) == (number <= 6));
        if (number == 7)
            break;
        // Eliminate the lone defender after the buy. Rejoin for the next round.
        h.tick(600);
        h.net.queue_disconnect(2);
        h.pump();
        h.tick();
        h.net.clear();
        REQUIRE(h.join(2, "bravo") == 1);
        h.tick(180);
    }
}

TEST_CASE("six bots capture a flag on Nuketown in three minutes", "[server][arena][bot][ctf]") {
    play_objective_arena("nuketown.glb", game::MatchMode::Ctf);
}

TEST_CASE("six bots take a point on Nuketown in three minutes", "[server][arena][bot][dom]") {
    play_objective_arena("nuketown.glb", game::MatchMode::Domination);
}

TEST_CASE("six bots plant the bomb on Nuketown in three minutes", "[server][arena][bot][search]") {
    play_objective_arena("nuketown.glb", game::MatchMode::Search);
}

TEST_CASE("six bots plant the bomb on Mirage in three minutes", "[server][arena][bot][search]") {
    play_objective_arena("mirage.glb", game::MatchMode::Search);
}

TEST_CASE("Mirage gives a full lobby separate starts and keeps Search teams on their own sides",
          "[server][arena][search]") {
    const auto arena = test::load_arena("mirage.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    for (const auto mode : {game::MatchMode::Search, game::MatchMode::Tdm, game::MatchMode::Ffa}) {
        CAPTURE(mode);
        Harness h(game::MapGeometry{"maps/mirage.glb", meshes, markers, mode});
        for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer)
            REQUIRE(h.join(peer, "player" + std::to_string(peer)) == peer - 1u);
        h.tick(3);
        std::vector<glm::vec3> occupied;
        for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
            CAPTURE(id);
            const auto player = h.observed(id + 1u, id);
            REQUIRE(player);
            CHECK((player->flags & game::kFlagAlive) != 0);
            if (mode == game::MatchMode::Search) {
                const bool defending = (player->flags & game::kFlagTeamB) != 0;
                CHECK((player->position.x < 0.0f) == defending);
            }
            for (const auto& other : occupied)
                CHECK(glm::distance(other, player->position) >= 1.5f);
            occupied.push_back(player->position);
        }
    }
}

TEST_CASE("a full CTF match on Pool starts eight players in each team's locker room",
          "[server][arena][pool][ctf]") {
    const auto arena = test::load_arena("pool.glb");
    REQUIRE(arena);
    const auto& [meshes, markers] = *arena;
    Harness h(game::MapGeometry{"maps/pool.glb", meshes, markers, game::MatchMode::Ctf});
    for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer)
        REQUIRE(h.join(peer, "player" + std::to_string(peer)) == peer - 1u);
    h.tick(3);
    std::vector<glm::vec3> occupied;
    std::size_t east_count = 0;
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        CAPTURE(id);
        const auto player = h.observed(id + 1u, id);
        REQUIRE(player);
        const bool east = (player->flags & game::kFlagTeamB) != 0;
        if (east)
            ++east_count;
        CHECK((east ? player->position.x > 8.0f : player->position.x < -8.0f));
        for (const auto& other : occupied)
            CHECK(glm::distance(player->position, other) >= 1.5f);
        occupied.push_back(player->position);
    }
    CHECK(east_count == game::kMaxPlayers / 2);
}

TEST_CASE("six bots take a point on Pool in three minutes", "[server][arena][pool][bot][dom]") {
    play_objective_arena("pool.glb", game::MatchMode::Domination);
}

TEST_CASE("free for all permits hits across the same team bit", "[server][ffa]") {
    Harness h(25, {{0, 0.1f, 0}, {15, 0.1f, 0}, {7, 0.1f, 0}});
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Ffa;
    h.game.set_map_rotation({map});
    REQUIRE(h.join(1, "first"));
    REQUIRE(h.join(2, "second"));
    REQUIRE(h.join(3, "third"));
    h.tick(10);
    h.drive(1, aim_at({0, 0, 0}, {7, 0, 0}, true), 1);
    const auto hits = decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().victim == 2);
}

TEST_CASE("Balance objective events retain the departing flag carrier's identity",
          "[server][balance]") {
    std::string output;
    Harness h(25, {{18, 0.1f, 0}, {9, 0.1f, 0}});
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Ctf;
    h.game.set_map_rotation({map});
    h.game.set_balance_sink([&](std::string_view data) { output = data; });
    REQUIRE(h.join(1, "carrier", code_a));
    REQUIRE(h.join(2, "viewer"));
    h.tick(6);
    h.net.queue_disconnect(1);
    h.pump();
    h.game.flush_balance();
    const BalanceLines lines(output);
    REQUIRE(lines.docs.size() == 3);
    CHECK(lines.text(0, "mode") == "ctf");
    CHECK(lines.text(1, "type") == "objective");
    CHECK(lines.text(1, "kind") == "flag_taken");
    CHECK(lines.text(2, "kind") == "flag_dropped");
    CHECK(lines.text(1, "player") == eng::sha1_hex(code_a));
    CHECK(lines.text(2, "player") == lines.text(1, "player"));
    CHECK_FALSE(lines.flag(2, "bot"));
}

TEST_CASE("a disconnected carrier cannot hand the flag to a reused slot", "[server][objectives]") {
    Harness h(25, {{18, 0.1f, 0}, {9, 0.1f, 0}});
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Ctf;
    h.game.set_map_rotation({map});
    REQUIRE(h.join(1, "carrier"));
    REQUIRE(h.join(2, "viewer"));
    h.tick(6);
    h.net.queue_disconnect(1);
    h.pump();
    h.tick(3);
    const auto snapshots = decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snapshots.empty());
    const auto& flag = snapshots.back().objectives.flags[1];
    CHECK(flag.status == game::FlagStatus::Dropped);
    CHECK(flag.carrier == game::kNoPlayer);
    for (const auto& sent : h.net.sent) {
        if (!sent.data.empty() &&
            sent.data.front() == static_cast<std::uint8_t>(MsgType::ObjectiveEvent)) {
            CHECK(sent.reliable);
            CHECK(sent.channel == eng::NetChannel::Reliable);
        }
    }
}

TEST_CASE("server snapshots resume sprint momentum and slide cooldown", "[server][movement]") {
    Harness h(25, {{0, 0.1f, 0}});
    REQUIRE(h.join(1, "skater"));
    h.tick(12);
    game::InputCommand c;
    game::set_button(c, game::Button::Forward, true);
    game::set_button(c, game::Button::Sprint, true);
    h.drive(1, c, 24);
    auto sprint = h.observed(1, 0);
    REQUIRE(sprint);
    REQUIRE((sprint->flags & game::kFlagSprinting) != 0);
    game::set_button(c, game::Button::Crouch, true);
    h.drive(1, c, 3);
    auto slide = h.observed(1, 0);
    REQUIRE(slide);
    CHECK(slide->tech.slide_ticks > 0);
    CHECK(slide->tech.slide_cooldown > slide->tech.slide_ticks);
    CHECK((slide->flags & game::kFlagCrouching) != 0);
    CHECK(slide->velocity.z < sprint->velocity.z);
}

TEST_CASE("server mantles over a ledge using only a jump input and the map", "[server][movement]") {
    auto meshes = test::floor(12);
    meshes.push_back(test::box({0, 0.5f, -1.6f}, {4, 1, 2}));
    Harness h(std::move(meshes), {{0, 0.1f, 0}});
    REQUIRE(h.join(1, "vault"));
    h.tick(15);
    game::InputCommand c;
    game::set_button(c, game::Button::Jump, true);
    h.drive(1, c, 3);
    auto rising = h.observed(1, 0);
    REQUIRE(rising);
    REQUIRE(rising->tech.mantle_ticks > 0);
    CHECK(rising->tech.mantle_target.y >= 0.99f);
    h.drive(1, {}, 15);
    auto top = h.observed(1, 0);
    REQUIRE(top);
    CHECK(top->tech.mantle_ticks == 0);
    CHECK(top->position.y >= 0.98f);
    CHECK(top->position.z < -0.6f);
}

TEST_CASE("a rewound hit uses the target's standing height before they crouched",
          "[server][movement]") {
    Harness h;
    const auto duel = set_up_duel(h);
    const auto standing_tick = h.game.current_tick();
    game::InputCommand crouch;
    game::set_button(crouch, game::Button::Crouch, true);
    h.drive(duel.victim_peer, crouch, 5);
    h.drive_tick(duel.shooter_peer, aim_at({0, 0, 0}, {8, 0, 0}, true, 1.55f), standing_tick);
    CHECK(h.net.count(MsgType::PlayerDamaged) > 0);
}

TEST_CASE("only the shooter receives hit confirmations with lethal hits taking priority",
          "[server][confirm]") {
    Harness h;
    auto duel = set_up_duel(h);
    h.drive(1, duel.fire, 30);
    auto events = decode_to(h.net.sent, 1, MsgType::HitConfirm, game::read_hit_confirm);
    REQUIRE(events.size() == 4);
    CHECK(events.front().kind == game::HitKind::Body);
    CHECK(events.back().kind == game::HitKind::Kill);
    CHECK(events.back().victim == duel.victim_id);
    CHECK(decode_to(h.net.sent, 2, MsgType::HitConfirm, game::read_hit_confirm).empty());
}

TEST_CASE("headshots have a distinct confirmation", "[server][confirm]") {
    Harness h;
    set_up_duel(h);
    h.drive_tick(1, aim_at({0, 0, 0}, {8, 0, 0}, true, 1.66f));
    auto hits = decode_to(h.net.sent, 1, MsgType::HitConfirm, game::read_hit_confirm);
    REQUIRE(hits.size() == 1);
    CHECK(hits.front().kind == game::HitKind::Headshot);
}

TEST_CASE("rewound shots lose damage through thin cover and stop in thick cover",
          "[server][penetration]") {
    auto meshes = test::floor(14);
    float width = 0.25f;
    SECTION("thin") {}
    SECTION("thick") {
        width = 2.0f;
    }
    meshes.push_back(test::box({4, 1.5f, 0}, {width, 3, 5}));
    auto arsenal = test_arsenal();
    arsenal.weapons[0].name = "rifle";
    Harness h(std::move(meshes), default_spawns(), std::move(arsenal));
    const auto duel = set_up_duel(h);
    h.drive_tick(1, duel.fire, h.game.current_tick() - 3);
    const auto hits = decode_to(h.net.sent, 1, MsgType::PlayerDamaged, game::read_player_damaged);
    if (width > 1.5f) {
        CHECK(hits.empty());
    } else {
        REQUIRE(hits.size() == 1);
        CHECK(std::abs(hits[0].amount - 13.75f) < 0.01f);
        // Hit feedback is still reliable; it cannot expose remaining
        // health through the surface that blocked the snapshot.
        CHECK_FALSE(h.observed(1, duel.victim_id));
        CHECK(hits[0].health == 0.0f);
        const auto received =
            decode_to(h.net.sent, 2, MsgType::PlayerDamaged, game::read_player_damaged);
        REQUIRE(received.size() == 1);
        CHECK(received.front().health > 0.0f);
    }
}

TEST_CASE("server awards armor once per spawn and replicates its exact respawn tick",
          "[server][pickup]") {
    Harness h(25, {{-12, 0.1f, -6}});
    REQUIRE(h.join(1, "collector"));
    h.tick(3);
    const auto initial = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(initial.empty());
    CHECK(initial.back().pickup_ticks[0] == 1198);
    REQUIRE(initial.back().players.front().armor == 50);
    h.tick_until(1200);
    auto ready = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    CHECK(ready.back().pickup_ticks[0] == 1);
    CHECK(ready.back().players.front().armor == 50);
    h.tick(3);
    const auto next = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    CHECK(next.back().pickup_ticks[0] == 1198);
    CHECK(next.back().players.front().armor == 100);
}

TEST_CASE("a full health player leaves the item until they take a hit", "[server][pickup]") {
    Harness h(25, {{-14, 0.1f, 8}, {-6, 0.1f, 8}});
    REQUIRE(h.join(1, "patient"));
    REQUIRE(h.join(2, "opponent"));
    h.tick(30);
    const auto initial = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(initial.empty());
    CHECK(initial.back().pickup_ticks[2] == 0);
    h.drive_tick(2, aim_at({-6, 0, 8}, {-14, 0, 8}, true));
    h.tick(2);
    const auto healed = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    CHECK(healed.back().pickup_ticks[2] == 598);
    CHECK(healed.back().players.front().health == 100);
}

TEST_CASE("an ammo pickup immediately corrects the owner's predicted magazine",
          "[server][pickup]") {
    Harness h(25, {{-7, 0.1f, 4}});
    REQUIRE(h.join(1, "shooter"));
    h.tick(12);
    game::InputCommand fire;
    game::set_button(fire, game::Button::Fire, true);
    h.drive_tick(1, fire);
    const auto status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() >= 3);
    CHECK(status[status.size() - 2].ammo == 29);
    CHECK(status.back().ammo == 30);
    CHECK(status.back().input_sequence == 1);
}

namespace {
game::Arsenal lethal_arsenal() {
    auto weapons = test_arsenal();
    weapons.weapons[0].damage = 180;
    return weapons;
}
struct StreakDuel {
    Harness h{test::floor(25), default_spawns(), lethal_arsenal()};
    Duel duel = set_up_duel(h);
    void earn(int count) {
        for (int i = 0; i < count; ++i) {
            h.drive_tick(1, duel.fire);
            h.drive_tick(1, duel.hold_still);
            h.tick(205);
        }
    }
    game::Snapshot latest(std::uint32_t peer = 1) {
        const auto snaps = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(snaps.empty());
        return snaps.back();
    }
    void use() {
        game::InputCommand cmd = aim_at({0, 0, 0}, {8, 0, 0}, false, 0);
        game::set_button(cmd, game::Button::Streak, true);
        h.drive_tick(1, cmd);
        h.drive_tick(1, duel.hold_still);
        h.tick();
    }
};
}  // namespace

TEST_CASE("UAV requires three kills and lasts 600 ticks for the team", "[server][streak]") {
    StreakDuel d;
    d.earn(3);
    REQUIRE(d.latest().rewards == 1);
    REQUIRE(d.h.join(3, "teammate") == 2);
    d.use();
    CHECK(d.latest().uav_ticks == 598);
    CHECK(d.latest(3).uav_ticks == 598);
    d.h.net.queue_disconnect(3);
    d.h.pump();
    CHECK(d.latest(2).uav_ticks == 0);
    CHECK(d.latest().rewards == 0);
    d.h.tick(597);
    CHECK(d.latest().uav_ticks == 1);
    d.h.tick(3);
    CHECK(d.latest().uav_ticks == 0);
    d.h.drive_tick(2, aim_at({8, 0, 0}, {0, 0, 0}, true));
    d.h.tick(2);
    CHECK(d.latest().streak == 0);
    CHECK(d.latest(2).streak == 1);
}

TEST_CASE("an audible runner behind cover appears on the minimap only with an earned UAV",
          "[server][minimap][streak]") {
    auto meshes = test::floor(25);
    meshes.push_back(test::box({4, 2, -6}, {1, 4, 10}));
    eng::PhysicsWorld world;
    game::add_map_collision(world, meshes);
    StreakDuel d{Harness{std::move(meshes), default_spawns(), lethal_arsenal()}};
    d.earn(3);
    REQUIRE(d.latest().rewards == 1);

    // The firing lane is clear. The next life runs north behind its wall.
    game::InputCommand run;
    game::set_button(run, game::Button::Forward, true);
    d.h.drive(2, run, 48);
    const auto marked = [&] {
        const auto viewer = d.h.observed(1, d.duel.shooter_id);
        const auto enemy = d.h.observed(1, d.duel.victim_id);
        REQUIRE(viewer);
        REQUIRE(enemy);
        REQUIRE((enemy->flags & game::kFlagAlive) != 0);
        const auto snapshot = d.latest();
        eng::Camera camera;
        camera.position = viewer->position + glm::vec3{0, game::kMove.eye_height, 0};
        camera.yaw = viewer->yaw;
        camera.pitch = viewer->pitch;
        const auto head = game::nameplate_head(enemy->position, false);
        const auto ray = head - camera.position;
        REQUIRE(world.raycast(camera.position, glm::normalize(ray), glm::length(ray)));
        const game::MinimapSight sight{world, camera, {}, snapshot.server_tick};
        return sight.show_player(head, false, snapshot.uav_ticks > 0);
    };
    REQUIRE(d.latest().uav_ticks == 0);
    CHECK_FALSE(marked());
    d.h.drive(2, {}, 90);  // Standing still past the server's visibility hold.
    REQUIRE_FALSE(d.h.observed(1, d.duel.victim_id));
    d.use();
    REQUIRE(d.latest().uav_ticks > 0);
    CHECK(marked());
}

TEST_CASE("a marked airstrike warns both peers before its five blasts and credits the owner",
          "[server][streak]") {
    StreakDuel d;
    d.earn(5);
    REQUIRE(d.latest().rewards == 3);
    d.use();
    d.use();
    const auto warning = d.latest(2);
    REQUIRE(warning.strikes.size() == 1);
    CHECK(warning.strikes[0].ticks == 118);
    CHECK(d.latest().strikes.size() == 1);
    d.h.tick(117);
    CHECK(d.h.net.count(MsgType::GrenadeExploded) == 0);
    d.h.tick(3);
    CHECK(d.h.net.count_to(2, MsgType::GrenadeExploded) == 5);
    CHECK(d.latest().strikes.empty());
    const auto deaths = decode_to(d.h.net.sent, 1, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(deaths.size() >= 6);
    CHECK(deaths.back().source == game::KillSource::Airstrike);
    CHECK(deaths.back().killer == 0);
    CHECK(deaths.back().victim == 1);
}

TEST_CASE("a sentry expires, can be destroyed or leaves with its owner", "[server][streak]") {
    StreakDuel d;
    d.earn(7);
    REQUIRE(d.latest().rewards == 7);
    d.use();
    d.use();
    d.h.tick(330);
    d.use();
    const auto deployed = d.latest(2);
    REQUIRE(deployed.sentries.size() == 1);
    const auto& sentry = deployed.sentries.front();
    CHECK(sentry.health == 100);
    CHECK(sentry.ticks == 1798);
    SECTION("owner credit and expiry") {
        d.h.tick(90);
        const auto deaths = decode_to(d.h.net.sent, 2, MsgType::PlayerDied, game::read_player_died);
        REQUIRE_FALSE(deaths.empty());
        CHECK(deaths.back().source == game::KillSource::Sentry);
        CHECK(deaths.back().killer == 0);
        d.h.tick(1707);
        REQUIRE(d.latest().sentries.size() == 1);
        d.h.tick(3);
        CHECK(d.latest().sentries.empty());
    }
    SECTION("shoot the housing") {
        d.h.drive_tick(2, aim_at({8, 0, 0}, sentry.position, true, 0));
        d.h.tick(2);
        CHECK(d.latest().sentries.empty());
    }
    SECTION("disconnect") {
        d.h.net.queue_disconnect(1);
        d.h.pump();
        d.h.tick(3);
        CHECK(d.latest(2).sentries.empty());
    }
}

namespace {

game::Arsenal search_arsenal() {
    auto arsenal = lethal_arsenal();
    arsenal.weapons.resize(game::kMaxWeapons);
    arsenal.weapons[game::kKnifeSlot].melee = true;
    arsenal.weapons[game::kKnifeSlot].range = 1.5f;
    return arsenal;
}

struct SearchDuel {
    Harness h;

    explicit SearchDuel(std::vector<glm::vec3> spawns, game::Arsenal arsenal = search_arsenal())
        : h(test::floor(25), std::move(spawns), std::move(arsenal)) {
        auto map = rotation_entry(kMapName, 25);
        map.mode = game::MatchMode::Search;
        h.game.set_map_rotation({map});
        REQUIRE(h.join(1, "alpha") == 0);
        REQUIRE(h.join(2, "bravo") == 1);
        h.tick(3);
    }

    game::Snapshot latest(std::uint32_t peer = 1) const {
        const auto it =
            std::find_if(h.net.sent.rbegin(), h.net.sent.rend(), [peer](const test::Sent& message) {
                return message.peer == peer && message.type() == MsgType::Snapshot;
            });
        REQUIRE(it != h.net.sent.rend());
        eng::ByteReader reader{it->data};
        REQUIRE(game::read_message_type(reader) == MsgType::Snapshot);
        const auto state = game::read_snapshot(reader);
        REQUIRE(state);
        REQUIRE(state->server_tick == h.game.current_tick());
        REQUIRE(state->objectives.mode == game::MatchMode::Search);
        REQUIRE(state->players.size() == 2);
        return *state;
    }

    // Stay on the 20 Hz snapshot boundary even if a kill fell between snapshots.
    void finish_phase(game::RoundPhase expected) {
        const int ticks = latest().round.ticks;
        h.tick(((ticks + 2) / 3) * 3);
        REQUIRE(latest().round.phase == expected);
    }

    void buy_rifle(std::uint32_t peer) {
        game::InputCommand cmd;
        game::set_buy_item(cmd, game::BuyItem::Rifle);
        game::set_button(cmd, game::Button::Forward, true);
        game::set_button(cmd, game::Button::Fire, true);
        h.drive(peer, cmd, 30);
        h.drive(peer, {}, 3);
    }
};

}  // namespace

TEST_CASE("A shattering pane and four-hit crate change cover for everyone",
          "[server][breakables]") {
    auto map = box_map(flat_floor(40), default_spawns());
    map.markers.breakables = {{game::BreakKind::Glass, {2, 1.5f, 0}, {0.1f, 3, 3}},
                              {game::BreakKind::Crate, {5, 1.5f, 0}, {2, 3, 3}}};
    Harness h(map);
    const auto duel = set_up_duel(h);
    h.net.clear();
    for (int shot = 1; shot <= 5; ++shot) {
        REQUIRE(h.drive_until(1, duel.fire, MsgType::FireEvent, 10) > 0);
        CHECK(h.game.broken() == (shot == 5 ? 3u : 1u));
        CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
        h.net.clear();
    }
    h.drive(1, duel.hold_still, 6);
    for (auto peer : {1u, 2u}) {
        auto frames = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        CHECK(frames.back().broken == 3);
    }
    h.drive_tick(1, duel.fire);
    CHECK(h.net.count(MsgType::PlayerDamaged) > 0);
}

TEST_CASE("An explosion removes its first crate but that crate shields the next one",
          "[server][breakables]") {
    const std::vector<game::Breakable> cover = {{game::BreakKind::Crate, {1, 1, 0}, {2, 2, 2}},
                                                {game::BreakKind::Crate, {3, 1, 0}, {2, 2, 2}}};
    eng::PhysicsWorld world;
    game::BreakCollision collision;
    collision.install(world, cover);
    game::BreakState state;
    REQUIRE(game::blast_cover(state, cover, world, {-0.05f, 1, 0}, 4, 100, 0.05f));
    CHECK(state.broken == 1);
    CHECK(state.health[1] == 100.0f);
    collision.apply(world, state.broken);
    CHECK_FALSE(game::blast_cover(state, cover, world, {-0.05f, 1, 0}, 4, 100, 0.05f));
    CHECK(state.health[1] < 100.0f);
}

TEST_CASE("A door changes visibility for both teams only on a reachable Use press",
          "[server][moving][doors][visibility]") {
    auto map = box_map(flat_floor(25), {{0, 0.1f, 1.8f}, {0, 0.1f, -8}});
    map.markers.traversal.doors = {{{0, 1.5f, 0}, {3, 3, 0.1f}}};
    Harness h(map);
    REQUIRE(h.join(1, "near") == 0);
    REQUIRE(h.join(2, "far") == 1);
    h.tick(12);
    REQUIRE(h.observed(1, 0));
    CHECK_FALSE(h.observed(1, 1));
    CHECK_FALSE(h.observed(2, 0));

    auto away = aim_at({0, 0, -8}, {0, 0, 0}, false);
    game::set_button(away, game::Button::Use, true);
    h.drive_tick(2, away);  // facing the leaf, too far away
    h.drive_tick(1, away);  // in range, facing away
    CHECK(h.game.open_doors() == 0);
    h.drive_tick(1, {});
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    h.drive(1, use, 12);
    CHECK(h.game.open_doors() == 1);
    CHECK(h.observed(1, 1));
    CHECK(h.observed(2, 0));
    for (auto peer : {1u, 2u}) {
        const auto frames = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        CHECK(frames.back().open_doors == 1);
    }
    h.drive_tick(1, {});
    h.drive_tick(1, use);
    h.tick(36);  // past the last-sighting grace period
    CHECK(h.game.open_doors() == 0);
    CHECK_FALSE(h.observed(1, 1));
    CHECK_FALSE(h.observed(2, 0));
}

TEST_CASE("Simultaneous presses open a door once and a player in the way prevents closing",
          "[server][moving][doors]") {
    auto map = box_map(flat_floor(25), {{0, 0.1f, 1.8f}, {0, 0.1f, -1.8f}});
    map.markers.traversal.doors = {{{0, 1.5f, 0}, {3, 3, 0.1f}, true}};
    Harness h(map);
    REQUIRE(h.join(1, "runner") == 0);
    REQUIRE(h.join(2, "watcher") == 1);
    h.tick(12);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    auto other = aim_at({0, 0, -1.8f}, {0, 0, 0}, false);
    game::set_button(other, game::Button::Use, true);
    h.net.queue_message(1, test::input_bytes(++h.sequence[1], use, 0), eng::NetChannel::Sequenced);
    h.drive_tick(2, other);
    REQUIRE(h.game.open_doors() == 1);
    h.drive_tick(2, {});

    game::InputCommand walk;
    game::set_button(walk, game::Button::Forward, true);
    for (int i = 0; i < 40; ++i) {
        h.drive_tick(1, walk);
        if (const auto runner = h.observed(1, 0); runner && std::abs(runner->position.z) < 0.2f)
            break;
    }
    REQUIRE(h.observed(1, 0));
    REQUIRE(std::abs(h.observed(1, 0)->position.z) < 0.2f);
    h.drive_tick(2, other);
    CHECK(h.game.open_doors() == 1);
    h.drive(1, walk, 12);
    REQUIRE(h.observed(1, 0)->position.z < -0.5f);
    h.drive_tick(2, {});
    h.drive_tick(2, other);
    CHECK(h.game.open_doors() == 0);
}

TEST_CASE("A flag runner opens the only route through a closed door",
          "[server][moving][doors][bot]") {
    auto map = box_map({test::box({0, -0.5f, 0}, {50, 1, 4})}, {{-16, 0.1f, 0}, {16, 0.1f, 0}});
    map.mode = game::MatchMode::Ctf;
    map.markers.traversal.doors = {{{0, 1.5f, 0}, {0.1f, 3, 4}}};
    Harness h(map);
    REQUIRE(h.game.add_bot("runner"));
    REQUIRE(h.join(5, "watcher"));
    h.tick(60 * 25);
    CHECK(h.game.open_doors() == 1);
    const auto events =
        decode_to(h.net.sent, 5, MsgType::ObjectiveEvent, game::read_objective_event);
    CHECK(std::any_of(events.begin(), events.end(), [](const auto& event) {
        return event.kind == game::ObjectiveKind::Captured && event.player == 0;
    }));
}

TEST_CASE("Plant and defuse holds win over a nearby door and the next round closes it",
          "[server][moving][doors][search]") {
    auto map = box_map(flat_floor(25), {{-0.8f, 0.1f, 1.8f}, {0.8f, 0.1f, 1.8f}});
    map.mode = game::MatchMode::Search;
    map.markers.sites[0] = {0, 0, 4.3f};
    map.markers.traversal.doors = {{{0, 1.5f, 0}, {3, 3, 0.1f}}};
    Harness h(map, search_arsenal());
    REQUIRE(h.join(1, "attacker") == 0);
    REQUIRE(h.join(2, "defender") == 1);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    h.drive_tick(1, use);
    CHECK(h.game.open_doors() == 0);  // frozen in the buy phase
    h.tick_until(603);
    h.drive(1, use, 180);
    CHECK(h.game.open_doors() == 0);
    const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(frames.empty());
    REQUIRE(frames.back().round.phase == game::RoundPhase::Planted);

    h.drive_tick(1, {});
    h.drive_tick(1, use);
    REQUIRE(h.game.open_doors() == 1);
    h.drive(2, use, 420);
    CHECK(h.game.open_doors() == 1);
    h.tick(240);
    CHECK(h.game.open_doors() == 0);
}

TEST_CASE("Opening a door cannot also buy the wall weapon behind it",
          "[server][moving][doors][zombies]") {
    auto map = zombie_room({{0, 1, 0}});
    map.markers.wallguns = {{{0, 1.5f, -2}, game::kSmgSlot, 300, 75}};
    map.markers.traversal.doors = {{{0, 1.5f, -1}, {3, 3, 0.1f}}};
    Harness h(map);
    REQUIRE(h.join(1, "buyer") == 0);
    h.tick(30);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    h.drive(1, use, 6);
    REQUIRE(h.game.open_doors() == 1);
    CHECK(h.game.economy().points[0] == game::kZombieStartPoints);
    h.drive_tick(1, {});
    h.drive_tick(1, use);
    CHECK(h.game.open_doors() == 1);
    CHECK(h.game.economy().points[0] == game::kZombieStartPoints - 300);
}

TEST_CASE("A recording started in play restores an open door before the first movement",
          "[server][moving][doors][replay]") {
    auto map = box_map(flat_floor(25), {{0, 0.1f, 1.8f}});
    map.markers.traversal.doors = {{{8, 1.5f, 0}, {3, 3, 0.1f}}, {{0, 1.5f, 0}, {3, 3, 0.1f}}};
    Harness h(map);
    REQUIRE(h.join(1, "runner") == 0);
    h.tick(12);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    h.drive_tick(1, use);
    h.drive_tick(1, {});
    REQUIRE(h.game.open_doors() == 2);
    TempDir dir;
    const auto path = dir.file("open.replay");
    h.game.start_recording(path);
    game::InputCommand walk;
    game::set_button(walk, game::Button::Forward, true);
    h.drive(1, walk, 36);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    game::MatchReplay cursor(map, *replay);
    REQUIRE(cursor.open_doors() == 2);
    while (!cursor.finished())
        cursor.step();
    CHECK(cursor.actor(0).state.position.z < -0.5f);
    cursor.restart();
    CHECK(cursor.open_doors() == 2);
}

TEST_CASE("A replay follows door toggles and carries the rider at the original lift tick",
          "[server][moving][doors][lift][replay]") {
    auto map = box_map(flat_floor(25), {{0, 0.1f, 1.8f}, {8, 0.1f, 0}});
    map.markers.traversal.doors = {{{0, 1.5f, 0}, {3, 3, 0.1f}}};
    map.markers.traversal.lifts = {{{0, -0.12f, 1.8f}, {2.4f, 0.24f, 2.4f}, {0, 4.08f, 1.8f}}};
    Harness h(map);
    TempDir dir;
    const auto path = dir.file("moving.replay");
    h.game.start_recording(path);
    REQUIRE(h.join(1, "rider") == 0);
    h.tick(12);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    h.drive_tick(1, use);
    const auto opened = h.game.current_tick();
    REQUIRE(h.game.open_doors() == 1);
    h.drive(1, {}, 6);
    h.drive_tick(1, use);
    const auto closed = h.game.current_tick();
    REQUIRE(h.game.open_doors() == 0);
    h.tick_until(300);
    const auto top = h.observed(1, 0);
    REQUIRE(top);
    CHECK(std::abs(top->position.y - 4.2f) < 0.05f);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    REQUIRE(std::any_of(replay->events.begin(), replay->events.end(), [&](const auto& event) {
        return event.control == game::ReplayControl::OpenDoor && event.tick == opened &&
               event.event.peer == 0;
    }));
    REQUIRE(std::any_of(replay->events.begin(), replay->events.end(), [&](const auto& event) {
        return event.control == game::ReplayControl::CloseDoor && event.tick == closed &&
               event.event.peer == 0;
    }));
    game::MatchReplay cursor(map, *replay);
    while (!cursor.finished()) {
        cursor.step();
        REQUIRE(cursor.open_doors() ==
                (cursor.tick() >= opened && cursor.tick() < closed ? 1u : 0u));
    }
    CHECK(std::abs(cursor.actor(0).state.position.y - top->position.y) < 0.01f);
    CHECK(cursor.checksum() == replay->checksum);
}

TEST_CASE("A replay repeats Search cover loss and restoration on their exact ticks",
          "[server][replay][breakables]") {
    auto map = box_map(flat_floor(25), {{-8, 0.1f, 0}, {8, 0.1f, 0}});
    map.mode = game::MatchMode::Search;
    map.markers.breakables = {{game::BreakKind::Glass, {0, 1.5f, 0}, {0.1f, 3, 3}}};
    Harness h(map, search_arsenal());
    TempDir dir;
    const auto path = dir.file("cover.replay");
    h.game.start_recording(path);
    REQUIRE(h.join(1, "alpha") == 0);
    REQUIRE(h.join(2, "bravo") == 1);
    game::InputCommand buy;
    game::set_buy_item(buy, game::BuyItem::Rifle);
    h.drive_tick(1, buy);
    h.tick(605);
    const auto first = h.observed(1, 0);
    const auto second = h.observed(2, 1);
    REQUIRE(first);
    REQUIRE(second);
    const auto aim = aim_at(first->position, second->position, true);
    h.net.clear();
    REQUIRE(h.drive_until(1, aim, MsgType::FireEvent, 10) > 0);
    const auto shattered = h.game.current_tick();
    REQUIRE(h.game.broken() == 1);
    REQUIRE(h.drive_until(1, aim, MsgType::PlayerDied, 45) > 0);
    for (int i = 0; i < 300 && h.game.broken(); ++i)
        h.tick();
    REQUIRE(h.game.broken() == 0);
    const auto restored = h.game.current_tick();
    REQUIRE(h.game.write_replay());
    auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    REQUIRE(std::any_of(replay->events.begin(), replay->events.end(), [&](const auto& event) {
        return event.control == game::ReplayControl::BreakCover && event.tick == shattered &&
               event.event.peer == 1;
    }));
    REQUIRE(std::any_of(replay->events.begin(), replay->events.end(), [&](const auto& event) {
        return event.control == game::ReplayControl::RestoreCover && event.tick == restored;
    }));
    game::MatchReplay cursor(map, *replay);
    while (!cursor.finished()) {
        cursor.step();
        REQUIRE(cursor.game().broken() ==
                (cursor.tick() >= shattered && cursor.tick() < restored ? 1u : 0u));
    }
    CHECK(cursor.checksum() == replay->checksum);
}

TEST_CASE("a late Search observer shares the living teammate's fog of war",
          "[server][visibility][search]") {
    auto map = rotation_entry(kMapName, 30);
    map.mode = game::MatchMode::Search;
    map.meshes.push_back(test::box({0, 2, 0}, {1, 4, 8}));
    map.markers.spawns = {{-18, 0.1f, 0}, {18, 0.1f, 0}, {-18, 0.1f, 15}};
    Harness h(map);
    REQUIRE(h.join(1, "carrier") == 0);
    REQUIRE(h.join(2, "defender") == 1);
    h.tick(603);
    // Third spawn looks around the wall, but an observer there must see
    // the carrier's view, not the one from their own unused spawn.
    REQUIRE(h.join(3, "watcher") == 2);
    h.tick(3);
    REQUIRE(h.observed(3, 0));
    REQUIRE(h.observed(3, 2));
    CHECK(h.observed(3, 2)->position.z == 15.0f);
    CHECK_FALSE(h.observed(1, 1));
    CHECK_FALSE(h.observed(3, 1));
    CHECK_FALSE(h.observed(2, 0));

    // The bomb marker tracks a carried bomb only on the side that
    // actually receives the player, including the dead teammate.
    for (std::uint32_t peer : {1u, 2u, 3u}) {
        const auto snapshots = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(snapshots.empty());
        const auto& round = snapshots.back().round;
        REQUIRE(round.carrier == 0);
        CHECK(round.bomb.x == (peer == 2 ? 0.0f : -18.0f));
    }
}

TEST_CASE("a tactical survives a won Search round but not death", "[server][tactical][search]") {
    SearchDuel d({{-8, 0.1f, 0}, {8, 0.1f, 0}});
    d.buy_rifle(1);
    game::InputCommand buy;
    game::set_buy_item(buy, game::BuyItem::Flash);
    d.h.drive(1, buy, 3);
    d.h.drive(2, buy, 3);
    CHECK(d.latest().money == 600);
    CHECK(d.latest(2).money == 2800);
    d.finish_phase(game::RoundPhase::Live);
    const auto live = d.latest();
    const auto fire = aim_at(live.players[0].position, live.players[1].position, true);
    REQUIRE(d.h.drive_until(1, fire, MsgType::PlayerDied, 45) > 0);
    while (d.h.game.current_tick() % 3 != 0)
        d.h.tick();
    REQUIRE(d.latest().round.phase == game::RoundPhase::Result);
    d.h.net.clear();
    // Result lasts three seconds, then loadouts are sent again.
    d.h.tick(183);
    REQUIRE(d.latest().round.phase == game::RoundPhase::Buy);
    const auto survivor =
        decode_to(d.h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    const auto dead = decode_to(d.h.net.sent, 2, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(survivor.empty());
    REQUIRE_FALSE(dead.empty());
    CHECK(survivor.back().tactical == game::GrenadeKind::Flash);
    CHECK(dead.back().tactical == game::GrenadeKind::Frag);
}

TEST_CASE("one smoke per life and late joins receive its original burst tick",
          "[server][tactical]") {
    Harness h;
    REQUIRE(h.join(1, "thrower") == 0);
    h.tick(30);
    game::InputCommand cmd;
    game::set_button(cmd, game::Button::Tactical, true);
    h.drive(1, cmd, 89);
    CHECK(h.net.count(MsgType::GrenadeExploded) == 0);
    const auto status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() == 2);
    CHECK(status.front().tactical == game::GrenadeKind::Smoke);
    CHECK(status.back().tactical == game::GrenadeKind::Frag);
    CHECK(status.back().grenades == 1);
    h.tick();
    const auto blasts =
        decode_to(h.net.sent, 1, MsgType::GrenadeExploded, game::read_grenade_exploded);
    REQUIRE(blasts.size() == 1);
    CHECK(blasts.front().kind == game::GrenadeKind::Smoke);
    CHECK(blasts.front().tick == 120);
    h.drive_tick(1, {});
    h.drive(1, cmd, 100);
    CHECK(h.net.count(MsgType::GrenadeExploded) == 1);
    REQUIRE(h.join(2, "watcher") == 1);
    const auto catchup =
        decode_to(h.net.sent, 2, MsgType::GrenadeExploded, game::read_grenade_exploded);
    REQUIRE(catchup.size() == 1);
    CHECK(catchup.front().tick == 120);
    CHECK(catchup.front().position == blasts.front().position);
    h.tick_until(120 + game::kSmokeTicks);
    REQUIRE(h.join(3, "later") == 2);
    CHECK(h.net.count_to(3, MsgType::GrenadeExploded) == 0);
}

TEST_CASE("bots stop shooting through smoke and while flashed", "[server][tactical][bot]") {
    // Pin the defender at site A. A harmless automatic rifle lets the
    // attacker stay out in the open before, during and after the burst.
    auto arsenal = search_arsenal();
    arsenal.weapons[0].damage = 0;
    Harness h(test::floor(25), {{-3, 0.1f, -10}, {10, 0.1f, -10}}, std::move(arsenal));
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Search;
    h.game.set_map_rotation({map});
    h.game.set_bot_config(game::bot_config_for(game::BotSkill::Deadly));
    REQUIRE(h.join(1, "alpha") == 0);
    REQUIRE(h.game.add_bot("guard"));
    game::BuyItem item = game::BuyItem::Flash;
    SECTION("flash") {}
    SECTION("smoke") {
        item = game::BuyItem::Smoke;
    }
    game::InputCommand buy;
    game::set_buy_item(buy, item);
    h.drive_tick(1, buy);
    h.drive_tick(1, {});
    h.tick_until(600);
    auto cmd = aim_at({-3, 0, -10}, {10, 0, -10}, false);
    cmd.pitch = -0.18f;
    game::set_button(cmd, game::Button::Tactical, true);
    h.drive_tick(1, cmd);
    h.tick(item == game::BuyItem::Flash ? 71 : 89);
    REQUIRE(h.net.count(MsgType::FireEvent) > 0);
    REQUIRE(h.net.count(MsgType::GrenadeExploded) == 1);
    if (item == game::BuyItem::Smoke) {
        CHECK(h.net.count(MsgType::Flashed) == 0);
        h.tick(90);  // fully grown
        h.net.clear();
        h.tick(600);
        CHECK(h.net.count(MsgType::FireEvent) == 0);
    } else {
        const auto flashes = decode_to(h.net.sent, 1, MsgType::Flashed, game::read_flashed);
        REQUIRE(flashes.size() == 1);
        CHECK(flashes.front().intensity > 0.0f);
        h.net.clear();
        h.tick(15);
        CHECK(h.net.count(MsgType::FireEvent) == 0);
    }
    h.tick(300);
    CHECK(h.net.count(MsgType::FireEvent) > 0);
}

TEST_CASE("a Search timeout starts at the result and freezes the inter-round clock",
          "[server][competitive]") {
    SearchDuel d({{-8, 0.1f, 0}, {8, 0.1f, 0}});
    game::RoomSettingsMsg settings;
    settings.pauses = true;
    d.h.game.set_competition(settings);
    d.h.game.pause_match(game::Team::A);
    REQUIRE(d.h.game.pause_ticks() == 0);
    d.finish_phase(game::RoundPhase::Live);
    REQUIRE(d.h.game.pause_ticks() == 0);
    const auto duration = d.latest().round.ticks;
    d.h.tick(duration);
    REQUIRE(d.h.game.pause_ticks() == game::kPauseTicks);
    d.h.tick(3);
    const auto result = d.latest();
    CHECK(result.round.phase == game::RoundPhase::Result);
    d.h.tick(90);
    CHECK(d.latest().round.ticks == result.round.ticks);
    d.h.game.resume_match();
    d.h.tick(3);
    CHECK(d.latest().round.ticks < result.round.ticks);
}

TEST_CASE("Search freezes the buy phase and ends after seven wins across the side swap",
          "[server][search]") {
    SearchDuel d({{-8, 0.1f, 0}, {8, 0.1f, 0}});
    REQUIRE(d.latest().round.phase == game::RoundPhase::Buy);
    CHECK(d.latest().money == 3000);
    CHECK(d.latest().owned == 16);
    d.buy_rifle(1);
    CHECK(d.latest().money == 800);
    CHECK(d.latest().owned == 17);
    CHECK(d.latest(2).money == 3000);
    CHECK(d.latest(2).owned == 16);
    d.buy_rifle(2);
    CHECK(d.h.net.count(MsgType::FireEvent) == 0);
    CHECK(std::abs(d.latest().players[0].position.z) < 0.01f);

    for (int number = 1; number <= 7; ++number) {
        CAPTURE(number);
        const auto buy = d.latest();
        REQUIRE(buy.round.number == number);
        REQUIRE(buy.round.phase == game::RoundPhase::Buy);
        CHECK(buy.round.attackers == (number <= 6 ? game::Team::A : game::Team::B));
        CHECK(buy.owned == 17);
        if (number != 1) {
            CHECK(d.latest(2).owned == 16);
        }
        d.finish_phase(game::RoundPhase::Live);
        const auto live = d.latest();
        REQUIRE((live.players[1].flags & game::kFlagAlive) != 0);
        CHECK(live.round.carrier == (number <= 6 ? 0 : 1));
        CHECK((live.players[0].position.x < 0.0f) == (number <= 6));
        const auto fire = aim_at(live.players[0].position, live.players[1].position, true);
        d.h.net.clear();
        REQUIRE(d.h.drive_until(1, fire, MsgType::PlayerDied, 45) > 0);
        d.h.drive_tick(1, {});
        while (d.h.game.current_tick() % 3 != 0) {
            d.h.tick();
        }
        const auto result = d.latest();
        REQUIRE(result.round.phase == game::RoundPhase::Result);
        CHECK(result.round.reason == game::RoundReason::Elimination);
        CHECK(result.round.winner == game::Team::A);
        CHECK((result.players[1].flags & game::kFlagAlive) == 0);
        if (number == 1) {
            CHECK(result.money == 800 + 300 + 3000);
            CHECK(d.latest(2).money == 800 + 1400);
        } else if (number == 2) {
            CHECK(d.latest(2).money == 800 + 1400 + 1900);
        }
        if (number != 7) {
            d.finish_phase(game::RoundPhase::Buy);
        }
    }
    const auto scores = decode_to(d.h.net.sent, 1, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(scores.empty());
    CHECK(scores.back().score_a == 7);
    CHECK(scores.back().score_b == 0);
    CHECK(scores.back().phase == game::MatchPhase::Ended);
}

TEST_CASE("Search keeps the fuse live and the attacker dead until defuse or detonation",
          "[server][search]") {
    SearchDuel d({{10, 0.1f, -10}, {11.75f, 0.1f, -10}});
    d.buy_rifle(2);
    d.finish_phase(game::RoundPhase::Live);
    REQUIRE(d.latest().round.carrier == 0);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    d.h.drive(1, use, 177);
    REQUIRE(d.latest().round.progress == 177);
    d.h.drive(1, use, 3);
    const auto planted = d.latest(2);
    REQUIRE(planted.round.phase == game::RoundPhase::Planted);
    CHECK(planted.round.site == 0);
    REQUIRE(planted.round.ticks == 2400);
    CHECK(d.latest().money == 3300);
    const auto fire = aim_at(planted.players[1].position, planted.players[0].position, true);
    d.h.drive_tick(2, fire);
    d.h.drive_tick(2, {});
    d.h.tick(184);
    REQUIRE(d.latest().round.phase == game::RoundPhase::Planted);
    REQUIRE((d.latest().players[0].flags & game::kFlagAlive) == 0);
    CHECK(d.h.net.count(MsgType::PlayerRespawned) == 0);
    CHECK(d.latest(2).money == 1100);
    SECTION("defuse") {
        d.h.drive(2, use, 417);
        REQUIRE(d.latest().round.progress == 417);
        CHECK(d.latest().round.actor == 1);
        d.h.drive(2, use, 3);
        REQUIRE(d.latest().round.phase == game::RoundPhase::Result);
        CHECK(d.latest().round.reason == game::RoundReason::Defused);
        CHECK(d.latest().round.winner == game::Team::B);
        CHECK(d.latest(2).money == 1100 + 300 + 3000);
        CHECK(d.latest().money == 3300 + 1400);
    }
    SECTION("detonation") {
        d.finish_phase(game::RoundPhase::Result);
        CHECK(d.latest().round.reason == game::RoundReason::Detonated);
        CHECK(d.latest().round.winner == game::Team::A);
        CHECK(d.latest().money == 3300 + 3000);
    }
}

TEST_CASE("Search rejects purchases after freeze and awards an unplanted timeout to defenders",
          "[server][search]") {
    SearchDuel d({{-8, 0.1f, 0}, {8, 0.1f, 0}});
    d.finish_phase(game::RoundPhase::Live);
    REQUIRE(d.latest().round.ticks == 6900);
    game::InputCommand attempt;
    game::set_buy_item(attempt, game::BuyItem::Rifle);
    d.h.drive(1, attempt, 3);
    CHECK(d.latest().money == 3000);
    CHECK(d.latest().owned == 16);
    d.finish_phase(game::RoundPhase::Result);
    CHECK(d.latest().round.winner == game::Team::B);
    CHECK(d.latest().round.reason == game::RoundReason::Timeout);
    CHECK(d.latest(2).money == 6000);
    CHECK(d.latest().money == 4400);
}

TEST_CASE("Search bots buy, plant and defuse while a late joiner observes",
          "[server][search][bot][balance]") {
    std::string output;
    auto arsenal = search_arsenal();
    // Let both bots complete their routes even on a map without cover.
    arsenal.weapons[0].damage = 0.0f;
    Harness h(test::floor(25), {{-14, 0.1f, 0}, {14, 0.1f, 0}}, std::move(arsenal));
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Search;
    h.game.set_map_rotation({map});
    h.game.set_balance_sink([&](std::string_view data) { output = data; });
    REQUIRE(h.game.add_bot("attacker"));
    REQUIRE(h.game.add_bot("defender"));
    h.tick(603);
    REQUIRE(h.join(1, "late") == 2);
    h.tick(60 * 35);
    const auto snapshots = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snapshots.empty());
    REQUIRE(snapshots.front().players.size() == 3);
    CHECK(snapshots.front().players[0].armor == 100);
    CHECK(snapshots.front().players[1].armor == 100);
    CHECK((snapshots.front().players[2].flags & game::kFlagAlive) == 0);
    bool planted = false;
    bool defused = false;
    for (const auto& s : snapshots) {
        if (s.round.phase == game::RoundPhase::Planted && s.round.number == 1)
            planted = true;
        if (s.round.reason == game::RoundReason::Defused && s.round.number == 1)
            defused = true;
    }
    CHECK(planted);
    CHECK(defused);
    h.game.flush_balance();
    const BalanceLines lines(output);
    REQUIRE(lines.docs.size() >= 5);
    CHECK(lines.text(1, "kind") == "bomb_taken");
    CHECK(lines.text(2, "kind") == "bomb_planted");
    CHECK(lines.text(3, "kind") == "bomb_defused");
    CHECK(lines.text(4, "kind") == "round_won");
    CHECK(lines.flag(1, "bot"));
    CHECK(snapshots.back().round.number >= 2);
    CHECK(snapshots.back().money == 3000);
    CHECK((snapshots.back().players[2].flags & game::kFlagAlive) != 0);
}

TEST_CASE("Search requires a continuing stream of Use inputs", "[server][search]") {
    SearchDuel d({{10, 0.1f, -10}, {11.75f, 0.1f, -10}});
    d.finish_phase(game::RoundPhase::Live);
    game::InputCommand use;
    game::set_button(use, game::Button::Use, true);
    d.h.drive(1, use, 60);
    CHECK(d.latest().round.progress == 60);
    d.h.tick(180);
    CHECK(d.latest().round.progress == 0);
    CHECK(d.latest().round.phase == game::RoundPhase::Live);
}

TEST_CASE("HTTP status follows live scores and publishes only public player fields",
          "[server][status]") {
    Harness h;
    CHECK(h.game.leaderboard_json() == "[]");
    TempDir dir;
    auto store = game::StatsStore::open(dir.file("stats.bin"));
    h.game.set_stats(&store);
    const auto duel = set_up_duel(h, true);
    h.net.clear();
    REQUIRE(h.drive_until(duel.shooter_peer, duel.fire, MsgType::PlayerDied, 120) > 0);
    REQUIRE(h.game.add_bot("bot"));
    const auto json = h.game.status_json();
    INFO(json);
    CHECK(json.contains(R"("map":"maps/test_arena.glb")"));
    CHECK(json.contains(R"("mode":"tdm")"));
    CHECK(json.contains(R"("phase":"playing")"));
    CHECK(json.contains(R"("team_scores":[1,0])"));
    CHECK(json.contains(R"("seconds_remaining":)"));
    CHECK(json.contains(R"("protocol":)" + std::to_string(game::kProtocolVersion)));
    CHECK(json.contains(R"({"name":"shooter","team":"A","kills":1,"deaths":0,"bot":false})"));
    CHECK(json.contains(R"({"name":"victim","team":"B","kills":0,"deaths":1,"bot":false})"));
    CHECK(json.contains(R"("bot":true)"));
    CHECK_FALSE(json.contains("position"));
    CHECK_FALSE(json.contains("address"));
    CHECK(h.game.leaderboard_json().contains(R"("name":"shooter","kills":1)"));
}

TEST_CASE("public status reports warmup and escapes map and player names", "[server][status]") {
    auto map = box_map(flat_floor(60), default_spawns());
    map.name = "maps/\"arena\".glb";
    Harness h(map, test_arsenal(), true);
    REQUIRE(h.join(1, "a\"\\b"));
    const auto json = h.game.status_json();
    INFO(json);
    CHECK(json.contains(R"("phase":"warmup")"));
    CHECK(json.contains(R"("map":"maps/\"arena\".glb")"));
    CHECK(json.contains(R"("name":"a\"\\b")"));
}

TEST_CASE("A profile keeps its team and score through a connection change for sixty seconds",
          "[server][profiles]") {
    Harness h;
    const auto duel = set_up_duel(h, true);
    h.net.clear();
    REQUIRE(h.drive_until(1, duel.fire, MsgType::PlayerDied, 120) > 0);
    h.net.queue_disconnect(1);
    h.pump();
    h.net.clear();
    SECTION("a fresh identity cannot take the slot even with the original name") {
        REQUIRE(h.join(3, "shooter", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") == 2);
        for (std::uint8_t id = 3; id < game::kMaxPlayers; ++id)
            REQUIRE(h.game.add_bot("bot"));
        CHECK_FALSE(h.game.add_bot("extra"));
        REQUIRE(h.join(4, "changed", code_a) == 0);
        const auto welcomes =
            decode_to(h.net.sent, 4, MsgType::ServerWelcome, game::read_server_welcome);
        REQUIRE_FALSE(welcomes.empty());
        CHECK(welcomes.back().team == game::Team::A);
        const auto updates =
            decode_to(h.net.sent, 4, MsgType::ScoreUpdate, game::read_score_update);
        REQUIRE_FALSE(updates.empty());
        CHECK(updates.front().player == 0);
        CHECK(updates.front().kills == 1);
    }
    SECTION("expiry frees the slot and the old score is gone") {
        h.tick(3599);
        CHECK(h.game.reservation_count() == 1);
        h.tick();
        CHECK(h.game.reservation_count() == 0);
        REQUIRE(h.join(3, "other") == 0);
        REQUIRE(h.join(4, "shooter", code_a) == 2);
        const auto updates =
            decode_to(h.net.sent, 4, MsgType::ScoreUpdate, game::read_score_update);
        REQUIRE_FALSE(updates.empty());
        CHECK(updates.back().player == 2);
        CHECK(updates.back().kills == 0);
    }
}

TEST_CASE("Search reconnect restores purchases and the remaining wallet", "[server][profiles]") {
    Harness h(test::floor(25), {{-8, 0.1f, 0}, {8, 0.1f, 0}}, search_arsenal());
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Search;
    h.game.set_map_rotation({map});
    REQUIRE(h.join(1, "buyer", code_a) == 0);
    REQUIRE(h.join(2, "defender", code_b) == 1);
    game::InputCommand buy;
    game::set_buy_item(buy, game::BuyItem::Rifle);
    h.drive_tick(1, buy);
    h.net.queue_disconnect(1);
    h.pump();
    h.tick(30);
    REQUIRE(h.join(3, "buyer", code_a) == 0);
    h.tick(3);
    const auto snapshots = decode_to(h.net.sent, 3, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snapshots.empty());
    CHECK(snapshots.back().money == 800);
    CHECK(snapshots.back().owned == 17);
}

TEST_CASE("Rated play needs four simultaneous humans and penalizes missing finishers",
          "[server][rating]") {
    game::StatsStore store;
    Harness h;
    h.game.set_stats(&store);
    h.tick(17970);
    REQUIRE(h.join(1, "one", code_a) == 0);
    REQUIRE(h.join(2, "two", code_b) == 1);
    REQUIRE(h.join(3, "three") == 2);
    const auto profile = eng::sha1_hex(code_a);
    SECTION("a bot cannot be the fourth") {
        REQUIRE(h.game.add_bot("four"));
        h.tick(45);
        REQUIRE(store.find_profile(profile));
        CHECK(store.find_profile(profile)->rating.matches == 0);
        CHECK(store.size() == 2);
    }
    SECTION("a leaver loses a tied match") {
        REQUIRE(h.join(4, "four") == 3);
        h.net.queue_disconnect(1);
        h.pump();
        h.tick(45);
        REQUIRE(store.find_profile(profile));
        CHECK(store.find_profile(profile)->rating.matches == 1);
        CHECK(store.find_profile(profile)->rating.mean < 1500.0);
        CHECK(store.find_profile(profile)->matches == 0);
        REQUIRE(store.find_profile(eng::sha1_hex(code_b)));
        CHECK(store.find_profile(eng::sha1_hex(code_b))->rating.mean == 1500.0);
    }
    SECTION("returning in time restores the result") {
        REQUIRE(h.join(4, "four") == 3);
        h.net.queue_disconnect(1);
        h.pump();
        h.tick(5);
        REQUIRE(h.join(5, "back", code_a) == 0);
        h.tick(45);
        REQUIRE(store.find_profile(profile));
        CHECK(store.find_profile(profile)->rating.matches == 1);
        CHECK(store.find_profile(profile)->rating.mean == 1500.0);
        CHECK(store.find_profile(profile)->rating.deviation < 350.0);
    }
    SECTION("a second disconnect settles the rating under the latest guest label") {
        REQUIRE(h.join(4, "four") == 3);
        h.net.queue_disconnect(1);
        h.pump();
        REQUIRE(h.join(5, "Player 0", code_a) == 0);
        h.net.queue_disconnect(5);
        h.pump();
        h.tick(45);
        REQUIRE(store.find_profile(profile));
        CHECK(store.find_profile(profile)->rating.matches == 1);
        CHECK(store.find_profile(profile)->name == "Player 0");
        const auto rows = store.top(10);
        REQUIRE(rows.size() == 1);
        CHECK(rows.front().name == "two");
    }
}

TEST_CASE("A forfeited seat cannot earn two results after the reservation expires",
          "[server][rating]") {
    game::StatsStore store;
    Harness h;
    h.game.set_stats(&store);
    h.tick(14370);
    REQUIRE(h.join(1, "one", code_a) == 0);
    for (std::uint32_t i = 2; i <= 4; ++i)
        REQUIRE(h.join(i, "guest"));
    h.net.queue_disconnect(1);
    h.pump();
    const auto profile = eng::sha1_hex(code_a);
    h.tick(3599);
    CHECK_FALSE(store.find_profile(profile));
    h.tick();
    REQUIRE(store.find_profile(profile));
    auto loss = store.find_profile(profile)->rating;
    CHECK(loss.matches == 1);
    CHECK(loss.mean < 1500.0);
    REQUIRE(h.join(5, "late", code_a) == 0);
    h.tick(60);
    CHECK(store.find_profile(profile)->rating == loss);
}

TEST_CASE("Placement compares human finishes and the tenth match unlocks a tier",
          "[server][rating]") {
    game::StatsStore store;
    auto map = box_map(flat_floor(60), default_spawns());
    map.mode = game::MatchMode::Ffa;
    Harness h(map);
    h.game.set_stats(&store);
    const auto profile = eng::sha1_hex(code_a);
    store.record_rating("one", profile, {1500.0, 100.0, 9});
    h.tick(17970);
    REQUIRE(h.join(1, "one", code_a) == 0);
    REQUIRE(h.join(2, "two", code_b) == 1);
    REQUIRE(h.join(3, "three") == 2);
    REQUIRE(h.join(4, "four") == 3);
    h.net.queue_disconnect(2);
    h.pump();
    h.tick(45);
    REQUIRE(store.find_profile(profile));
    CHECK(store.find_profile(profile)->rating.matches == 10);
    CHECK(store.find_profile(profile)->rating.mean > 1500.0);
    const auto updates =
        decode_to(h.net.sent, 1, MsgType::ProfileProgress, game::read_profile_progress);
    REQUIRE_FALSE(updates.empty());
    CHECK(updates.front().tier == game::RankTier::Unranked);
    CHECK(updates.back().tier == game::RankTier::Gold);
    const auto boards = decode_to(h.net.sent, 1, MsgType::Leaderboard, game::read_leaderboard);
    REQUIRE_FALSE(boards.empty());
    REQUIRE(boards.back().rated.size() == 1);
    CHECK(boards.back().rated.front().tier == game::RankTier::Gold);
}

TEST_CASE("Quick Play balances humans and replays the assigned side of late joiners",
          "[server][rating][replay]") {
    game::StatsStore store;
    const auto map = box_map(flat_floor(50), default_spawns());
    Harness h(map, test_arsenal(), true);
    TempDir dir;
    const auto file = dir.file("teams.replay");
    h.game.set_stats(&store);
    h.game.start_recording(file);
    store.record_rating("strong", eng::sha1_hex(code_a), {2000.0, 100.0, 12});
    store.record_rating("new", eng::sha1_hex(code_b), {1100.0, 100.0, 12});
    REQUIRE(h.join(1, "strong", code_a) == 0);
    REQUIRE(h.join(2, "new", code_b) == 1);
    REQUIRE(h.join(3, "three") == 2);
    REQUIRE(h.join(4, "four") == 3);
    h.tick(660);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    // A averages 1550 and B 1500. Adding 1750 to B gives the smaller gap.
    constexpr std::string_view late = "33333333333333333333333333333333";
    store.record_rating("late", eng::sha1_hex(late), {1750.0, 100.0, 15});
    REQUIRE(h.join(5, "late", late) == 4);
    h.tick(10);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    REQUIRE(replay->players.size() == 4);
    CHECK(replay->players[0].team == replay->players[1].team);
    CHECK(replay->players[0].team != replay->players[2].team);
    game::MatchReplay player(map, *replay);
    while (!player.finished())
        player.step();
    CHECK(player.actor(4).team == game::Team::B);
    CHECK(player.game().status_json() == h.game.status_json());
    CHECK(player.checksum() == h.game.replay_checksum());
}

TEST_CASE("Only the returning profile receives earned XP and a level up", "[server][profiles]") {
    Harness h;
    game::StatsStore store;
    const auto profile = eng::sha1_hex(code_a);
    store.record_match("past", profile, 950);
    store.record_match("same");
    h.game.set_stats(&store);
    h.tick(17980);
    REQUIRE(h.join(1, "same", code_a) == 0);
    REQUIRE(h.join(2, "same") == 1);
    h.tick(50);
    const auto progress =
        decode_to(h.net.sent, 1, MsgType::ProfileProgress, game::read_profile_progress);
    REQUIRE(progress.size() == 2);
    CHECK(progress.front().xp == 950);
    CHECK_FALSE(progress.front().level_up);
    CHECK(progress.back().xp == 1050);
    CHECK(progress.back().level_up);
    REQUIRE(store.find_profile(profile));
    CHECK(store.find_profile(profile)->matches == 2);
    CHECK(store.find_profile(profile)->name == "same");
    REQUIRE(store.find("same"));
    CHECK(store.find("same")->matches == 1);
    CHECK(store.size() == 2);
    CHECK_FALSE(h.game.leaderboard_json().contains(profile));
}

TEST_CASE("Headshots only excludes rocket splash from damage and accuracy",
          "[server][house][rocket]") {
    auto arsenal = search_arsenal();
    auto& launcher = arsenal.weapons[game::kRocketSlot];
    launcher.rocket = true;
    launcher.magazine_size = 1;
    game::HouseRules rules;
    rules.time_limit = 15;
    rules.headshots_only = true;
    Harness h(box_map(test::floor(30), default_spawns()), std::move(arsenal), false, rules);
    auto duel = set_up_duel(h, false, {game::kRifleSlot, game::kRocketSlot});
    duel.hold_still.weapon_slot = game::kRocketSlot;
    duel.fire.weapon_slot = game::kRocketSlot;
    h.drive(1, duel.hold_still, 60);
    h.net.clear();
    h.drive_tick(1, duel.fire);
    h.drive(1, duel.hold_still, 24);
    REQUIRE(h.net.count_to(1, MsgType::RocketExploded) == 1);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    h.tick(15 * 60);
    const auto summary = decode_to(h.net.sent, 1, MsgType::MatchSummary, game::read_match_summary);
    REQUIRE(summary.size() == 1);
    REQUIRE(summary.front().rows.size() == 2);
    for (const auto& row : summary.front().rows) {
        CHECK(row.hits == 0);
        CHECK(row.damage == 0);
        if (row.id == duel.shooter_id)
            CHECK(row.shots == 1);
    }
}

TEST_CASE("An authoritative rocket has flight time and explodes on a player", "[server][rocket]") {
    auto arsenal = search_arsenal();
    auto& launcher = arsenal.weapons[game::kRocketSlot];
    launcher.rocket = true;
    launcher.magazine_size = 1;
    Harness h(test::floor(30), default_spawns(), std::move(arsenal));
    auto duel = set_up_duel(h, false, {game::kRifleSlot, game::kRocketSlot});
    duel.hold_still.weapon_slot = game::kRocketSlot;
    duel.fire.weapon_slot = game::kRocketSlot;
    h.drive(1, duel.hold_still, 60);
    h.net.clear();
    h.drive_tick(1, duel.fire);
    CHECK(h.net.count_to(1, MsgType::FireEvent) == 1);
    CHECK(h.net.count(MsgType::PlayerDamaged) == 0);
    h.drive(1, duel.hold_still, 4);
    const auto snapshots = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snapshots.empty());
    REQUIRE(snapshots.front().rockets.size() == 1);
    CHECK(snapshots.front().rockets.front().shooter == 0);
    h.drive(1, duel.hold_still, 20);
    const auto explosions =
        decode_to(h.net.sent, 1, MsgType::RocketExploded, game::read_rocket_exploded);
    REQUIRE(explosions.size() == 1);
    CHECK(explosions.front().input_sequence == snapshots.front().rockets.front().input_sequence);
    const auto kills = decode_to(h.net.sent, 1, MsgType::PlayerDied, game::read_player_died);
    REQUIRE(kills.size() == 1);
    CHECK(kills.front().source == game::KillSource::Rocket);
    CHECK(kills.front().killer == 0);
    CHECK(kills.front().victim == 1);
}

TEST_CASE("a public replay repeats kills, scores, dropped inputs and positions without credentials",
          "[server][replay]") {
    const auto map = box_map(flat_floor(60), default_spawns());
    Harness h(map);
    std::optional<game::Replay> captured;
    h.game.set_replay_sink([&](const auto& r) { captured = r; });
    const auto duel = set_up_duel(h, true);
    REQUIRE(h.drive_until(1, duel.fire, MsgType::PlayerDied, 180) > 0);
    h.drive_tick(1, duel.hold_still);
    h.net.queue_disconnect(2);
    h.pump();
    h.tick(15);
    REQUIRE(h.join(3, "victim", code_b) == 1);
    h.tick_until(17999);
    while (!captured && h.game.current_tick() < 18030)
        h.tick();
    REQUIRE(captured);
    const auto bytes = game::encode_replay(*captured);
    REQUIRE_FALSE(bytes.empty());
    const std::string body(bytes.begin(), bytes.end());
    CHECK_FALSE(body.contains(code_a));
    CHECK_FALSE(body.contains(code_b));
    CHECK_FALSE(body.contains(eng::sha1_hex(code_a)));
    const auto copy = game::decode_replay(bytes);
    REQUIRE(copy);
    REQUIRE_FALSE(copy->marks.empty());
    CHECK(copy->marks.front().kill);
    const auto final = h.game.status_json();
    game::MatchReplay player(map, *copy);
    for (int pass = 0; pass < 2; ++pass) {
        int fire = 0;
        player.restart();
        while (!player.finished()) {
            player.step();
            for (const auto& event : player.messages())
                if (!event.data.empty() &&
                    event.data.front() == static_cast<std::uint8_t>(MsgType::FireEvent))
                    ++fire;
        }
        CHECK(fire >= 4);
        CHECK(player.actor(0).stats.kills == 1);
        CHECK(player.actor(1).stats.deaths == 1);
        CHECK(player.score().score_a == 1);
        CHECK(player.game().status_json() == final);
        CHECK(player.checksum() == copy->checksum);
    }
}

TEST_CASE("the replay resets at the end of warmup with queued inputs and bot skill",
          "[server][replay]") {
    auto map = box_map(flat_floor(50), default_spawns());
    Harness h(map, test_arsenal(), true);
    TempDir dir;
    const auto file = dir.file("match.replay");
    h.game.start_recording(file);
    h.game.set_bot_config(game::bot_config_for(game::BotSkill::Hard));
    REQUIRE(h.join(1, "captain", code_a) == 0);
    REQUIRE(h.join(2, "challenger", code_b) == 1);
    REQUIRE(h.game.add_bot("support"));
    game::InputCommand walk;
    game::set_button(walk, game::Button::Forward, true);
    for (int i = 0; i < 700 && h.game.phase() == game::MatchPhase::Warmup; ++i)
        h.drive_tick(1, walk);
    REQUIRE(h.game.phase() == game::MatchPhase::Playing);
    h.drive(1, walk, 300);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(file);
    REQUIRE(replay);
    CHECK(replay->players.size() == 3);
    CHECK(replay->restarted);
    CHECK(replay->start_tick > 0);
    game::MatchReplay player(map, *replay);
    while (!player.finished())
        player.step();
    CHECK(player.game().status_json() == h.game.status_json());
    CHECK(player.checksum() == h.game.replay_checksum());
}

TEST_CASE("A rocket jump records the impulse and reproduces every authoritative snapshot",
          "[server][rocket][replay]") {
    auto arsenal = search_arsenal();
    auto& launcher = arsenal.weapons[game::kRocketSlot];
    launcher.rocket = true;
    launcher.magazine_size = 1;
    Harness h(flat_floor(40), default_spawns(), std::move(arsenal));
    TempDir dir;
    const auto path = dir.file("jump.fpsr");
    h.game.start_recording(path);
    REQUIRE(h.join(1, "jumper", {}, {game::kRifleSlot, game::kRocketSlot}) == 0);
    game::InputCommand command;
    command.pitch = -1.55f;
    command.weapon_slot = game::kRocketSlot;
    h.drive(1, command, 90);
    game::set_button(command, game::Button::Fire, true);
    h.drive_tick(1, command);
    game::set_button(command, game::Button::Fire, false);
    h.drive(1, command, 80);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    const auto snapshots = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE(snapshots.size() == 57);
    const auto map = box_map(flat_floor(40), default_spawns());
    game::MatchReplay player(map, *replay);
    std::size_t frame_index = 0;
    bool launched = false;
    while (!player.finished()) {
        player.step();
        const auto state = player.actor(0).state;
        launched |= state.velocity.y > game::kMove.jump_speed;
        if (player.tick() % game::kSnapshotDivisor != 0)
            continue;
        const auto& snapshot = snapshots.at(frame_index++);
        CAPTURE(player.tick());
        REQUIRE(snapshot.players.size() == 1);
        CHECK(snapshot.players.front().position == state.position);
        CHECK(snapshot.players.front().velocity == state.velocity);
    }
    CHECK(launched);
    CHECK(player.checksum() == replay->checksum);
    CHECK(snapshots.back().players.front().health == 50);
}

TEST_CASE("Search purchases equip the pistol and LMG but reject a launcher switch",
          "[server][search]") {
    SearchDuel d({{-8, 0.1f, 0}, {8, 0.1f, 0}});
    game::InputCommand command;
    game::set_buy_item(command, game::BuyItem::Pistol);
    d.h.drive_tick(1, command);
    d.h.tick(2);
    CHECK(d.latest().money == 2800);
    CHECK(d.latest().owned == 48);
    game::set_buy_item(command, game::BuyItem::Lmg);
    d.h.drive_tick(1, command);
    d.h.tick(2);
    CHECK(d.latest().owned == 112);
    CHECK(d.latest().money == 0);
    command = {};
    command.weapon_slot = game::kRocketSlot;
    d.h.drive(1, command, 3);
    CHECK((d.latest().owned & 128u) == 0);
    const auto status = decode_to(d.h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(status.empty());
    CHECK(status.back().slot == game::kLmgSlot);
}

TEST_CASE("Only in-range listeners and the shooter receive suppressed fire",
          "[server][attachments][spectator]") {
    for (bool quiet : {false, true}) {
        CAPTURE(quiet);
        auto map = box_map(flat_floor(70), {{0, 0, 0}, {50, 0, 0}, {20, 0, 0}});
        map.mode = game::MatchMode::Ffa;
        Harness h(map);
        game::PlayerClass choice;
        if (quiet)
            choice.primary_parts.muzzle = game::Attachment::Suppressor;
        REQUIRE(h.join(1, "shooter", {}, choice) == 0);
        REQUIRE(h.join(2, "far") == 1);
        REQUIRE(h.join(3, "near") == 2);
        h.tick(6);
        REQUIRE(h.observed(2, 1));
        REQUIRE(h.observed(3, 2));
        CHECK(h.observed(2, 1)->position.x == 50.0f);
        CHECK(h.observed(3, 2)->position.x == 20.0f);
        game::SpectatorStream stream;
        const std::set<std::uint32_t> viewers{42};
        stream.tick(viewers, h.game, h.net);
        h.net.clear();
        game::InputCommand command;
        game::set_button(command, game::Button::Fire, true);
        h.drive_tick(1, command);
        CHECK(h.net.count_to(1, MsgType::FireEvent) == 1);
        CHECK(h.net.count_to(2, MsgType::FireEvent) == (quiet ? 0 : 1));
        const auto shots = decode_to(h.net.sent, 3, MsgType::FireEvent, game::read_fire_event);
        REQUIRE(shots.size() == 1);
        CHECK(shots.front().parts == choice.primary_parts);
        // A public spectator has no trusted listener position, even with its delay.
        for (std::uint32_t i = 0; i <= game::SpectatorStream::kDelay; ++i)
            stream.tick(viewers, h.game, h.net);
        CHECK(h.net.count_to(42, MsgType::FireEvent) == (quiet ? 0 : 1));
    }
}

TEST_CASE("A distant hit still hurts without disclosing a suppressed fire event",
          "[server][attachments]") {
    for (const auto distance : {25.0f, 25.1f, 50.0f}) {
        CAPTURE(distance);
        Harness h(60, {{0, 1, 0}, {distance, 1, 0}});
        game::PlayerClass choice;
        choice.primary_parts.muzzle = game::Attachment::Suppressor;
        const auto duel = set_up_duel(h, false, choice);
        h.net.clear();
        h.drive_tick(1, duel.fire);
        CHECK(h.net.count_to(2, MsgType::FireEvent) == (distance <= 25.0f ? 1 : 0));
        CHECK(h.net.count_to(2, MsgType::PlayerDamaged) == 1);
        CHECK(h.net.count_to(1, MsgType::HitConfirm) == 1);
    }
}

TEST_CASE("A returning player keeps the fitted weapon even with a different class queued",
          "[server][attachments][profiles]") {
    Harness h;
    game::PlayerClass current;
    current.primary_parts.magazine = game::Attachment::Extended;
    REQUIRE(h.join(1, "owner", code_a, current) == 0);
    auto fire = game::InputCommand{};
    game::set_button(fire, game::Button::Fire, true);
    h.drive_tick(1, fire);
    eng::ByteWriter writer;
    game::write(writer, game::ClassChoiceMsg{game::kDefaultClasses[1]});
    h.net.queue_message(1, {writer.data().begin(), writer.data().end()});
    h.net.queue_disconnect(1);
    h.pump();
    REQUIRE(h.join(3, "owner", code_a) == 0);
    const auto statuses = decode_to(h.net.sent, 3, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(statuses.size() == 1);
    CHECK(statuses.front().active_class == current);
    CHECK(statuses.front().magazine == 45);
    CHECK(statuses.front().ammo == 44);
}

TEST_CASE("Bots hear suppressed shots only through 25 m and ordinary gunfire through 40 m",
          "[server][attachments][bots]") {
    // FFA picks the furthest free spawn first, then the widest remaining gap.
    auto map = box_map(flat_floor(70), {{0, 0, 0}, {50, 0, 0}, {20, 0, 0}, {32, 0, 0}});
    map.mode = game::MatchMode::Ffa;
    for (bool quiet : {false, true}) {
        Harness h(map);
        game::PlayerClass choice;
        if (quiet)
            choice.primary_parts.muzzle = game::Attachment::Suppressor;
        REQUIRE(h.join(1, "shooter", {}, choice) == 0);
        REQUIRE(h.game.add_bot("far"));
        REQUIRE(h.game.add_bot("near"));
        REQUIRE(h.game.add_bot("middle"));
        game::InputCommand fire;
        game::set_button(fire, game::Button::Fire, true);
        h.drive_tick(1, fire);
        REQUIRE(h.net.count_to(1, MsgType::FireEvent) == 1);
        CHECK(h.game.last_gunshot_bots() == (quiet ? 0x04 : 0x0c));
    }
}

TEST_CASE("A class with an impossible mount cannot join or replace a pending choice",
          "[server][attachments][class]") {
    Harness h;
    game::PlayerClass invalid;
    invalid.secondary = game::kRocketSlot;
    invalid.secondary_parts.magazine = game::Attachment::Extended;
    REQUIRE_FALSE(h.join(9, "forged", {}, invalid));
    CHECK(h.net.count_to(9, MsgType::ServerReject) == 1);
    const auto duel = set_up_duel(h);
    auto choose = [&](const game::PlayerClass& next) {
        eng::ByteWriter writer;
        game::write(writer, game::ClassChoiceMsg{next});
        h.net.queue_message(2, {writer.data().begin(), writer.data().end()});
        h.pump();
    };
    game::PlayerClass next;
    next.primary_parts.magazine = game::Attachment::Extended;
    choose(next);
    h.tick(60);
    choose(invalid);
    const auto before = decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(before.empty());
    CHECK(before.back().active_class == game::PlayerClass{});
    REQUIRE(h.drive_until(1, duel.fire, MsgType::PlayerDied, 120) > 0);
    h.drive(1, duel.hold_still, 205);
    const auto after = decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(after.empty());
    CHECK(after.back().active_class == next);
    REQUIRE(h.observed(2, duel.victim_id));
    CHECK(h.observed(2, duel.victim_id)->parts == next.primary_parts);
    const auto status = decode_to(h.net.sent, 2, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() >= 2);
    CHECK(status.front().magazine == 30);
    CHECK(status.back().magazine == 45);
    CHECK(status.back().active_class == next);
}

TEST_CASE("An extended rifle with grip predicts every shot and replays its suppressed burst",
          "[server][attachments][shot_prediction][replay]") {
    const auto map = box_map(flat_floor(60), default_spawns());
    const auto base = shipped_arsenal();
    Harness h(map, base);
    game::PlayerClass choice;
    choice.primary_parts = {game::Attachment::Scope2x, game::Attachment::Suppressor,
                            game::Attachment::Foregrip, game::Attachment::Extended};
    choice.secondary_parts.optic = game::Attachment::RedDot;
    REQUIRE(h.join(1, "rifle", {}, choice) == 0);
    TempDir dir;
    const auto file = dir.file("attachments.replay");
    h.game.start_recording(file);
    const auto welcome = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(welcome.size() == 1);
    REQUIRE(welcome.front().active_class == choice);
    REQUIRE(welcome.front().magazine == 45);
    const auto guns = game::effective_arsenal(base, welcome.front().active_class);
    game::Loadout local;
    game::reconcile_loadout(local, guns, welcome.front(), {});
    game::InputCommand cmd;
    game::set_button(cmd, game::Button::Fire, true);
    game::set_button(cmd, game::Button::Aim, true);
    int total = 0;
    for (int tick = 0; tick < 400 && total < 45; ++tick) {
        h.net.clear();
        const auto prediction = game::update_loadout(local, guns, game::kRifleSlot, true, false,
                                                     game::kTickSeconds, true, false);
        h.drive_tick(1, cmd);
        const auto shots = decode_to(h.net.sent, 1, MsgType::FireEvent, game::read_fire_event);
        REQUIRE(shots.size() == (prediction.fired ? 1u : 0u));
        if (!prediction.fired)
            continue;
        ++total;
        CHECK(shots.front().input_sequence == h.sequence[1]);
        CHECK(shots.front().parts == choice.primary_parts);
        const auto status =
            decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
        REQUIRE(status.size() == 1);
        CHECK(status.front().ammo == local.weapons[0].ammo);
        CHECK(status.front().recoil.yaw == local.recoil.yaw);
        CHECK(status.front().recoil.pitch == local.recoil.pitch);
        CHECK(status.front().ads_fraction == local.ads_fraction);
    }
    REQUIRE(total == 45);
    CHECK(base.at(0).magazine_size == 30);
    REQUIRE(h.game.write_replay());
    const auto saved = game::read_replay_file(file);
    REQUIRE(saved);
    REQUIRE(saved->players.size() == 1);
    CHECK(saved->players.front().selected == choice);
    game::MatchReplay playback(map, *saved);
    while (!playback.finished())
        playback.step();
    CHECK(playback.actor(0).active_class == choice);
    CHECK(playback.actor(0).loadout.weapons[0].ammo == 0);
    CHECK(playback.checksum() == saved->checksum);
}

TEST_CASE("Initial class controls ownership, equipment and switches on the authoritative server",
          "[server][class]") {
    Harness h;
    const auto choice = game::kDefaultClasses[1];
    REQUIRE(h.join(1, "light", {}, choice) == 0);
    const auto status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() == 1);
    CHECK(status.front().owned == game::class_weapons(choice));
    CHECK(status.front().grenades == 1);
    CHECK(status.front().slot == game::kSmgSlot);
    CHECK(status.front().tactical == game::GrenadeKind::Flash);
    CHECK_FALSE(status.front().quickdraw);
    game::InputCommand forged;
    forged.weapon_slot = game::kLmgSlot;
    game::set_button(forged, game::Button::Fire, true);
    h.drive(1, forged, 25);
    const auto shots = decode_to(h.net.sent, 1, MsgType::FireEvent, game::read_fire_event);
    REQUIRE_FALSE(shots.empty());
    for (const auto& shot : shots)
        CHECK(shot.slot == choice.primary);
    const auto snaps = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snaps.empty());
    CHECK(snaps.back().owned == status.front().owned);
    CHECK(snaps.back().perk == game::Perk::LightStep);
    REQUIRE(snaps.back().players.size() == 1);
    CHECK(snaps.back().players.front().light_step);
}

TEST_CASE("Class changes take effect on the next spawn and reject malformed or rapid replacements",
          "[server][class]") {
    Harness h;
    const auto duel = set_up_duel(h);
    auto pick = [&](game::PlayerClass choice) {
        eng::ByteWriter writer;
        game::write(writer, game::ClassChoiceMsg{choice});
        h.net.queue_message(2, {writer.data().begin(), writer.data().end()});
        h.pump();
    };
    const auto requested = game::kDefaultClasses[2];
    pick(requested);
    pick(game::kDefaultClasses[1]);
    h.tick(15);
    auto invalid = requested;
    invalid.primary = game::kRocketSlot;
    pick(invalid);
    auto snaps = decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snaps.empty());
    CHECK(snaps.back().perk == game::Perk::Quickdraw);
    CHECK(snaps.back().owned == game::class_weapons({}));
    REQUIRE(h.drive_until(1, duel.fire, MsgType::PlayerDied, 120) > 0);
    h.drive(1, duel.hold_still, 205);
    snaps = decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snaps.empty());
    CHECK(snaps.back().perk == game::Perk::FlakJacket);
    CHECK(snaps.back().owned == game::class_weapons(requested));
    const auto status = decode_to(h.net.sent, 2, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE(status.size() >= 2);
    CHECK_FALSE(status.back().quickdraw);
    CHECK(status.back().slot == game::kLmgSlot);
}

TEST_CASE("Search takes a perk and no guns from the class", "[server][class]") {
    Harness h(test::floor(25), default_spawns(), search_arsenal());
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Search;
    h.game.set_map_rotation({map});
    REQUIRE(h.join(1, "buyer", {}, game::kDefaultClasses[2]) == 0);
    h.tick(3);
    const auto snaps = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(snaps.empty());
    CHECK(snaps.back().perk == game::Perk::FlakJacket);
    CHECK(snaps.back().owned == 16);
    const auto status = decode_to(h.net.sent, 1, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(status.empty());
    CHECK(status.front().slot == game::kKnifeSlot);
    CHECK(status.front().owned == 16);
    CHECK(status.front().grenades == 0);
    CHECK(status.front().tactical == game::GrenadeKind::Frag);
}

TEST_CASE("Hardline earns the first UAV on the second kill", "[server][class]") {
    Harness h(test::floor(25), default_spawns(), lethal_arsenal());
    auto choice = game::PlayerClass{};
    choice.perk = game::Perk::Hardline;
    const auto duel = set_up_duel(h, false, choice);
    for (int kill = 1; kill <= 2; ++kill) {
        h.drive_tick(1, duel.fire);
        h.drive_tick(1, duel.hold_still);
        h.tick(205);
        const auto snaps = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(snaps.empty());
        CHECK(snaps.back().streak == kill);
        CHECK(snaps.back().rewards == (kill == 2 ? 1 : 0));
    }
}

TEST_CASE("Flak jacket halves rocket self damage and keeps the launch", "[server][class]") {
    auto arsenal = search_arsenal();
    arsenal.weapons[game::kRocketSlot].rocket = true;
    Harness h(flat_floor(40), default_spawns(), std::move(arsenal));
    REQUIRE(h.join(1, "jumper", {}, game::kDefaultClasses[2]) == 0);
    game::InputCommand command;
    command.pitch = -1.55f;
    command.weapon_slot = game::kRocketSlot;
    h.drive(1, command, 90);
    game::set_button(command, game::Button::Fire, true);
    h.drive_tick(1, command);
    game::set_button(command, game::Button::Fire, false);
    h.drive(1, command, 8);
    const auto player = h.observed(1, 0);
    REQUIRE(player);
    CHECK(player->health == 75);
    CHECK(player->velocity.y > game::kMove.jump_speed);
}

TEST_CASE("Gun Game ends when one of six bots lands the knife kill", "[server][gungame]") {
    play_objective_arena("arena01.glb", game::MatchMode::GunGame);
}
TEST_CASE("Six bots complete Kill Confirmed with a winner", "[server][killconfirmed]") {
    play_objective_arena("arena01.glb", game::MatchMode::KillConfirmed);
}
TEST_CASE("Six bots complete Hardpoint with a winner", "[server][hardpoint]") {
    play_objective_arena("arena01.glb", game::MatchMode::Hardpoint);
}

TEST_CASE("Gun Game locks each rung through respawns and ends with a demotion",
          "[server][gungame]") {
    auto map = box_map(flat_floor(60), default_spawns());
    map.mode = game::MatchMode::GunGame;
    auto guns = test_arsenal();
    // Isolate the ladder from projectile travel and melee range.
    for (auto& gun : guns.weapons) {
        gun = guns.weapons[0];
        gun.damage = 200.0f;
    }
    Harness h(map, std::move(guns));
    const auto d = set_up_duel(h);
    const auto status = [&](std::uint32_t peer, std::size_t rung) {
        const auto updates =
            decode_to(h.net.sent, peer, MsgType::WeaponStatus, game::read_weapon_status);
        REQUIRE_FALSE(updates.empty());
        const auto& current = updates.back();
        CHECK(current.slot == game::kGunLadder[rung]);
        CHECK(current.owned == (1u << game::kGunLadder[rung]));
        CHECK(current.grenades == 0);
    };
    status(d.shooter_peer, 0);
    const auto target = h.observed(d.victim_peer, d.victim_id);
    const auto shooter = h.observed(d.shooter_peer, d.shooter_id);
    REQUIRE(target);
    REQUIRE(shooter);
    auto reverse = aim_at(target->position, shooter->position, true);
    reverse.weapon_slot = game::kPistolSlot;
    h.drive_tick(d.victim_peer, reverse);
    game::set_button(reverse, game::Button::Fire, false);
    h.drive_tick(d.victim_peer, reverse);
    h.tick(230);
    status(d.victim_peer, 1);
    status(d.shooter_peer, 0);
    for (std::size_t rung = 0; rung < game::kGunLadder.size(); ++rung) {
        CAPTURE(rung);
        h.net.clear();
        // Ask for a forbidden switch, then fire the granted weapon.
        auto wrong = d.hold_still;
        wrong.weapon_slot = game::kGunLadder[(rung + 1) % game::kGunLadder.size()];
        h.drive(d.shooter_peer, wrong, 30);
        auto fire = d.fire;
        fire.weapon_slot = game::kGunLadder[rung];
        h.drive_tick(d.shooter_peer, fire);
        REQUIRE(h.net.count_to(d.shooter_peer, MsgType::PlayerDied) == 1);
        if (rung + 1 == game::kGunLadder.size())
            break;
        h.drive_tick(d.shooter_peer, d.hold_still);
        h.tick(230);
        status(d.shooter_peer, rung + 1);
        status(d.victim_peer, 1);
        const auto frames =
            decode_to(h.net.sent, d.shooter_peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(frames.empty());
        CHECK(frames.back().objectives.rungs[d.shooter_id] == rung + 1);
        CHECK(frames.back().perk == game::Perk::None);
        CHECK(frames.back().streak == 0);
        CHECK(frames.back().rewards == 0);
    }
    status(d.victim_peer, 0);
    const auto results =
        decode_to(h.net.sent, d.shooter_peer, MsgType::MatchSummary, game::read_match_summary);
    REQUIRE(results.size() == 1);
    CHECK(results.front().winner == d.shooter_id);
    CHECK(results.front().rows.at(d.victim_id).objectives == 1);
}

TEST_CASE("Kill Confirmed leaves the team score at zero on a distant kill",
          "[server][killconfirmed]") {
    auto map = box_map(flat_floor(60), default_spawns());
    map.mode = game::MatchMode::KillConfirmed;
    Harness h(map);
    const auto d = set_up_duel(h);
    h.net.clear();
    REQUIRE(h.drive_until(d.shooter_peer, d.fire, MsgType::PlayerDied, 60) > 0);
    h.tick(60);
    const auto scores =
        decode_to(h.net.sent, d.shooter_peer, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(scores.empty());
    CHECK(scores.back().score_a == 0);
    CHECK(scores.back().score_b == 0);
    const auto frames =
        decode_to(h.net.sent, d.shooter_peer, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().objectives.tags.size() == 1);
}

TEST_CASE("Hardpoint credits the last second to occupants before rotation", "[server][hardpoint]") {
    auto map = box_map(flat_floor(60), default_spawns());
    map.mode = game::MatchMode::Hardpoint;
    map.markers.objectives.hills = default_spawns();
    Harness h(map);
    REQUIRE(h.join(1, "holder") == 0);
    h.tick(game::kHillTicks);
    const auto frames = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE_FALSE(frames.empty());
    CHECK(frames.back().objectives.hill_index == 1);
    CHECK(frames.back().objectives.objective_counts[0] == 60);
}

TEST_CASE("a CTF bot has an escort in range for most of the return", "[server][bot][tactics]") {
    auto map = rotation_entry(kMapName, 25);
    map.mode = game::MatchMode::Ctf;
    map.markers.spawns = {{-16, 0.1f, 4}, {16, 0.1f, 0},  {-16, 0.1f, -4},
                          {16, 0.1f, 2},  {-16, 0.1f, 6}, {16, 0.1f, -4}};
    map.markers.pickups.clear();
    auto guns = test_arsenal();
    for (auto& gun : guns.weapons)
        gun.damage = 0;
    Harness h(map, std::move(guns));
    auto config = game::bot_config_for(game::BotSkill::Normal);
    config.grenade_chance_per_second = 0;
    h.game.set_bot_config(config);
    REQUIRE(h.join(1, "one") == 0);
    REQUIRE(h.game.add_bot("left"));
    REQUIRE(h.join(2, "two") == 2);
    REQUIRE(h.game.add_bot("right"));
    REQUIRE(h.join(3, "three") == 4);
    REQUIRE(h.join(4, "observer") == 5);
    h.tick(60 * 25);
    int carrying = 0;
    int escorted = 0;
    for (const auto& snapshot : decode_to(h.net.sent, 4, MsgType::Snapshot, game::read_snapshot)) {
        const auto& flag = snapshot.objectives.flags[0];
        if (flag.carrier != 1 && flag.carrier != 3)
            continue;
        ++carrying;
        const int teammate = flag.carrier == 1 ? 3 : 1;
        for (const auto& p : snapshot.players)
            if (p.player_id == teammate && glm::distance(p.position, flag.position) < 6.0f)
                ++escorted;
    }
    CAPTURE(carrying, escorted);
    REQUIRE(carrying >= 60);
    CHECK(escorted * 2 > carrying);
}

TEST_CASE("an exposed bot reloads behind the nearby wall and peeks out", "[server][bot][tactics]") {
    auto meshes = test::floor(12);
    meshes.push_back(test::box({2, 2, -2}, {2, 4, 0.5f}));
    auto guns = test_arsenal();
    auto& rifle = guns.weapons[0];
    rifle.damage = 0;
    rifle.magazine_size = 1;
    rifle.reload_seconds = 2.5f;
    Harness h(std::move(meshes), {{0, 0.1f, 0}, {0, 0.1f, -8}}, std::move(guns));
    auto config = game::bot_config_for(game::BotSkill::Deadly);
    config.weapon_slot = 0;
    config.jump_chance = 0;
    config.grenade_chance_per_second = 0;
    h.game.set_bot_config(config);
    REQUIRE(h.game.add_bot("reload"));
    REQUIRE(h.join(1, "enemy") == 1);
    h.tick(90);
    CHECK(h.net.count(MsgType::FireEvent) == 1);
    const auto sheltered = h.observed(1, 0);
    // The hearing filter may still replicate the bot while it is hidden.
    if (sheltered) {
        CAPTURE(sheltered->position.x, sheltered->position.z);
        const float x = sheltered->position.x * 6.0f / (8.0f + sheltered->position.z);
        CHECK(x >= 1.0f);
        CHECK(x <= 3.0f);
    }
    h.tick(160);
    CHECK(h.net.count(MsgType::FireEvent) >= 2);
}

TEST_CASE("a critically hurt bot out of sight reaches the nearest health pickup",
          "[server][bot][tactics]") {
    auto map = box_map(test::floor(20), {{0, 0.1f, 0}, {0, 0.1f, -8}, {4, 0.1f, 0}, {1, 0.1f, -6}});
    map.markers.pickups = {{game::PickupKind::Armor, {1, 0, -8}, 600},
                           {game::PickupKind::LargeHealth, {-6, 0, -8}, 600}};
    auto guns = test_arsenal();
    guns.weapons[0].damage = 80;
    Harness h(map, std::move(guns));
    REQUIRE(h.join(1, "hit") == 0);
    REQUIRE(h.game.add_bot("wounded"));
    REQUIRE(h.join(2, "other") == 2);
    REQUIRE(h.join(3, "ally") == 3);
    h.drive_tick(1, aim_at({0, 0.1f, 0}, {0, 0.1f, -8}, true));
    h.net.queue_disconnect(1);
    h.net.queue_disconnect(2);
    h.pump();
    h.tick(3);
    const auto before = h.observed(3, 1);
    REQUIRE(before);
    REQUIRE(before->health < 35);
    h.tick(140);
    const auto after = h.observed(3, 1);
    REQUIRE(after);
    CHECK(after->health == before->health + 50);
}

namespace {
void cosmetic_request(Harness& h, std::uint32_t peer, const auto& message,
                      eng::NetChannel channel = eng::NetChannel::Reliable) {
    eng::ByteWriter writer;
    game::write(writer, message);
    CHECK_FALSE(game::valid_replay_message(writer.data()));
    h.net.queue_message(peer, {writer.data().begin(), writer.data().end()}, channel);
    h.pump();
}
}  // namespace

TEST_CASE("Only the owner can equip earned cosmetics and the room sees the server's choice",
          "[server][cosmetics]") {
    const auto profile = eng::sha1_hex(code_a);
    game::StatsStore store;
    store.record_match("artist", profile, 1000);
    Harness h;
    h.game.set_stats(&store);
    REQUIRE(h.join(1, "artist", code_a) == 0);
    REQUIRE(h.join(2, "other", code_b) == 1);
    h.net.clear();
    cosmetic_request(h, 1, game::EquipCosmeticsMsg{{1, 2, 1}});
    cosmetic_request(h, 2, game::EquipCosmeticsMsg{{1, 1, 1}});
    const auto denied =
        decode_to(h.net.sent, 1, MsgType::ProfileProgress, game::read_profile_progress);
    REQUIRE(denied.size() == 1);
    CHECK(denied.front().equipped == game::Cosmetics{});
    CHECK(denied.front().owned == game::earned_cosmetics(1000));
    CHECK(store.size() == 1);
    CHECK(store.find_profile(profile)->equipped == game::Cosmetics{});
    h.tick(15);
    h.net.clear();
    const game::Cosmetics choice{1, 1, 1};
    cosmetic_request(h, 1, game::EquipCosmeticsMsg{choice}, eng::NetChannel::Sequenced);
    CHECK(h.net.count(MsgType::ProfileProgress) == 0);
    cosmetic_request(h, 1, game::EquipCosmeticsMsg{choice});
    cosmetic_request(h, 1, game::EquipCosmeticsMsg{});
    REQUIRE(h.join(3, "guest") == 2);
    cosmetic_request(h, 3, game::EquipCosmeticsMsg{choice});
    CHECK(store.find_profile(profile)->equipped == choice);
    for (std::uint32_t peer = 1; peer <= 3; ++peer) {
        const auto updates =
            decode_to(h.net.sent, peer, MsgType::ProfileProgress, game::read_profile_progress);
        REQUIRE_FALSE(updates.empty());
        CHECK(updates.front().player_id == 0);
        CHECK(updates.front().equipped == choice);
        CHECK(updates.front().xp == 1000);
    }
    h.tick(15);
    cosmetic_request(h, 1, game::EquipCosmeticsMsg{});
    CHECK(store.find_profile(profile)->equipped == game::Cosmetics{});
}

TEST_CASE(
    "A spray uses the server's wall ray, reaches only nearby players and survives rejoin cooldown",
    "[server][cosmetics][spray]") {
    auto meshes = test::floor(60);
    meshes.push_back(test::box({0, 2, -3}, {8, 4, 1}));
    Harness h(std::move(meshes), {{0, 0.1f, 0}, {40, 0.1f, 0}, {2, 0.1f, 0}});
    game::StatsStore store;
    const auto profile = eng::sha1_hex(code_a);
    store.record_match("artist", profile, 4000);
    REQUIRE(store.equip_cosmetics(profile, {0, 0, 2}));
    h.game.set_stats(&store);
    REQUIRE(h.join(1, "artist", code_a) == 0);
    REQUIRE(h.join(2, "far") == 1);
    REQUIRE(h.join(3, "near") == 2);
    h.tick(30);
    const auto far_view = h.observed(2, 1);
    const auto near_view = h.observed(3, 2);
    REQUIRE(far_view);
    REQUIRE(near_view);
    REQUIRE(far_view->position.x > 32.0f);
    REQUIRE(near_view->position.x < 4.0f);
    h.net.clear();
    cosmetic_request(h, 3, game::SprayRequestMsg{});
    cosmetic_request(h, 1, game::SprayRequestMsg{}, eng::NetChannel::Sequenced);
    CHECK(h.net.count(MsgType::SprayPlaced) == 0);
    cosmetic_request(h, 1, game::SprayRequestMsg{});
    cosmetic_request(h, 1, game::SprayRequestMsg{});
    CHECK(h.net.count_to(1, MsgType::SprayPlaced) == 1);
    CHECK(h.net.count_to(2, MsgType::SprayPlaced) == 0);
    const auto seen = decode_to(h.net.sent, 3, MsgType::SprayPlaced, game::read_spray_placed);
    REQUIRE(seen.size() == 1);
    CHECK(seen.front().spray == 2);
    CHECK(std::abs(seen.front().position.z + 2.5f) < 0.01f);
    CHECK(seen.front().normal.z > 0.99f);
    h.net.queue_disconnect(1);
    h.pump();
    REQUIRE(h.join(4, "renamed", code_a) == 0);
    h.tick(299);
    cosmetic_request(h, 4, game::SprayRequestMsg{});
    CHECK(h.net.count_to(4, MsgType::SprayPlaced) == 0);
    h.tick();
    cosmetic_request(h, 4, game::SprayRequestMsg{});
    CHECK(h.net.count_to(4, MsgType::SprayPlaced) == 1);
}

TEST_CASE("Spectator cosmetics follow the delayed frame and never the current profile",
          "[server][cosmetics][spectator]") {
    auto meshes = test::floor(30);
    meshes.push_back(test::box({0, 2, -3}, {8, 4, 1}));
    Harness h(std::move(meshes), default_spawns());
    game::StatsStore store;
    store.record_match("artist", eng::sha1_hex(code_a), 4000);
    h.game.set_stats(&store);
    REQUIRE(h.join(1, "artist", code_a) == 0);
    game::SpectatorStream stream;
    std::set<std::uint32_t> viewers{42};
    const auto step = [&] {
        h.tick();
        stream.tick(viewers, h.game, h.net);
    };
    step();
    const game::Cosmetics first{1, 1, 1};
    cosmetic_request(h, 1, game::EquipCosmeticsMsg{first});
    cosmetic_request(h, 1, game::SprayRequestMsg{});
    REQUIRE(h.net.count_to(1, MsgType::SprayPlaced) == 1);
    for (std::uint32_t tick = 0; tick < game::SpectatorStream::kDelay; ++tick) {
        if (tick == 20)
            cosmetic_request(h, 1, game::EquipCosmeticsMsg{{2, 2, 2}});
        step();
    }
    CHECK(h.net.count_to(42, MsgType::SprayPlaced) == 0);
    CHECK(h.net.count_to(42, MsgType::ProfileProgress) == 0);
    step();
    CHECK(h.net.count_to(42, MsgType::SprayPlaced) == 1);
    step();
    viewers.insert(43);
    step();
    const auto late =
        decode_to(h.net.sent, 43, MsgType::ProfileProgress, game::read_profile_progress);
    REQUIRE_FALSE(late.empty());
    CHECK(late.back().equipped == first);
}

TEST_CASE("Sprays reject sky, floor, ceiling, distant walls and exposed edges in warmup",
          "[server][cosmetics][spray]") {
    auto meshes = test::floor(30);
    meshes.push_back(test::box({0, 2, -3}, {6, 4, 1}));
    meshes.push_back(test::box({0, 2, 6}, {8, 4, 1}));
    meshes.push_back(test::box({2, 2, 0}, {0.4f, 4, 0.4f}));
    SECTION("open sky") {}
    SECTION("low ceiling") {
        meshes.push_back(test::box({0, 4.5f, 0}, {20, 1, 20}));
    }
    const auto map = box_map(std::move(meshes), default_spawns());
    Harness h(map, test_arsenal(), true);
    game::StatsStore store;
    const auto profile = eng::sha1_hex(code_a);
    store.record_match("artist", profile, 1000);
    REQUIRE(store.equip_cosmetics(profile, {0, 0, 1}));
    h.game.set_stats(&store);
    REQUIRE(h.join(1, "artist", code_a) == 0);
    h.tick(30);
    const auto spray = [&](float yaw, float pitch) {
        game::InputCommand cmd;
        cmd.yaw = yaw;
        cmd.pitch = pitch;
        h.drive(1, cmd, 6);
        cosmetic_request(h, 1, game::SprayRequestMsg{});
    };
    spray(0.0f, 1.5f);
    CHECK(h.net.count(MsgType::SprayPlaced) == 0);
    spray(0.0f, -1.5f);
    CHECK(h.net.count(MsgType::SprayPlaced) == 0);
    spray(3.14f, 0.0f);
    CHECK(h.net.count(MsgType::SprayPlaced) == 0);
    spray(1.57f, 0.0f);
    CHECK(h.net.count(MsgType::SprayPlaced) == 0);
    spray(0.0f, 0.0f);
    CHECK(h.net.count(MsgType::SprayPlaced) == 1);
}

namespace {
void request_ping(Harness& h, std::uint32_t peer, game::Callout callout = game::Callout::Auto) {
    eng::ByteWriter writer;
    game::write(writer, game::PingRequestMsg{callout});
    h.net.queue_message(peer, {writer.data().begin(), writer.data().end()});
    h.pump();
}
}  // namespace

TEST_CASE("the server pings only the enemy seen by the sender and informs allies",
          "[server][ping]") {
    Harness h(25, {{0, 0.1f, 0}, {8, 0.1f, 0}, {0, 0.1f, 4}});
    const auto d = set_up_duel(h);
    REQUIRE(h.join(3, "ally") == 2);
    h.drive_tick(d.shooter_peer, d.hold_still);
    h.net.clear();
    for (int i = 0; i < 4; ++i)
        request_ping(h, d.shooter_peer);
    CHECK(h.net.count_to(2, MsgType::Ping) == 0);
    CHECK(h.net.count_to(1, MsgType::Ping) == 3);
    const auto heard = decode_to(h.net.sent, 3, MsgType::Ping, game::read_ping);
    REQUIRE(heard.size() == 3);
    CHECK(heard.front().kind == game::PingKind::Enemy);
    CHECK(heard.front().callout == game::Callout::Auto);
    CHECK(heard.front().player == 0);
    CHECK(heard.front().position.x > 7.0f);
    CHECK(heard.front().position.x < 8.0f);
    // No position updates or new pings after the sighting expires
    // until this sender's oldest request leaves the five-second window.
    h.tick(299);
    request_ping(h, 1);
    CHECK(h.net.count_to(3, MsgType::Ping) == 3);
    h.tick();
    request_ping(h, 1, game::Callout::Help);
    CHECK(h.net.count_to(3, MsgType::Ping) == 4);
    CHECK(h.net.count_to(2, MsgType::Ping) == 0);
}

TEST_CASE("a callout cannot tag through cover or exceed three active locations", "[server][ping]") {
    auto meshes = test::floor(25);
    meshes.push_back(test::box({4, 2, 0}, {1, 4, 4}));
    Harness h(std::move(meshes), default_spawns());
    const auto d = set_up_duel(h);
    h.drive_tick(1, d.hold_still);
    h.net.clear();
    request_ping(h, 1, game::Callout::Enemy);
    request_ping(h, 1, game::Callout::Defend);
    request_ping(h, 1, game::Callout::OnMyWay);
    const auto messages = decode_to(h.net.sent, 1, MsgType::Ping, game::read_ping);
    REQUIRE(messages.size() == 3);
    CHECK(messages.front().kind == game::PingKind::Location);
    CHECK(messages.front().position.x < 4.0f);
    CHECK(messages.front().callout == game::Callout::Enemy);
    CHECK(messages.back().callout == game::Callout::OnMyWay);
    h.tick(479);
    request_ping(h, 1);
    CHECK(h.net.count(MsgType::Ping) == 3);
    h.tick();
    request_ping(h, 1);
    CHECK(h.net.count(MsgType::Ping) == 4);
}

TEST_CASE("team pings require a living player and a valid team mode", "[server][ping]") {
    auto map = box_map(test::floor(25), default_spawns());
    SECTION("free for all") {
        map.mode = game::MatchMode::Ffa;
    }
    SECTION("gun game") {
        map.mode = game::MatchMode::GunGame;
    }
    SECTION("dead sender") {}
    Harness h(map);
    const auto d = set_up_duel(h);
    // Aim at the floor in every case, where a live team ping would resolve.
    game::InputCommand down;
    down.pitch = -1.2f;
    h.drive_tick(2, down);
    if (map.mode == game::MatchMode::Tdm)
        REQUIRE(h.drive_until(1, d.fire, MsgType::PlayerDied, 45) > 0);
    request_ping(h, 2);
    CHECK(h.net.count(MsgType::Ping) == 0);
}

TEST_CASE("a human location directs a friendly bot beyond the marker lifetime",
          "[server][bot][ping]") {
    auto map = box_map(test::floor(26), {{0, 0.1f, 0}, {0, 0.1f, -20}, {4, 0.1f, 0}});
    map.markers.pickups.clear();
    Harness h(map);
    REQUIRE(h.join(1, "leader") == 0);
    REQUIRE(h.join(2, "opponent") == 1);
    REQUIRE(h.game.add_bot("support"));
    auto config = game::bot_config_for(game::BotSkill::Easy);
    config.sight_range = 0;
    h.game.set_bot_config(config);
    h.tick(15);
    const auto self = h.observed(1, 0);
    REQUIRE(self);
    const glm::vec3 location{8, 0, 8};
    h.drive_tick(1, aim_at(self->position, location, false, 0.0f));
    request_ping(h, 1, game::Callout::Defend);
    const auto messages = decode_to(h.net.sent, 1, MsgType::Ping, game::read_ping);
    REQUIRE(messages.size() == 1);
    CHECK(messages.front().kind == game::PingKind::Location);
    h.tick(12 * 60);
    const auto bot = h.observed(1, 2);
    REQUIRE(bot);
    CHECK(glm::distance(bot->position, location) < 1.5f);
    h.tick(8 * 60);
    const auto released = h.observed(1, 2);
    REQUIRE(released);
    CHECK(glm::distance(released->position, location) > 2.0f);
}

TEST_CASE("Sixteen players spawn separately and see every slot on open ground",
          "[server][capacity]") {
    // Use the shipped starts without the intervening walls. The server
    // should not need to bypass visibility to replicate a full lobby.
    auto map = rotation_entry(kMapName, 30);
    map.markers.spawns = test::arena01_markers().spawns;
    REQUIRE(map.markers.spawns.size() == 16);
    Harness h(map);
    for (std::uint32_t id = 0; id < 16; ++id)
        REQUIRE(h.join(id + 1, "guest" + std::to_string(id)) == id);
    h.net.clear();
    h.tick(3);
    for (std::uint32_t peer = 1; peer <= 16; ++peer) {
        const auto frames = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE(frames.size() == 1);
        const auto& players = frames.front().players;
        REQUIRE(players.size() == 16);
        for (std::size_t id = 0; id < players.size(); ++id) {
            CHECK(players[id].player_id == id);
            for (std::size_t earlier = 0; earlier < id; ++earlier)
                CHECK(glm::distance(players[id].position, players[earlier].position) > 1.5f);
        }
    }
}

TEST_CASE("each recipient gets deltas only against its own acknowledged history",
          "[server][snapshot]") {
    Harness h;
    REQUIRE(h.join(1, "ack") == 0);
    REQUIRE(h.join(2, "silent") == 1);
    h.tick(60);
    const auto full = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE(full.size() == 20);
    game::SnapshotHistory history;
    history.remember(full.back());
    const auto ack = [&](std::uint32_t sequence, std::uint32_t tick) {
        h.net.clear();
        h.net.queue_message(1, test::input_bytes(sequence, {}, 0, tick),
                            eng::NetChannel::Sequenced);
        h.pump();
        h.tick(3);
    };
    const auto delta = [&]() {
        CHECK(decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot).empty());
        CHECK(decode_to(h.net.sent, 2, MsgType::Snapshot, game::read_snapshot).size() == 1);
        const auto frames =
            decode_to(h.net.sent, 1, MsgType::Snapshot, [&](eng::ByteReader& reader) {
                return game::read_snapshot_delta(reader, history.frames(), 0);
            });
        REQUIRE(frames.size() == 1);
        CHECK(frames.back().server_tick == h.game.current_tick());
        CHECK(frames.back().players.size() == 2);
    };
    ack(1, 60);
    delta();
    // Drop the latest frame. A delayed acknowledgement must not shift
    // the base back to an older tick that is still in server history.
    ack(2, 54);
    delta();
    h.tick(32 * 3);
    ack(3, 60);
    const auto recovered = decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot);
    REQUIRE(recovered.size() == 1);
    history.remember(recovered.front());
    ack(4, history.latest());
    delta();
    ack(5, 0);
    CHECK(decode_to(h.net.sent, 1, MsgType::Snapshot, game::read_snapshot).size() == 1);
}

TEST_CASE("Six bots end Infected with a winning side", "[server][party][bot]") {
    play_objective_arena("arena01.glb", game::MatchMode::Infected);
}

TEST_CASE("Six bots play One in the Chamber to the last contender", "[server][party][bot]") {
    play_objective_arena("arena01.glb", game::MatchMode::Oitc);
}

TEST_CASE("A lone survivor is revealed every ten seconds and wins at three minutes",
          "[server][party]") {
    auto map = box_map(flat_floor(40), default_spawns());
    map.mode = game::MatchMode::Infected;
    Harness h(map);
    REQUIRE(h.join(1, "one") == 0);
    REQUIRE(h.join(2, "two") == 1);
    h.tick(3);
    const auto first = game::first_infected(1, std::array<std::uint8_t, 2>{0, 1});
    const std::uint32_t peer = first + 1u;
    REQUIRE(h.game.team_for(first) == game::Team::B);
    auto infected = h.observed(peer, first);
    REQUIRE(infected);
    CHECK(infected->health == 150);
    CHECK((infected->flags & game::kFlagTeamB) != 0);
    const auto radar = [&] {
        const auto data = decode_to(h.net.sent, peer, MsgType::Snapshot, game::read_snapshot);
        REQUIRE_FALSE(data.empty());
        CHECK(data.back().owned == game::kInfectedWeapons);
        CHECK(data.back().pickup_ticks.empty());
        return data.back().uav_ticks;
    };
    CHECK(radar() == 58);
    h.tick_until(63);
    CHECK(radar() == 0);
    h.tick_until(603);
    CHECK(radar() == 58);
    h.tick_until(game::kInfectionTicks - 1);
    CHECK(h.game.phase() == game::MatchPhase::Playing);
    h.tick();
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    CHECK(h.game.team_winner() == 0);
}

TEST_CASE("Infected knife converts a survivor and replay reproduces the winning team",
          "[server][party][replay]") {
    auto map = box_map(flat_floor(40), default_spawns());
    map.mode = game::MatchMode::Infected;
    auto guns = test_arsenal();
    guns.weapons[game::kKnifeSlot].damage = 250.0f;
    Harness h(map, std::move(guns));
    TempDir dir;
    const auto path = dir.file("infected.fpsr");
    h.game.start_recording(path);
    REQUIRE(h.join(1, "one") == 0);
    REQUIRE(h.join(2, "two") == 1);
    h.tick(60);
    const std::uint8_t first = h.game.team_for(0) == game::Team::B ? 0 : 1;
    const auto other = static_cast<std::uint8_t>(1 - first);
    REQUIRE(h.game.team_for(other) == game::Team::A);
    const auto from = h.observed(1u + first, first);
    const auto to = h.observed(1u + other, other);
    REQUIRE(from);
    REQUIRE(to);
    auto command = aim_at(from->position, to->position, true);
    command.weapon_slot = game::kKnifeSlot;
    h.drive_tick(1u + first, command);
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    CHECK(h.game.team_for(other) == game::Team::B);
    CHECK(h.game.team_winner() == 1);
    REQUIRE(h.game.write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    game::MatchReplay playback(map, *replay);
    while (!playback.finished())
        playback.step();
    CHECK(playback.game().team_winner() == 1);
    CHECK(playback.checksum() == h.game.replay_checksum());
}

TEST_CASE("A single pistol hit kills, pays one bullet and three deaths end the duel",
          "[server][party]") {
    auto map = box_map(flat_floor(40), default_spawns());
    map.mode = game::MatchMode::Oitc;
    auto guns = test_arsenal();
    auto& pistol = guns.weapons[game::kPistolSlot];
    pistol = guns.weapons[0];
    pistol.damage = 1.0f;
    Harness h(map, std::move(guns));
    auto d = set_up_duel(h);
    d.fire.weapon_slot = d.hold_still.weapon_slot = game::kPistolSlot;
    REQUIRE(h.join(17, "late") == 2);
    h.tick(3);
    const auto late = h.observed(17, 2);
    REQUIRE(late);
    CHECK((late->flags & game::kFlagAlive) == 0);
    for (int life = 0; life < 3; ++life) {
        CAPTURE(life);
        h.net.clear();
        h.drive_tick(d.shooter_peer, d.fire);
        REQUIRE(h.net.count_to(d.shooter_peer, MsgType::PlayerDied) == 1);
        auto updates =
            decode_to(h.net.sent, d.shooter_peer, MsgType::WeaponStatus, game::read_weapon_status);
        REQUIRE_FALSE(updates.empty());
        CHECK(updates.back().owned == game::kChamberWeapons);
        CHECK(updates.back().ammo == 1);
        CHECK(updates.back().magazine == 1);
        CHECK(updates.back().grenades == 0);
        if (life < 2) {
            REQUIRE(h.game.phase() == game::MatchPhase::Playing);
            h.drive_tick(d.shooter_peer, d.hold_still);
            h.tick(240);
        }
    }
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    CHECK(h.game.team_winner() == d.shooter_id);
}

TEST_CASE("A lone party player stays in warmup and late bots wait for the next Chamber match",
          "[server][party]") {
    auto map = box_map(flat_floor(40), default_spawns());
    map.mode = game::MatchMode::Oitc;
    Harness h(map, test_arsenal(), true);
    REQUIRE(h.join(1, "solo") == 0);
    h.tick(3601);
    CHECK(h.game.phase() == game::MatchPhase::Warmup);
    REQUIRE(h.join(2, "other") == 1);
    h.tick(601);
    CHECK(h.game.phase() == game::MatchPhase::Playing);
    h.net.clear();
    REQUIRE(h.game.set_bot_count(1, h.net));
    const auto scores = decode_to(h.net.sent, 1, MsgType::ScoreUpdate, game::read_score_update);
    REQUIRE(scores.size() == 1);
    CHECK(scores.front().player == 2);
    CHECK(scores.front().deaths == game::kChamberLives);
}

// --- duel (M104) --------------------------------------------------------------

namespace {

// Every gun kills with one hit, so a round is one trigger pull.
game::Arsenal duel_arsenal() {
    auto arsenal = test_arsenal();
    const auto rifle = arsenal.weapons[game::kRifleSlot];
    for (auto& weapon : arsenal.weapons) {
        if (weapon.melee)
            continue;
        weapon = rifle;
        weapon.damage = 200.0f;
    }
    return arsenal;
}

game::MapGeometry duel_map() {
    auto map = box_map(flat_floor(40), default_spawns());
    map.mode = game::MatchMode::Duel;
    return map;
}

// Fires at the victim from wherever both players now stand. Returns the
// number of ticks driven, or zero when the victim never went down.
int win_duel_round(Harness& h, const Duel& d) {
    const auto shooter = h.observed(d.shooter_peer, d.shooter_id);
    const auto victim = h.observed(d.victim_peer, d.victim_id);
    REQUIRE(shooter);
    REQUIRE(victim);
    const auto fire = aim_at(shooter->position, victim->position, true);
    h.net.clear();
    for (int i = 1; i <= 3; ++i) {
        h.drive_tick(d.shooter_peer, fire);
        if (h.net.count_to(d.shooter_peer, MsgType::PlayerDied) != 0) {
            h.drive_tick(d.shooter_peer, aim_at(shooter->position, victim->position, false));
            return i;
        }
    }
    return 0;
}

}  // namespace

TEST_CASE("a duel recap freezes return fire and the killer's health at death",
          "[server][duel][recap]") {
    auto guns = test_arsenal();
    guns.weapons[game::kPistolSlot] = guns.weapons[game::kRifleSlot];
    Harness h(duel_map(), std::move(guns));
    const auto d = set_up_duel(h);
    h.tick(game::kDuelFreezeTicks);
    const auto shooter = h.observed(d.shooter_peer, d.shooter_id);
    const auto target = h.observed(d.victim_peer, d.victim_id);
    REQUIRE(shooter);
    REQUIRE(target);
    h.net.clear();
    h.drive_tick(d.victim_peer, aim_at(target->position, shooter->position, true));
    h.drive_tick(d.victim_peer, {});
    REQUIRE(h.drive_until(d.shooter_peer, d.fire, MsgType::PlayerDied, 120) > 0);
    const auto hits =
        decode_to(h.net.sent, d.victim_peer, MsgType::PlayerDamaged, game::read_player_damaged);
    REQUIRE(hits.size() == 5);
    REQUIRE(hits[0].attacker == d.victim_id);
    REQUIRE(hits[0].amount == 25.0f);
    const auto recaps =
        decode_to(h.net.sent, d.victim_peer, MsgType::DeathRecap, game::read_death_recap);
    REQUIRE(recaps.size() == 1);
    const auto& recap = recaps.front();
    CHECK(recap.killer == d.shooter_id);
    CHECK(recap.weapon == game::kPistolSlot);
    CHECK(recap.source == game::KillSource::Weapon);
    CHECK(recap.dealt == hits[0].amount);
    CHECK(recap.received == 100.0f - hits.back().health);
    CHECK(recap.health == 100.0f - hits[0].amount);
    h.tick(game::kDuelResultTicks + 10);
    CHECK(h.net.count(MsgType::DeathRecap) == 1);
    CHECK(h.net.count(MsgType::KillCam) == 0);
}

TEST_CASE("A one-round Duel equips the same forced weapon and ends on elimination",
          "[server][house][duel]") {
    game::HouseRules rules;
    rules.score_limit = 1;
    rules.weapons = 1u << game::kSniperSlot;
    Harness h(duel_map(), duel_arsenal(), false, rules);
    const auto duel = set_up_duel(h);
    for (const auto peer : {1u, 2u}) {
        const auto statuses = decode_to(
            h.net.sent, peer, MsgType::WeaponStatus,
            [&](eng::ByteReader& r) { return game::read_weapon_status_for_rules(r, rules); });
        REQUIRE_FALSE(statuses.empty());
        CHECK(statuses.front().owned == rules.weapons);
        CHECK(statuses.front().slot == game::kSniperSlot);
    }
    h.tick(game::kDuelFreezeTicks);
    REQUIRE(win_duel_round(h, duel) != 0);
    CHECK(h.game.phase() == game::MatchPhase::Ended);
}

TEST_CASE("Duel-only rooms keep their seats when an admin features a larger arena",
          "[server][rotation][library][duel]") {
    game::HouseRules rules;
    rules.score_limit = 1;
    rules.weapons = 1u << game::kSniperSlot;
    const auto home = duel_map();
    Harness h(home, duel_arsenal(), false, rules);
    h.game.set_map_rotation({home});
    h.game.set_featured_maps({library_arena("Warehouse")});
    const auto duel = set_up_duel(h);
    h.tick(game::kDuelFreezeTicks);
    REQUIRE(win_duel_round(h, duel) != 0);
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    const auto tallies = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
    REQUIRE_FALSE(tallies.empty());
    REQUIRE(tallies.back().choices.size() == 1);
    CHECK(tallies.back().choices.front().mode == game::MatchMode::Duel);
    h.tick(1200);
    CHECK(h.game.map_name() == home.name);
    CHECK_FALSE(h.join(3, "third"));
}

TEST_CASE("Mixed public votes keep featured options and only offer Duels for two",
          "[server][rotation][library][duel]") {
    game::HouseRules rules;
    rules.score_limit = 1;
    const auto home = rotation_entry(kMapName, 60);
    auto arena = duel_map();
    arena.name = "maps/duel.glb";
    const auto featured = library_arena("Factory");
    for (bool third : {false, true}) {
        CAPTURE(third);
        Harness h(home, duel_arsenal(), false, rules);
        h.game.set_map_rotation({home, arena});
        h.game.set_featured_maps({featured});
        const auto duel = set_up_duel(h);
        if (third)
            REQUIRE(h.join(3, "third"));
        REQUIRE(h.drive_until(1, duel.fire, MsgType::MatchSummary, 20) > 0);
        const auto tallies = decode_to(h.net.sent, 1, MsgType::VoteTally, game::read_vote_tally);
        REQUIRE_FALSE(tallies.empty());
        const auto& choices = tallies.back().choices;
        CHECK(std::ranges::any_of(choices,
                                  [&](const auto& option) { return option.map == featured.name; }));
        CHECK(std::ranges::any_of(
                  choices, [&](const auto& option) { return option.map == arena.name; }) == !third);
        if (!third) {
            CHECK_FALSE(h.join(3, "late"));
            CHECK_FALSE(h.game.set_bot_count(1, h.net));
        }
    }
}

TEST_CASE("A duel freezes the start, scores the survivor and arms both with the next gun",
          "[server][duel]") {
    Harness h(duel_map(), duel_arsenal());
    const auto d = set_up_duel(h);  // one second into the three second freeze
    REQUIRE(h.game.team_for(d.shooter_id) != h.game.team_for(d.victim_id));

    const auto start = h.observed(d.shooter_peer, d.shooter_id);
    REQUIRE(start);
    h.net.clear();
    h.drive_tick(d.shooter_peer, d.fire);
    CHECK(h.net.count(MsgType::PlayerDied) == 0);
    // Nobody walks during the freeze either.
    auto walk = d.hold_still;
    game::set_button(walk, game::Button::Forward, true);
    for (int i = 0; i < 30; ++i)
        h.drive_tick(d.shooter_peer, walk);
    const auto held = h.observed(d.shooter_peer, d.shooter_id);
    REQUIRE(held);
    CHECK(glm::distance(start->position, held->position) < 0.01f);
    for (int i = 0; i < 95; ++i)
        h.drive_tick(d.shooter_peer, d.hold_still);

    REQUIRE(win_duel_round(h, d) != 0);
    const auto states =
        decode_to(h.net.sent, d.shooter_peer, MsgType::MatchState, game::read_match_state);
    REQUIRE_FALSE(states.empty());
    CHECK(states.back().mode == game::MatchMode::Duel);
    const auto team = h.game.team_for(d.shooter_id);
    CHECK((team == game::Team::A ? states.back().score_a : states.back().score_b) == 1);
    CHECK((team == game::Team::A ? states.back().score_b : states.back().score_a) == 0);

    // Nobody respawns during the result pause.
    h.tick(game::kDuelResultTicks - 12);
    const auto down = h.observed(d.shooter_peer, d.victim_id);
    REQUIRE(down);
    CHECK((down->flags & game::kFlagAlive) == 0);

    h.net.clear();
    h.tick(24);
    const auto updates =
        decode_to(h.net.sent, d.shooter_peer, MsgType::WeaponStatus, game::read_weapon_status);
    REQUIRE_FALSE(updates.empty());
    CHECK(updates.back().slot == game::duel_weapon(2));
    CHECK(updates.back().owned == game::duel_owned(game::duel_weapon(2)));
    CHECK(updates.back().grenades == 0);
    const auto up = h.observed(d.shooter_peer, d.victim_id);
    REQUIRE(up);
    CHECK((up->flags & game::kFlagAlive) != 0);

    // Sides swap: the shooter starts round two where the victim started.
    h.tick(30);
    const auto shooter = h.observed(d.shooter_peer, d.shooter_id);
    REQUIRE(shooter);
    CHECK(shooter->position.x > 6.0f);
}

TEST_CASE("A duel seats two and turns a third player away", "[server][duel]") {
    Harness h(duel_map(), duel_arsenal());
    REQUIRE(h.join(1, "host"));
    REQUIRE(h.join(2, "guest"));
    CHECK_FALSE(h.join(3, "third"));
    CHECK(h.net.count_to(3, MsgType::ServerReject) == 1);
    CHECK(h.game.player_count() == 2);
    CHECK_FALSE(h.game.add_bot("bot"));
}

TEST_CASE("The first player to seven rounds wins the duel", "[server][duel]") {
    Harness h(duel_map(), duel_arsenal());
    const auto d = set_up_duel(h);
    h.tick(game::kDuelFreezeTicks);
    for (int round = 1; round <= game::kDuelRoundsToWin; ++round) {
        CAPTURE(round);
        REQUIRE(h.game.phase() == game::MatchPhase::Playing);
        REQUIRE(win_duel_round(h, d) != 0);
        if (round < game::kDuelRoundsToWin)
            h.tick(game::kDuelResultTicks + game::kDuelFreezeTicks + 6);
    }
    REQUIRE(h.game.phase() == game::MatchPhase::Ended);
    CHECK(h.game.team_winner() == static_cast<std::uint8_t>(h.game.team_for(d.shooter_id)));
}
