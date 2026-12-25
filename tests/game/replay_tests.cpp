#include "game/shared/map_geometry.h"
#include "game/shared/replay.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/net/byte_buffer.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/shared/player_class.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"
#include "game/shared/zombies.h"

namespace {

using Catch::Approx;

using Type = eng::NetEvent::Type;
using Channel = eng::NetChannel;

template <typename Message>
eng::NetEvent message(std::uint32_t peer, const Message& value,
                      Channel channel = Channel::Reliable) {
    eng::ByteWriter writer;
    game::write(writer, value);
    return {Type::Message, peer, channel, {writer.data().begin(), writer.data().end()}};
}

game::ReplayEvent input_event(std::uint32_t tick, const game::InputCommand& command) {
    return {tick, message(1, game::InputPacket{command.sequence, tick, tick, {command}},
                          Channel::Sequenced)};
}

game::InputCommand played_input(const game::ReplayEvent& entry) {
    eng::ByteReader reader{entry.event.data};
    REQUIRE(game::read_message_type(reader) == game::MessageType::Input);
    const auto packet = game::read_input_packet(reader);
    REQUIRE(packet);
    REQUIRE(packet->commands.size() == 1);
    return packet->commands.front();
}

game::Replay empty_replay() {
    game::Replay replay;
    replay.map_path = "maps/arena01.glb";
    replay.arsenal.weapons.resize(game::kMaxWeapons);
    return replay;
}

game::Replay small_replay() {
    auto replay = empty_replay();
    replay.mode = game::MatchMode::Ctf;
    replay.restarted = true;
    replay.start_tick = 100;
    replay.end_tick = 177;
    replay.next_spawn = 24;
    replay.checksum = 0x31af29ee;
    replay.bots = game::bot_config_for(game::BotSkill::Deadly);
    replay.bots.weapon_slot = game::kRocketSlot;
    replay.bots.route_waypoint_radius = 0.875f;
    auto& rocket = replay.arsenal.weapons[game::kRocketSlot];
    rocket.name = "rocket";
    rocket.rocket = true;
    rocket.automatic = false;
    rocket.magazine_size = 1;
    rocket.damage = 156.75f;
    rocket.fire_sound = "launcher.wav";
    replay.players = {
        {0,
         "alice",
         {1, 2, 3},
         false,
         1,
         game::Team::A,
         game::kDefaultClasses[1],
         5823,
         "00000000000000000000000000000001"},
        {3, "bot", {-4, 0.5f, 7.5f}, true, 0, game::Team::B, game::kDefaultClasses[2]}};
    game::InputCommand command;
    command.sequence = 5824;
    game::set_buy_item(command, game::BuyItem::Smoke);
    game::set_button(command, game::Button::Tactical, true);
    replay.events = {{100, {Type::Connected, 2, Channel::Reliable, {}}},
                     {100, message(2, game::ClientHello{"bob"})},
                     input_event(100, command),
                     {100, message(2, game::ClassChoiceMsg{game::kDefaultClasses[2]})},
                     {119, message(2, game::PingRequestMsg{game::Callout::Help})},
                     {138, message(2, game::VoteCastMsg{1})},
                     {144, {}, "reserve"},
                     {155, {}, "-"},
                     {177, {Type::Disconnected, 2, Channel::Reliable, {}}}};
    replay.events[7].event.peer = 4;
    replay.marks = {{130, true, 3}, {130, false, game::kNoPlayer}, {177, false, 0}};
    return replay;
}

TEST_CASE("Replay cover events are bounded and separate from pause controls",
          "[replay][breakables]") {
    auto replay = empty_replay();
    replay.end_tick = 101;
    replay.events = {{1, {}, {}, game::ReplayControl::BreakCover},
                     {100, {}, {}, game::ReplayControl::RestoreCover}};
    auto& slot = replay.events.front().event.peer;
    CHECK(game::encode_replay(replay).empty());
    slot = 65;
    CHECK(game::encode_replay(replay).empty());
    slot = 64;
    auto bytes = game::encode_replay(replay);
    auto copy = game::decode_replay(bytes);
    REQUIRE(copy);
    REQUIRE(copy->events.size() == 2);
    CHECK(copy->events.front().event.peer == 64);
    CHECK(copy->events.back().control == game::ReplayControl::RestoreCover);
    bytes.at(bytes.size() - 7) = 1;
    CHECK_FALSE(game::decode_replay(bytes));
}

TEST_CASE("Replays keep the starting door mask and ordered changes at both index limits",
          "[replay][doors]") {
    auto replay = empty_replay();
    replay.start_tick = 20;
    replay.end_tick = 40;
    replay.open_doors = 0x80000000u;
    replay.events = {{21, {}, {}, game::ReplayControl::OpenDoor},
                     {21, {}, {}, game::ReplayControl::CloseDoor}};
    replay.events.back().event.peer = 31;
    auto bytes = game::encode_replay(replay);
    const auto loaded = game::decode_replay(bytes);
    REQUIRE(loaded);
    CHECK(loaded->open_doors == replay.open_doors);
    REQUIRE(loaded->events.size() == 2);
    CHECK(loaded->events.front().control == game::ReplayControl::OpenDoor);
    CHECK(loaded->events.front().event.peer == 0);
    CHECK(loaded->events.back().control == game::ReplayControl::CloseDoor);
    CHECK(loaded->events.back().event.peer == 31);

    SECTION("index outside the bit mask") {
        replay.events.back().event.peer = 32;
        bytes.at(bytes.size() - 7) = 32;
    }
    SECTION("control above the last known code") {
        replay.events.back().control = static_cast<game::ReplayControl>(11);
        bytes.at(bytes.size() - 3) = 11;
    }
    SECTION("unexpected control payload") {
        replay.events.back().event.data.push_back(1);
        bytes.back() = 1;
    }
    CHECK(game::encode_replay(replay).empty());
    CHECK_FALSE(game::decode_replay(bytes));
}

TEST_CASE("timeouts preserve order, duration and overtime settings in replays",
          "[replay][competitive]") {
    auto replay = empty_replay();
    replay.mode = game::MatchMode::Search;
    replay.overtime = true;
    replay.end_tick = 4000;
    replay.events = {{8, {}, {}, game::ReplayControl::PauseA},
                     {75, {}, {}, game::ReplayControl::Resume},
                     {81, {}, {}, game::ReplayControl::PauseB}};
    const auto bytes = game::encode_replay(replay);
    const auto loaded = game::decode_replay(bytes);
    REQUIRE(loaded);
    REQUIRE(loaded->events.size() == 3);
    CHECK(loaded->overtime);
    CHECK(loaded->events.back().control == game::ReplayControl::PauseB);
    CHECK(loaded->events[1].tick == 75);
    auto damaged = bytes;
    damaged.back() = 1;
    CHECK_FALSE(game::decode_replay(damaged));
    damaged = bytes;
    damaged[damaged.size() - 3] = 7;
    CHECK_FALSE(game::decode_replay(damaged));
    replay.events[1].control = game::ReplayControl::PauseA;
    CHECK(game::encode_replay(replay).empty());
    replay.events[0].control = game::ReplayControl::Resume;
    CHECK(game::encode_replay(replay).empty());
}

TEST_CASE("a Zombies replay keeps its start round and crowd", "[replay][zombies]") {
    auto replay = empty_replay();
    replay.mode = game::MatchMode::Zombies;
    replay.rules.damage_scale = 1.5f;
    replay.zombie_round = 12;
    replay.zombie_crowd = 48;
    const auto loaded = game::decode_replay(game::encode_replay(replay));
    REQUIRE(loaded);
    CHECK(loaded->rules == replay.rules);
    CHECK(loaded->zombie_round == 12);
    CHECK(loaded->zombie_crowd == 48);
    replay.zombie_round = 0;
    CHECK(game::encode_replay(replay).empty());
    replay.zombie_round = 1000;
    CHECK(game::encode_replay(replay).empty());
    replay.zombie_round = 999;
    replay.zombie_crowd = 65;
    CHECK(game::encode_replay(replay).empty());
    // Other modes have no horde to start.
    replay.mode = game::MatchMode::Tdm;
    replay.zombie_round = 2;
    replay.zombie_crowd = 0;
    CHECK(game::encode_replay(replay).empty());
    replay.zombie_round = 1;
    replay.zombie_crowd = 1;
    CHECK(game::encode_replay(replay).empty());
    replay.zombie_crowd = 0;
    CHECK_FALSE(game::encode_replay(replay).empty());
}

TEST_CASE("full match setup, ordered events and timeline round-trip", "[replay]") {
    const auto original = small_replay();
    const auto bytes = game::encode_replay(original);
    const auto replay = game::decode_replay(bytes);
    REQUIRE(replay);
    CHECK(game::encode_replay(*replay) == bytes);
    CHECK(replay->map_path == original.map_path);
    CHECK(replay->mode == original.mode);
    CHECK(replay->restarted);
    CHECK(replay->start_tick == original.start_tick);
    CHECK(replay->end_tick == original.end_tick);
    CHECK(replay->next_spawn == original.next_spawn);
    CHECK(replay->checksum == original.checksum);
    CHECK(replay->bots.burst_seconds == original.bots.burst_seconds);
    CHECK(replay->bots.route_waypoint_radius == original.bots.route_waypoint_radius);
    CHECK(replay->bots.weapon_slot == game::kRocketSlot);
    REQUIRE(replay->arsenal.size() == game::kMaxWeapons);
    const auto& rocket = replay->arsenal.at(game::kRocketSlot);
    CHECK(rocket.rocket);
    CHECK_FALSE(rocket.automatic);
    CHECK(rocket.damage == 156.75f);
    CHECK(rocket.fire_sound == "launcher.wav");
    REQUIRE(replay->players.size() == 2);
    CHECK(replay->players[0].alias == original.players[0].alias);
    CHECK(replay->players[0].sequence == 5823);
    CHECK(replay->players[0].selected == game::kDefaultClasses[1]);
    CHECK(replay->players[1].spawn == original.players[1].spawn);
    CHECK(replay->players[1].team == game::Team::B);
    CHECK(replay->players[1].bot);
    REQUIRE(replay->events.size() == original.events.size());
    for (std::size_t i = 0; i < replay->events.size(); ++i) {
        const auto& a = original.events[i];
        const auto& b = replay->events[i];
        CHECK(a.tick == b.tick);
        CHECK(a.add_bot == b.add_bot);
        CHECK(a.event.type == b.event.type);
        CHECK(a.event.peer == b.event.peer);
        CHECK(a.event.channel == b.event.channel);
        CHECK(a.event.data == b.event.data);
    }
    const auto command = played_input(replay->events[2]);
    CHECK(game::buy_item(command) == game::BuyItem::Smoke);
    CHECK(game::has_button(command, game::Button::Tactical));
    REQUIRE(replay->marks.size() == 3);
    CHECK(replay->marks[0].kill);
    CHECK(replay->marks[1].player == game::kNoPlayer);
    CHECK(replay->marks[2].tick == replay->end_tick);
}

TEST_CASE("a recorded fitted rifle fires the same shots after playback", "[replay][attachments]") {
    using Part = game::Attachment;
    auto live = empty_replay();
    live.players.push_back({0, "recorder", {}, false, 1});
    live.players[0].selected.primary_parts = {Part::Scope2x, Part::Suppressor, Part::Foregrip,
                                              Part::Extended};
    live.end_tick = 330;
    for (std::uint32_t tick = 0; tick < live.end_tick; ++tick) {
        game::InputCommand input;
        input.sequence = tick + 1;
        game::set_button(input, game::Button::Fire, true);
        game::set_button(input, game::Button::Aim, tick < 150);
        live.events.push_back(input_event(tick, input));
    }
    const auto replay = game::decode_replay(game::encode_replay(live));
    REQUIRE(replay);
    REQUIRE(replay->players.size() == 1);
    REQUIRE(replay->events.size() == live.events.size());
    const auto load = [](const game::Replay& r) {
        return game::effective_arsenal(r.arsenal, r.players[0].selected);
    };
    const auto first = load(live);
    const auto second = load(*replay);
    REQUIRE(second.at(game::kRifleSlot).suppressed);
    game::Loadout a, b;
    game::reset_loadout(a, first);
    game::reset_loadout(b, second);
    const auto step = [](game::Loadout& state, const game::Arsenal& guns,
                         const game::InputCommand& input) {
        return game::update_loadout(state, guns, input.weapon_slot,
                                    game::has_button(input, game::Button::Fire), false,
                                    game::kTickSeconds, game::has_button(input, game::Button::Aim));
    };
    int shots = 0;
    for (std::size_t i = 0; i < live.events.size(); ++i) {
        CAPTURE(i);
        const auto expected = step(a, first, played_input(live.events[i]));
        const auto actual = step(b, second, played_input(replay->events[i]));
        if (actual.fired)
            ++shots;
        CHECK(expected.fired == actual.fired);
        CHECK(a.weapons[0].ammo == b.weapons[0].ammo);
        CHECK(a.ads_fraction == b.ads_fraction);
        CHECK(a.recoil.pitch == b.recoil.pitch);
        CHECK(a.recoil.yaw == b.recoil.yaw);
    }
    CHECK(shots == 45);
    live.arsenal = first;
    CHECK(game::encode_replay(live).empty());
}

TEST_CASE("a replay preserves gun builds on the roster and later class changes",
          "[replay][attachments]") {
    using Part = game::Attachment;
    auto original = small_replay();
    auto& choice = original.players[0].selected;
    choice.primary_parts = {Part::Scope2x, Part::Suppressor, Part::Foregrip, Part::Extended};
    choice.secondary_parts = {Part::RedDot, Part::Compensator};
    original.events[1].event = message(2, game::ClientHello{"bob", {}, false, {}, choice});
    auto replacement = choice;
    replacement.primary_parts.optic = Part::RedDot;
    original.events[3].event = message(2, game::ClassChoiceMsg{replacement});
    const auto bytes = game::encode_replay(original);
    const auto replay = game::decode_replay(bytes);
    REQUIRE(replay);
    REQUIRE(replay->players.size() == 2);
    CHECK(replay->players[0].selected == choice);
    REQUIRE(replay->events.size() == original.events.size());
    for (const auto i : {1u, 3u})
        CHECK(replay->events[i].event.data == original.events[i].event.data);
    CHECK(game::encode_replay(*replay) == bytes);
    choice.primary_parts.optic = Part::Suppressor;
    CHECK(game::encode_replay(original).empty());
}

TEST_CASE("a truncated replay is rejected at every length", "[replay]") {
    const std::vector<std::uint8_t> bytes = game::encode_replay(small_replay());
    REQUIRE(bytes.size() > 8);

    // Every proper prefix must fail. A decoder that accepts one of these is
    // reading past the buffer or inventing data.
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        const std::span<const std::uint8_t> prefix{bytes.data(), length};
        INFO("prefix length " << length);
        CHECK_FALSE(game::decode_replay(prefix).has_value());
    }
    CHECK(game::decode_replay(bytes).has_value());
}

TEST_CASE("a replay with trailing bytes is rejected", "[replay]") {
    std::vector<std::uint8_t> bytes = game::encode_replay(small_replay());
    bytes.push_back(0x42);
    CHECK_FALSE(game::decode_replay(bytes).has_value());
}

TEST_CASE("bad magic, movement-only files and a different protocol are rejected", "[replay]") {
    auto bytes = game::encode_replay(small_replay());
    REQUIRE(bytes.size() > 8);
    SECTION("magic") {
        bytes[0] = 'X';
    }
    SECTION("old version") {
        bytes[4] = 5;
    }
    SECTION("future version") {
        ++bytes[4];
    }
    SECTION("wrong protocol") {
        ++bytes[6];
    }
    CHECK_FALSE(game::decode_replay(bytes));
}

TEST_CASE("replays preserve house rules and refuse an invalid setup", "[replay][rules]") {
    auto replay = small_replay();
    replay.rules = {120, 4, 0.5f, 1.5f, 2.0f, 1.25f, 0.75f, 8, true, false, false, true};
    const auto bytes = game::encode_replay(replay);
    const auto decoded = game::decode_replay(bytes);
    REQUIRE(decoded);
    CHECK(decoded->rules == replay.rules);
    replay.rules.weapons = 0;
    CHECK(game::encode_replay(replay).empty());
    replay.rules.weapons = 128;
    replay.arsenal.weapons.resize(1);
    CHECK(game::encode_replay(replay).empty());
    auto old = bytes;
    old[4] = 9;
    CHECK_FALSE(game::decode_replay(old));
}

TEST_CASE("Zombies replay seats obey the live squad limits", "[replay][zombies][seats]") {
    auto replay = empty_replay();
    replay.mode = game::MatchMode::Zombies;
    for (std::uint8_t id = 0; id < game::kMaxZombiePlayers; ++id) {
        game::ReplayPlayer seat;
        seat.id = id;
        seat.name = "ally";
        seat.bot = id < game::kMaxZombieBots;
        seat.peer = seat.bot ? 0u : id + 1u;
        replay.players.push_back(seat);
    }
    REQUIRE(game::decode_replay(game::encode_replay(replay)));
    SECTION("an extra survivor") {
        auto extra = replay.players.back();
        ++extra.id;
        ++extra.peer;
        replay.players.push_back(extra);
    }
    SECTION("an extra bot") {
        replay.players.back().bot = true;
        replay.players.back().peer = 0;
    }
    SECTION("an opponent") {
        replay.players.back().team = game::Team::B;
    }
    CHECK(game::encode_replay(replay).empty());
    replay.mode = game::MatchMode::Tdm;
    auto bytes = game::encode_replay(replay);
    const auto mode = 9 + replay.map_path.size();
    REQUIRE(bytes.size() > mode);
    bytes[mode] = static_cast<std::uint8_t>(game::MatchMode::Zombies);
    CHECK_FALSE(game::decode_replay(bytes));
}

TEST_CASE("a corrupt setup or oversized event count fails before playback", "[replay]") {
    auto bytes = game::encode_replay(empty_replay());
    const auto mode = 9 + empty_replay().map_path.size();
    REQUIRE(bytes.size() > mode + 26);
    SECTION("path escapes asset root") {
        bytes[9] = '.';
        bytes[10] = '.';
        bytes[11] = '/';
    }
    SECTION("bad mode") {
        bytes[mode] = 255;
    }
    SECTION("bad warmup") {
        bytes[mode + 1] = 2;
    }
    SECTION("bad restart flag") {
        bytes[mode + 2] = 2;
    }
    SECTION("more than two hours") {
        bytes[mode + 10] = 1;
    }
    SECTION("invalid Zombies start round") {
        bytes[mode] = static_cast<std::uint8_t>(game::MatchMode::Zombies);
        bytes[mode + 19] = 0;
    }
    SECTION("oversized Zombies crowd") {
        bytes[mode] = static_cast<std::uint8_t>(game::MatchMode::Zombies);
        bytes[mode + 21] = game::kMaxZombieCrowd + 1u;
    }
    SECTION("no weapons") {
        bytes[mode + 26] = 0;
    }
    SECTION("advertised count does not fit in the file") {
        bytes.back() = 0xff;
    }
    CHECK_FALSE(game::decode_replay(bytes));
}

TEST_CASE("only simulation packets are accepted and the protocol reader validates them",
          "[replay]") {
    auto original = empty_replay();
    original.end_tick = 1;
    original.events.push_back(input_event(0, {}));
    auto bytes = game::encode_replay(original);
    const auto packet_size = original.events.front().event.data.size();
    REQUIRE(bytes.size() > packet_size + 11);
    const auto packet = bytes.size() - packet_size;
    SECTION("bad type") {
        bytes[packet - 3] = 99;
    }
    SECTION("bad channel") {
        bytes[packet - 2] = 99;
    }
    SECTION("oversized packet") {
        bytes[packet - 1] = 255;
    }
    SECTION("reserved action bit") {
        bytes[bytes.size() - 7] = 0x40;
    }
    SECTION("weapon slot") {
        bytes[bytes.size() - 6] = game::kMaxWeapons;
    }
    SECTION("chat") {
        const auto chat = message(1, game::ChatSendMsg{"hello"});
        CHECK_FALSE(game::valid_replay_message(chat.data));
        return;
    }
    SECTION("voice") {
        const auto voice = message(1, game::VoiceFrameMsg{game::kNoPlayer, 0, {0x12}});
        CHECK_FALSE(game::valid_replay_message(voice.data));
        return;
    }
    CHECK_FALSE(game::decode_replay(bytes));
}

TEST_CASE("invalid match setup never produces a file", "[replay]") {
    auto replay = small_replay();
    SECTION("repeated player") {
        replay.players[0].id = replay.players[1].id;
    }
    SECTION("impossible spawn") {
        replay.players[0].spawn.x = std::numeric_limits<float>::infinity();
    }
    SECTION("bad team") {
        replay.players[0].team = static_cast<game::Team>(2);
    }
    SECTION("invalid class") {
        replay.players[0].selected.primary = game::kRocketSlot;
    }
    SECTION("invalid alias") {
        replay.players[0].alias = "abc";
    }
    SECTION("bot weapon") {
        replay.bots.weapon_slot = static_cast<std::uint8_t>(game::kMaxWeapons);
    }
    SECTION("bot timing") {
        replay.bots.reaction_seconds = -1.0f;
    }
    SECTION("weapon damage") {
        replay.arsenal.weapons.front().damage = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("pellets") {
        replay.arsenal.weapons.front().pellets = 33;
    }
    SECTION("a Gun Game ladder needs every weapon") {
        replay.mode = game::MatchMode::GunGame;
        replay.arsenal.weapons.pop_back();
    }
    SECTION("unbounded string") {
        replay.arsenal.weapons.front().name.assign(300, 'x');
    }
    SECTION("sound path") {
        replay.arsenal.weapons.front().fire_sound = "../bad.wav";
    }
    CHECK(game::encode_replay(replay).empty());
}

TEST_CASE("marks and events are ordered and confined to their match", "[replay]") {
    auto replay = small_replay();
    SECTION("backwards ticks") {
        replay.events.back().tick = 101;
    }
    SECTION("before start") {
        --replay.events.front().tick;
    }
    SECTION("after end") {
        ++replay.events.back().tick;
    }
    SECTION("invalid bot slot") {
        replay.events[7].event.peer = game::kMaxPlayers;
    }
    SECTION("outside timeline") {
        ++replay.marks.back().tick;
    }
    SECTION("unordered marks") {
        --replay.marks[1].tick;
    }
    SECTION("kill with no player") {
        replay.marks.front().player = game::kNoPlayer;
    }
    CHECK(game::encode_replay(replay).empty());
}

TEST_CASE("a quiet match can run for exactly two hours", "[replay]") {
    auto replay = empty_replay();
    replay.warmup = true;
    replay.end_tick = game::kMaxReplayTicks;
    const auto decoded = game::decode_replay(game::encode_replay(replay));
    REQUIRE(decoded);
    CHECK(decoded->warmup);
    CHECK(decoded->events.empty());
    CHECK(decoded->players.empty());
    CHECK_FALSE(decoded->bots.weapon_slot);
    ++replay.end_tick;
    CHECK(game::encode_replay(replay).empty());
}

TEST_CASE("a recorded replay survives a file round trip", "[replay]") {
    const auto path = std::filesystem::temp_directory_path() / "fps_replay_test.fpsr";
    std::filesystem::remove(path);

    const game::Replay original = small_replay();
    REQUIRE(game::write_replay_file(path, original));

    const auto loaded = game::read_replay_file(path);
    REQUIRE(loaded.has_value());
    CHECK(loaded->events.size() == original.events.size());
    CHECK(loaded->players.size() == original.players.size());
    std::filesystem::resize_file(path, game::kMaxReplayBytes + 1);
    CHECK_FALSE(game::read_replay_file(path));
    std::filesystem::remove(path);

    CHECK_FALSE(game::read_replay_file(path).has_value());  // now missing
}

// Runs `commands` through the shared movement code and returns the final
// state. Used twice below: once live while recording, once from the replay.
game::PlayerState simulate(eng::PhysicsWorld& world, const glm::vec3& spawn,
                           const std::vector<game::InputCommand>& commands) {
    eng::CharacterController controller{world, spawn};
    game::PlayerState player;
    player.position = spawn;
    for (const game::InputCommand& command : commands) {
        game::advance_player(player, command, game::kTickSeconds, controller, world);
    }
    return player;
}

TEST_CASE("replaying recorded inputs reproduces the simulation exactly", "[replay]") {
    // This is the test that makes the format worth having. Inputs are the
    // only thing recorded, so if the replayed run diverges by even one bit,
    // the simulation is not deterministic -- and prediction, reconciliation
    // and lag compensation all rest on it being deterministic.
    const auto assets_root = eng::find_assets_root();
    REQUIRE(assets_root.has_value());
    eng::AssetCache assets{*assets_root, /*decode_images=*/false};
    const eng::GltfModel* map = assets.model("maps/arena01.glb");
    REQUIRE(map != nullptr);

    eng::PhysicsWorld world;
    game::add_map_collision(world, game::map_meshes(*map));

    const glm::vec3 spawn{15.0f, 0.5f, 15.0f};

    // A varied input stream: turning, strafing, sprinting, jumping and
    // crouching, so the run exercises ground contact, air control and stance
    // changes rather than walking in a straight line.
    std::vector<game::InputCommand> commands;
    auto recording = empty_replay();
    recording.players.push_back({0, "recorder", spawn, false, 1});
    recording.end_tick = 240;

    for (std::uint32_t tick = 0; tick < 240; ++tick) {
        game::InputCommand command;
        command.sequence = tick;
        command.yaw = static_cast<float>(tick) * 0.012f;
        command.pitch = 0.15f * std::sin(static_cast<float>(tick) * 0.05f);
        game::set_button(command, game::Button::Forward, true);
        game::set_button(command, game::Button::Left, (tick / 20) % 2 == 0);
        game::set_button(command, game::Button::Sprint, (tick / 37) % 2 == 0);
        game::set_button(command, game::Button::Jump, tick % 41 == 0);
        game::set_button(command, game::Button::Crouch, (tick / 53) % 3 == 0);
        commands.push_back(command);
        recording.events.push_back(input_event(tick, command));
    }

    const game::PlayerState live = simulate(world, spawn, commands);

    // Go through the actual file format, not just the in-memory recorder, so
    // a serialization bug cannot hide behind an in-process shortcut.
    const auto decoded = game::decode_replay(game::encode_replay(recording));
    REQUIRE(decoded.has_value());
    REQUIRE(decoded->events.size() == commands.size());

    std::vector<game::InputCommand> replayed_commands;
    replayed_commands.reserve(decoded->events.size());
    for (const auto& event : decoded->events)
        replayed_commands.push_back(played_input(event));
    const game::PlayerState replayed = simulate(world, spawn, replayed_commands);

    // Bit-for-bit, not approximately. Approximate equality here would let a
    // real determinism drift slip through, which is the one thing this test
    // exists to catch.
    CHECK(std::memcmp(&live.position, &replayed.position, sizeof(glm::vec3)) == 0);
    CHECK(std::memcmp(&live.velocity, &replayed.velocity, sizeof(glm::vec3)) == 0);
    CHECK(live.on_ground == replayed.on_ground);
    CHECK(live.crouching == replayed.crouching);
    CHECK(live.sprinting == replayed.sprinting);

    // And the run actually went somewhere, so the comparison is not trivially
    // true because nothing moved.
    CHECK(glm::length(live.position - spawn) > 3.0f);
}

TEST_CASE("recorded slide and mantle replay exactly on every tick", "[replay][movement]") {
    eng::PhysicsWorld world;
    world.add_static_box({0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f});
    // The front face of the one-metre ledge is at z = 0.
    world.add_static_box({0.0f, 0.5f, -4.0f}, {3.0f, 0.5f, 4.0f});
    world.optimize();
    auto recording = empty_replay();
    recording.end_tick = 165;
    game::PlayerState player;
    player.position = {0.0f, 0.1f, 9.0f};
    recording.players.push_back({0, "runner", player.position, false, 1});
    eng::CharacterController live{world, player.position};
    std::vector<game::PlayerState> trajectory;
    for (std::uint32_t tick = 1; tick <= 165; ++tick) {
        game::InputCommand command;
        command.sequence = tick;
        game::set_button(command, game::Button::Forward, tick >= 20);
        game::set_button(command, game::Button::Sprint, tick >= 20 && tick < 80);
        game::set_button(command, game::Button::Crouch, tick >= 45 && tick < 80);
        game::set_button(command, game::Button::Jump, tick == 135);
        recording.events.push_back(input_event(tick - 1, command));
        game::advance_player(player, command, game::kTickSeconds, live, world);
        trajectory.push_back(player);
    }
    REQUIRE(std::ranges::any_of(trajectory, [](const auto& s) { return s.tech.slide_ticks > 0; }));
    REQUIRE(std::ranges::any_of(trajectory, [](const auto& s) { return s.tech.mantle_ticks > 0; }));
    REQUIRE(player.on_ground);
    REQUIRE(player.position.y == Approx(1.0f).margin(0.03f));
    REQUIRE(player.position.z < 0.0f);

    const auto replay = game::decode_replay(game::encode_replay(recording));
    REQUIRE(replay);
    REQUIRE(replay->players.size() == 1);
    REQUIRE(replay->events.size() == trajectory.size());
    game::PlayerState replayed;
    replayed.position = replay->players.front().spawn;
    eng::CharacterController playback{world, replayed.position};
    for (std::size_t i = 0; i < trajectory.size(); ++i) {
        const auto& frame = replay->events[i];
        CAPTURE(frame.tick);
        game::advance_player(replayed, played_input(frame), game::kTickSeconds, playback, world);
        const auto& expected = trajectory[i];
        CHECK(std::memcmp(&replayed.position, &expected.position, sizeof(glm::vec3)) == 0);
        CHECK(std::memcmp(&replayed.velocity, &expected.velocity, sizeof(glm::vec3)) == 0);
        CHECK(replayed.on_ground == expected.on_ground);
        CHECK(replayed.crouching == expected.crouching);
        CHECK(replayed.sprinting == expected.sprinting);
        CHECK(replayed.tech.slide_ticks == expected.tech.slide_ticks);
        CHECK(replayed.tech.slide_cooldown == expected.tech.slide_cooldown);
        CHECK(replayed.tech.mantle_ticks == expected.tech.mantle_ticks);
        CHECK(replayed.tech.jump_held == expected.tech.jump_held);
        CHECK(replayed.tech.mantle_target == expected.tech.mantle_target);
    }
}

}  // namespace
