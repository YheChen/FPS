#include "game/server/room_router.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/sha1.h"
#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "game/server/map_library.h"
#include "game/server/replay_archive.h"
#include "game/server/report_store.h"
#include "game/server/server_game.h"
#include "game/server/stats_store.h"
#include "game/shared/bot.h"
#include "game/shared/box_map.h"
#include "game/shared/cosmetics.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"
#include "game/shared/series.h"
#include "game/shared/update_notice.h"
#include "game/shared/weapon.h"
#include "game/shared/zombies.h"
#include "tests/game/boxes.h"
#include "tests/server/fake_transport.h"
#include "tests/server/temp_dir.h"

namespace {

using Type = game::MessageType;
using Reason = game::RejectReason;
using Mode = game::MatchMode;
using Action = game::CompetitionAction;
using Party = game::PartyAction;
using Stage = game::SeriesStage;
using Phase = game::MatchPhase;
using Remote = game::RemoteAction;
using Notice = game::ModerationKind;
using Why = game::ReportReason;
using Library = game::LibraryAction;
using Status = game::LibraryStatus;

constexpr char kSecret[] = "0123456789abcdef0123456789abcdef";
constexpr char kOtherSecret[] = "fedcba9876543210fedcba9876543210";

std::vector<game::MapGeometry> maps(Mode mode = Mode::Tdm) {
    game::MapGeometry map;
    map.mode = mode;
    map.name = "maps/main.glb";
    map.meshes = test::floor(12.0f);
    map.markers.spawns = {{0.0f, 1.0f, 4.0f}, {0.0f, 1.0f, -4.0f}};
    map.markers.sites_present.set();
    if (mode == Mode::Zombies) {
        map.markers.windows = {{{0, 0, -8}, {0, 0, 1}, 0}};
        map.markers.zombie_spawns = {{{1, 0, -10}, 0, 0}};
    }
    auto second = map;
    second.name = "maps/second.glb";
    return {map, second};
}

struct Rooms {
    test::FakeTransport net;
    game::StatsStore stats;
    game::RoomRouter router;

    explicit Rooms(std::size_t cap = 4, int bots = 0,
                   std::optional<std::filesystem::path> record = std::nullopt,
                   std::function<void(const game::Replay&)> sink = {})
        : router(maps(), {}, cap, bots, {}, &stats, std::move(record), std::move(sink)) {}

    explicit Rooms(game::Arsenal arsenal, Mode mode = Mode::Tdm)
        : router(maps(mode), std::move(arsenal), 4, 0, {}, &stats) {}

    void pump() {
        std::vector<eng::NetEvent> events;
        net.poll(events);
        for (const auto& event : events)
            router.handle_event(event, net);
    }

    void tick(int count) {
        for (int i = 0; i < count; ++i)
            router.tick(net);
    }

    void send(std::uint32_t peer, const auto& message) {
        eng::ByteWriter writer;
        game::write(writer, message);
        net.queue_message(peer, {writer.data().begin(), writer.data().end()});
        pump();
    }

    auto last(std::uint32_t peer, Type type, auto read) const {
        const auto messages = test::decode_to(net.sent, peer, type, read);
        REQUIRE_FALSE(messages.empty());
        return messages.back();
    }

    auto notice(std::uint32_t peer) const {
        return last(peer, Type::ModerationNotice, game::read_moderation_notice);
    }

    auto page(std::uint32_t peer, Remote action, std::uint32_t index = 0) {
        const auto count = net.count_to(peer, Type::AdminPage);
        send(peer, game::AdminRequestMsg{action, index});
        REQUIRE(net.count_to(peer, Type::AdminPage) == count + 1);
        const auto result = last(peer, Type::AdminPage, game::read_admin_page);
        REQUIRE(result.page == action);
        REQUIRE(result.index == index);
        return result;
    }

    void act(std::uint32_t peer, Action action, std::uint8_t map = 0) {
        send(peer, game::CompetitionActionMsg{action, map});
    }

    void party(std::uint32_t peer, Party action) { send(peer, game::PartyActionMsg{action}); }

    auto roster(std::uint32_t peer) const {
        return last(peer, Type::PartyState, game::read_party_state);
    }

    auto competition(std::uint32_t peer = 1) const {
        return last(peer, Type::CompetitionState, game::read_competition_state);
    }

    auto phase(std::uint32_t peer = 1) const {
        return last(peer, Type::MatchState, game::read_match_state).phase;
    }

    Status request(std::uint32_t peer, Library action, const std::string& path,
                   Why reason = Why::Other) {
        const auto before = net.count_to(peer, Type::LibraryResult);
        send(peer, game::LibraryRequestMsg{action, path, 0, reason});
        REQUIRE(net.count_to(peer, Type::LibraryResult) == before + 1);
        const auto result = last(peer, Type::LibraryResult, game::read_library_result);
        REQUIRE(result.action == action);
        REQUIRE(result.map == path);
        return result.status;
    }

    Status publish(std::uint32_t peer, const std::string& json) {
        for (const auto& chunk : game::map_chunks(json))
            send(peer, chunk);
        return request(peer, Library::Publish, game::custom_map_path(json));
    }

    auto browse(std::uint32_t peer, Library order = Library::Newest) {
        const auto before = net.count_to(peer, Type::LibraryPage);
        send(peer, game::LibraryRequestMsg{order});
        REQUIRE(net.count_to(peer, Type::LibraryPage) == before + 1);
        const auto result = last(peer, Type::LibraryPage, game::read_library_page);
        REQUIRE(result.order == order);
        return result;
    }

    void upload(std::uint32_t peer, const std::string& json, Mode mode = Mode::Tdm) {
        for (const auto& chunk : game::map_chunks(json))
            send(peer, chunk);
        send(peer, game::RoomSettingsMsg{game::custom_map_path(json), mode});
    }

    void check_download(std::uint32_t peer, const std::string& json,
                        bool public_map = false) const {
        game::MapTransfer transfer;
        for (const auto& packet : net.sent) {
            if (packet.peer != peer)
                continue;
            if (packet.type() == Type::ServerWelcome)
                break;
            if (packet.type() == Type::MapChunk) {
                CHECK(packet.reliable);
                CHECK(packet.channel == eng::NetChannel::Reliable);
                eng::ByteReader reader{packet.data};
                REQUIRE(game::read_message_type(reader) == Type::MapChunk);
                transfer.receive(reader);
            }
        }
        const auto welcome = last(peer, Type::ServerWelcome, game::read_server_welcome);
        CHECK(welcome.map == game::custom_map_path(json));
        CHECK(transfer.take(welcome.map) == json);
        if (welcome.player_id == game::kNoPlayer || public_map)
            CHECK(net.count_to(peer, Type::RoomInfo) == 0);
        else
            CHECK(last(peer, Type::RoomInfo, game::read_room_info).settings.map == welcome.map);
    }

    void connect(std::uint32_t peer, const game::ClientHello& hello) {
        net.addresses.try_emplace(peer, "192.0.2." + std::to_string(peer));
        net.queue_connect(peer);
        send(peer, hello);
    }

    void join(std::uint32_t peer, std::string name, std::string code = {}, bool create = false,
              std::string secret = {}) {
        connect(peer, {std::move(name), std::move(code), create, std::move(secret)});
    }

    void watch(std::uint32_t peer, game::ClientHello hello = {"viewer"}) {
        hello.spectator = true;
        connect(peer, hello);
    }

    std::string create_private(std::uint32_t peer, std::string secret = {}) {
        join(peer, "creator", {}, true, std::move(secret));
        const auto info = last(peer, Type::RoomInfo, game::read_room_info);
        REQUIRE(info.owner);
        REQUIRE(game::valid_room_code(info.code));
        return info.code;
    }

    void leave(std::uint32_t peer) {
        net.queue_disconnect(peer);
        pump();
    }
};

}  // namespace

TEST_CASE("An update closes idle rooms immediately and rejects every kind of hello",
          "[server][rooms][drain]") {
    Rooms h;
    h.join(1, "warmup");
    h.watch(2);
    h.net.clear();
    CHECK_FALSE(h.router.admin("drain extra", h.net));
    CHECK_FALSE(h.router.draining());
    CHECK_FALSE(h.router.drained());
    REQUIRE(h.router.admin("drain", h.net));
    CHECK(h.router.draining());
    CHECK(h.router.drained());
    CHECK(h.router.player_count() == 0);
    CHECK(h.router.status_json().contains(R"("rooms":[])"));
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1, 2});
    for (const auto peer : {1u, 2u}) {
        const auto notice = h.last(peer, Type::ChatMessage, game::read_chat_message);
        CHECK(notice.sender == game::kNoPlayer);
        CHECK(notice.text == game::kUpdateReject);
    }
    h.net.clear();
    h.router.force_drain(h.net);
    h.tick(1200);
    CHECK(h.net.sent.empty());
    CHECK(h.router.first().current_tick() == 0);

    h.join(3, "quick");
    h.join(4, "creator", {}, true);
    h.watch(5);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{3, 4, 5});
    REQUIRE(h.net.sent.size() == 6);
    CHECK(h.net.sent[0].type() == Type::ChatMessage);
    CHECK(h.net.sent[1].type() == Type::ServerReject);
    for (const auto& packet : h.net.sent) {
        CHECK(packet.channel == eng::NetChannel::Reliable);
        CHECK(packet.reliable);
    }
    for (const auto peer : {3u, 4u, 5u}) {
        CHECK(h.last(peer, Type::ChatMessage, game::read_chat_message).text == game::kUpdateReject);
        CHECK(h.last(peer, Type::ServerReject, game::read_server_reject).reason ==
              Reason::ServerFull);
    }
}

TEST_CASE("A drain finishes each live map, including a series, without starting another",
          "[server][rooms][drain]") {
    int replays = 0;
    Rooms h{3, 0, std::nullopt, [&](const game::Replay&) { ++replays; }};
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    game::RoomSettingsMsg settings{"maps/main.glb", Mode::Tdm};
    settings.best_of = 3;
    settings.ready_up = true;
    h.send(1, settings);
    h.act(1, Action::Map, 0);
    h.act(2, Action::Map, 1);
    h.act(1, Action::Map, 0);
    h.act(1, Action::Ready);
    h.act(2, Action::Ready);
    // Ready-up starts the series ten seconds before the public match.
    h.join(3, "public");
    h.join(4, "public");
    h.tick(600);
    REQUIRE(h.phase(1) == Phase::Playing);
    REQUIRE(h.phase(3) == Phase::Playing);
    h.watch(5, {"watcher", code});
    h.create_private(6);
    h.net.clear();
    h.router.begin_drain(h.net);
    CHECK_FALSE(h.router.drained());
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{6});
    CHECK(h.last(1, Type::ChatMessage, game::read_chat_message).text == game::kPrivateUpdateNotice);
    CHECK(h.last(5, Type::ChatMessage, game::read_chat_message).text == game::kPrivateUpdateNotice);
    CHECK(h.last(3, Type::ChatMessage, game::read_chat_message).text == game::kUpdateNotice);
    CHECK_FALSE(h.router.admin("bots 2", h.net));
    CHECK_FALSE(h.router.admin("map second", h.net));
    h.join(7, "late", code);
    CHECK(h.net.count_to(7, Type::ServerWelcome) == 0);
    CHECK(h.last(7, Type::ChatMessage, game::read_chat_message).text == game::kUpdateReject);

    // The update warning repeats during play, including the final half minute.
    for (int i = 0; i < 9; ++i) {
        h.net.clear();
        h.tick(1800);
    }
    CHECK(h.last(1, Type::ChatMessage, game::read_chat_message).text == game::kPrivateUpdateNotice);
    CHECK(h.last(3, Type::ChatMessage, game::read_chat_message).text == game::kUpdateNotice);
    h.net.clear();
    h.tick(1300);
    CHECK(h.phase(1) == Phase::Ended);
    CHECK(h.competition().index == 0);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1, 2, 5});
    CHECK_FALSE(h.router.drained());
    CHECK(h.router.player_count() == 2);
    h.tick(600);
    CHECK(h.phase(3) == Phase::Ended);
    CHECK(h.router.drained());
    CHECK(replays == 1);
    h.net.clear();
    h.tick(2000);
    CHECK(h.router.first().phase() == Phase::Ended);
    CHECK(h.net.sent.empty());
}

TEST_CASE("A drain can stop early on a second signal or the last human leaving",
          "[server][rooms][drain]") {
    Rooms h;
    h.join(1, "one");
    h.join(2, "two");
    h.watch(3);
    h.tick(600);
    h.net.clear();
    h.router.begin_drain(h.net);
    REQUIRE_FALSE(h.router.drained());
    SECTION("second signal") {
        h.router.force_drain(h.net);
        CHECK(h.net.disconnected == std::vector<std::uint32_t>{1, 2, 3});
    }
    SECTION("the audience cannot hold a room open") {
        h.leave(1);
        CHECK_FALSE(h.router.drained());
        h.leave(2);
        CHECK(h.net.disconnected == std::vector<std::uint32_t>{3});
    }
    CHECK(h.router.drained());
    CHECK(h.last(3, Type::ChatMessage, game::read_chat_message).text == game::kUpdateReject);
}

TEST_CASE("The update deadline saves earned stats even for an unfinished Gun Game",
          "[server][rooms][drain]") {
    test::TempDir dir;
    const auto path = dir.file("stats.bin");
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons);
    arsenal.weapons[game::kKnifeSlot].melee = true;
    Rooms h{std::move(arsenal), Mode::GunGame};
    h.stats = game::StatsStore::open(path);
    h.join(1, "one");
    h.join(2, "two");
    h.tick(600);
    REQUIRE(h.router.first().phase() == Phase::Playing);
    h.stats.record_kill("one");
    h.router.begin_drain(h.net);
    for (int i = 1; i < game::RoomRouter::kDrainSeconds; ++i) {
        h.net.clear();
        h.tick(60);
    }
    h.tick(59);
    CHECK_FALSE(h.router.drained());
    REQUIRE(h.router.admin("drain", h.net));  // Never reset a running deadline.
    h.tick(1);
    CHECK(h.router.drained());
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1, 2});
    const auto saved = game::StatsStore::open(path);
    REQUIRE(saved.find("one"));
    CHECK(saved.find("one")->kills == 1);
    CHECK(saved.find("one")->matches == 0);
}

TEST_CASE("Quick Play opens a public room on overflow and prefers the fullest with space",
          "[server][rooms]") {
    Rooms h{2, 2};
    constexpr std::uint32_t first = game::kMaxPlayers - 2;
    for (std::uint32_t peer = 1; peer <= first; ++peer)
        h.join(peer, "first");
    CHECK(h.router.first().player_count() == game::kMaxPlayers);
    CHECK(h.router.player_count() == game::kMaxPlayers);
    for (std::uint32_t peer = first + 1; peer <= first + 3; ++peer)
        h.join(peer, "other");
    CHECK(h.router.player_count() == game::kMaxPlayers + 5);
    CHECK(h.net.count_to(first + 1, Type::ServerWelcome) == 1);

    // Leave two humans in the older room and three in the newer one.
    for (std::uint32_t peer = 1; peer <= first - 2; ++peer)
        h.leave(peer);
    h.net.clear();
    h.join(first + 4, "last");
    // The balanced split also refreshes the existing human and bot
    // changing teams. Only the newcomer gets a fresh slot.
    const auto roster =
        test::decode_to(h.net.sent, first + 1, Type::PlayerJoined, game::read_player_joined);
    REQUIRE(roster.size() == 3);
    CHECK(roster[0].name == "other");
    CHECK(roster[0].team == game::Team::A);
    CHECK(roster[1].bot);
    CHECK(roster[1].team == game::Team::B);
    CHECK(roster[2].name == "last");
    CHECK(roster[2].player_id == 5);
    CHECK_FALSE(h.net.anything_sent_to(first - 1));
    CHECK(h.net.count(Type::RoomInfo) == 0);
    const auto status = h.router.status_json();
    CHECK(status.contains(R"("rooms":[{)"));
    CHECK(status.contains(R"("name":"first")"));
    CHECK(status.contains(R"("name":"last")"));
}

TEST_CASE("Public and private matches share one room cap", "[server][rooms]") {
    Rooms h{2, game::kMaxPlayers - 1};
    const auto code = h.create_private(1);
    h.join(2, "public");
    CHECK(h.net.count_to(2, Type::ServerWelcome) == 1);
    h.join(3, "overflow");
    h.join(4, "extra", {}, true);
    for (const auto peer : {3u, 4u})
        CHECK(h.last(peer, Type::ServerReject, game::read_server_reject).reason ==
              Reason::ServerFull);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{3, 4});
    h.join(5, "friend", code);
    CHECK(h.net.count_to(5, Type::ServerWelcome) == 1);
    CHECK(h.router.player_count() == game::kMaxPlayers + 2);
}

TEST_CASE("Each room admits sixteen spectators independently of its player slots",
          "[server][rooms][spectators]") {
    Rooms h{2};
    for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer)
        h.join(peer, "player");
    h.net.clear();
    for (std::uint32_t peer = 21; peer <= 36; ++peer)
        h.watch(peer);
    h.watch(37);
    REQUIRE(h.net.disconnected == std::vector<std::uint32_t>{37});
    CHECK(h.last(37, Type::ServerReject, game::read_server_reject).reason == Reason::ServerFull);
    h.tick(1);
    CHECK(h.net.count(Type::ServerWelcome) == 16);
    CHECK(h.net.count(Type::PlayerJoined) == 0);
    CHECK(h.last(21, Type::ServerWelcome, game::read_server_welcome).player_id == game::kNoPlayer);
    CHECK(h.router.player_count() == game::kMaxPlayers);
    CHECK_FALSE(h.router.status_json().contains("viewer"));

    h.leave(21);
    h.watch(38);
    const auto code = h.create_private(40);
    h.watch(41, {"friend", code});
    h.tick(1);
    for (const auto peer : {38u, 41u})
        CHECK(h.last(peer, Type::ServerWelcome, game::read_server_welcome).player_id ==
              game::kNoPlayer);
    CHECK(h.router.player_count() == game::kMaxPlayers + 1);
}

TEST_CASE("A late spectator joins the delayed mode and map after a public rotation",
          "[server][rooms][spectators][house]") {
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons);
    Rooms h{std::move(arsenal), Mode::Oitc};
    auto rotation = maps(Mode::Oitc);
    rotation.back().mode = Mode::Tdm;
    auto& live = h.router.first();
    live.set_map_rotation(std::move(rotation));
    h.join(1, "one");
    h.join(2, "two");
    h.tick(1800);
    REQUIRE(live.phase() == Phase::Playing);
    h.leave(2);  // One contender remains, ending One in the Chamber.
    h.tick(1);
    REQUIRE(live.phase() == Phase::Ended);
    h.tick(live.intermission_ticks());
    REQUIRE(live.mode() == Mode::Tdm);
    REQUIRE(live.map_name() == "maps/second.glb");

    h.net.clear();
    h.watch(3);
    h.tick(1);
    const auto welcome = h.last(3, Type::ServerWelcome, game::read_server_welcome);
    CHECK(welcome.map == "maps/main.glb");
    CHECK(welcome.mode == Mode::Oitc);
    CHECK(h.last(3, Type::MatchState, game::read_match_state).mode == welcome.mode);
    CHECK(h.net.count_to(3, Type::MapChange) == 0);
    h.tick(1803);  // Broadcast delay plus one snapshot interval.
    CHECK(h.last(3, Type::MapChange, game::read_map_change).map == live.map_name());
    CHECK(h.last(3, Type::MatchState, game::read_match_state).mode == live.mode());
}

TEST_CASE("Watch links select a public room by stable id and never expose private rooms",
          "[server][rooms][spectators]") {
    Rooms h{3};
    const auto code = h.create_private(1);  // id 2, absent from status
    for (std::uint32_t peer = 2; peer <= game::kMaxPlayers + 2; ++peer)
        h.join(peer, "player");
    const auto status = h.router.status_json();
    CHECK(status.contains(R"("id":1)"));
    CHECK_FALSE(status.contains(R"("id":2)"));
    CHECK(status.contains(R"("id":3)"));
    CHECK_FALSE(status.contains(code));
    h.watch(30, {.name = "first", .watch_room = 1});
    h.watch(31, {.name = "guess", .watch_room = 2});
    h.watch(32, {.name = "other", .watch_room = 3});
    h.watch(33, {.name = "stale", .watch_room = 4});
    for (const auto peer : {31u, 33u})
        CHECK(h.last(peer, Type::ServerReject, game::read_server_reject).reason ==
              Reason::RoomNotFound);
    h.watch(34, {"guest", code});
    h.watch(35, {.name = "also", .watch_room = 3});
    h.net.clear();
    h.send(32, game::ChatSendMsg{"hello"});
    CHECK(h.net.count(Type::ChatMessage) == 2);
    CHECK(h.net.count_to(32, Type::ChatMessage) == 1);
    CHECK(h.net.count_to(35, Type::ChatMessage) == 1);
}

TEST_CASE("Spectators cannot play, change team balance or participate in kick votes",
          "[server][rooms][spectators]") {
    Rooms h;
    h.join(1, "caller");
    h.watch(10, {"target"});  // A namesake must not make the vote ambiguous.
    h.join(2, "voter");
    h.watch(11);
    h.join(3, "target");
    CHECK(h.last(1, Type::ServerWelcome, game::read_server_welcome).team == game::Team::A);
    const auto second = h.last(2, Type::ServerWelcome, game::read_server_welcome);
    CHECK(second.player_id == 1);
    CHECK(second.team == game::Team::B);
    h.net.clear();
    h.send(10, game::ClientHello{"retry", {}, true});
    h.send(10, game::VoiceFrameMsg{game::kNoPlayer, 1, {42}});
    h.send(10, game::PingRequestMsg{});
    h.net.queue_message(10, test::input_bytes(1, {}));
    h.pump();
    CHECK(h.net.sent.empty());
    h.tick(3);
    CHECK(h.router.player_count() == 3);
    CHECK(h.last(1, Type::Snapshot, game::read_snapshot).players.size() == 3);
    CHECK(h.net.count_to(10, Type::Snapshot) == 0);
    h.net.clear();
    h.send(1, game::ChatSendMsg{"/votekick target"});
    CHECK(h.net.count_to(2, Type::ChatMessage) == 1);
    CHECK_FALSE(h.net.anything_sent_to(10));
    h.send(10, game::ChatSendMsg{"/yes"});
    CHECK(h.net.disconnected.empty());
    h.send(2, game::ChatSendMsg{"/yes"});
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{3});
}

TEST_CASE("Quick Play routes a returning profile to its full room ahead of an open room",
          "[server][rooms][profile]") {
    Rooms h{2};
    for (std::uint32_t peer = 1; peer < game::kMaxPlayers; ++peer)
        h.join(peer, "regular");
    h.join(101, "last", {}, false, kSecret);
    const auto original = h.last(101, Type::ServerWelcome, game::read_server_welcome);
    h.tick(600);
    REQUIRE(h.router.first().phase() == game::MatchPhase::Playing);
    h.leave(101);

    // A different profile using the name must overflow into a second room.
    h.net.clear();
    h.join(102, "last", {}, false, kOtherSecret);
    REQUIRE(h.net.count_to(102, Type::ServerWelcome) == 1);
    CHECK_FALSE(h.net.anything_sent_to(1));
    CHECK(h.net.count_to(102, Type::PlayerJoined) == 0);

    h.net.clear();
    h.join(103, "renamed", {}, false, kSecret);
    const auto restored = h.last(103, Type::ServerWelcome, game::read_server_welcome);
    CHECK(restored.player_id == original.player_id);
    CHECK(restored.team == original.team);
    CHECK(h.router.first().player_count() == game::kMaxPlayers);
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "renamed");
    CHECK(h.last(1, Type::ProfileProgress, game::read_profile_progress).player_id ==
          original.player_id);
    CHECK_FALSE(h.net.anything_sent_to(102));
}

TEST_CASE("A private room holds its creator's slot and ownership for the same profile",
          "[server][rooms][profile]") {
    Rooms h{2};
    const auto code = h.create_private(1, kSecret);
    const auto original = h.last(1, Type::ServerWelcome, game::read_server_welcome);
    for (std::uint32_t peer = 2; peer <= game::kMaxPlayers; ++peer)
        h.join(peer, "guest", code);
    h.tick(600);
    REQUIRE(h.last(1, Type::MatchState, game::read_match_state).phase == game::MatchPhase::Playing);
    h.leave(1);
    h.join(102, "creator", code, false, kOtherSecret);
    CHECK(h.last(102, Type::ServerReject, game::read_server_reject).reason == Reason::ServerFull);

    h.join(103, "returning", code, false, kSecret);
    const auto info = h.last(103, Type::RoomInfo, game::read_room_info);
    CHECK(info.code == code);
    CHECK(info.owner);
    CHECK(h.last(103, Type::ServerWelcome, game::read_server_welcome).player_id ==
          original.player_id);
    CHECK(h.router.first().player_count() == 0);
    CHECK(h.router.player_count() == game::kMaxPlayers);
}

TEST_CASE("Private rooms can equip existing rewards but never grant progress, even after a reset",
          "[server][rooms][cosmetics]") {
    Rooms h{2};
    const auto profile = eng::sha1_hex(kSecret);
    h.stats.record_match("artist", profile, 1000);
    const auto code = h.create_private(1, kSecret);
    h.join(2, "guest", code);
    const game::Cosmetics choice{1, 0, 1};
    h.send(1, game::EquipCosmeticsMsg{choice});
    CHECK(h.last(2, Type::ProfileProgress, game::read_profile_progress).equipped == choice);
    auto settings = h.last(1, Type::RoomInfo, game::read_room_info).settings;
    settings.rules.time_limit = 10;
    h.net.clear();
    h.send(1, settings);
    REQUIRE(h.last(2, Type::ServerWelcome, game::read_server_welcome).rules == settings.rules);
    CHECK(h.last(2, Type::ProfileProgress, game::read_profile_progress).equipped == choice);
    h.tick(1210);
    CHECK(h.phase(1) == Phase::Ended);
    CHECK(h.net.count(Type::ChallengeProgress) == 0);
    REQUIRE(h.stats.find_profile(profile));
    CHECK(h.stats.find_profile(profile)->xp == 1000);
    CHECK(h.stats.find_profile(profile)->matches == 1);
    CHECK(h.stats.find_profile(profile)->equipped == choice);
}

TEST_CASE("Only public players receive challenge history", "[server][rooms][challenges]") {
    Rooms h{2};
    const auto room = h.create_private(1, kSecret);
    h.join(2, "guest", room, false, kOtherSecret);
    REQUIRE(h.router.player_count() == 2);
    CHECK(h.net.count(Type::ChallengeProgress) == 0);
    h.leave(2);
    h.join(3, "public", {}, false, kOtherSecret);
    CHECK(h.net.count_to(3, Type::ChallengeProgress) == 1);
    h.watch(4);
    CHECK(h.net.count_to(4, Type::ChallengeProgress) == 0);
}

TEST_CASE("A connected profile cannot join twice, even across rooms", "[server][rooms][profile]") {
    Rooms h{2};
    h.join(1, "creator", {}, false, kSecret);
    h.join(2, "alias", {}, true, kSecret);
    CHECK(h.last(2, Type::ServerReject, game::read_server_reject).reason == Reason::ProfileInUse);
    // Reject before allocating the last room. A namesake with another profile can create it.
    const auto code = h.create_private(3, kOtherSecret);
    h.join(4, "alias", code, false, kSecret);
    h.join(5, "alias", {}, false, kOtherSecret);
    for (const auto peer : {4u, 5u})
        CHECK(h.last(peer, Type::ServerReject, game::read_server_reject).reason ==
              Reason::ProfileInUse);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{2, 4, 5});
    CHECK(h.router.player_count() == 2);
    const auto status = h.router.status_json();
    CHECK_FALSE(status.contains(kSecret));
    CHECK_FALSE(status.contains(eng::sha1_hex(kSecret)));
}

TEST_CASE("Invalid, unknown and full private rooms never fall back to Quick Play",
          "[server][rooms]") {
    Rooms h;
    h.join(1, "missing", "ABCD");
    h.join(2, "malformed", "FAIL");
    for (const auto peer : {1u, 2u})
        CHECK(h.last(peer, Type::ServerReject, game::read_server_reject).reason ==
              Reason::RoomNotFound);
    // A second packet already queued before the disconnect cannot spend
    // another slot, even with a valid hello this time.
    h.send(1, game::ClientHello{"retry", {}, true});
    CHECK(h.router.player_count() == 0);

    const auto code = h.create_private(3);
    CHECK(h.create_private(4) != code);
    h.send(3, game::RoomSettingsMsg{"maps/main.glb", Mode::Tdm, game::kMaxPlayers - 1, 1});
    h.join(5, "late", code);
    CHECK(h.last(5, Type::ServerReject, game::read_server_reject).reason == Reason::ServerFull);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1, 2, 5});
    CHECK(h.router.first().player_count() == 0);
}

TEST_CASE("An empty room expires after 60 continuous seconds without humans", "[server][rooms]") {
    Rooms h{2};
    const auto code = h.create_private(1);
    h.send(1, game::RoomSettingsMsg{"maps/main.glb", Mode::Tdm, 1, 1});
    h.leave(1);
    h.tick(3599);
    h.join(2, "returning", code);
    CHECK(h.net.count_to(2, Type::ServerWelcome) == 1);
    h.leave(2);
    h.tick(3599);
    CHECK(h.router.player_count() == 1);  // the bot cannot keep the room open
    h.watch(5, {"late viewer", code});    // nor can a spectator
    h.tick(1);
    CHECK(h.last(5, Type::ServerReject, game::read_server_reject).reason == Reason::RoomNotFound);
    h.join(3, "late", code);
    CHECK(h.last(3, Type::ServerReject, game::read_server_reject).reason == Reason::RoomNotFound);
    CHECK(h.router.first().current_tick() == 7199);
    CHECK(h.router.player_count() == 0);
    h.create_private(4);  // capacity reclaimed
}

TEST_CASE("Invited peers see ready status, play again together and eventually expire",
          "[server][rooms][party]") {
    Rooms h;
    const auto code = h.create_private(1);
    auto settings = h.last(1, Type::RoomInfo, game::read_room_info).settings;
    settings.rules.time_limit = 10;
    settings.map = "maps/second.glb";
    h.send(1, settings);
    h.party(1, Party::Join);
    h.party(1, Party::Ready);
    h.join(2, "guest", code);
    CHECK(h.last(2, Type::PlayerJoined, game::read_player_joined).peer == 2);
    CHECK(h.roster(2).members == std::vector<game::PartyMember>{{1, true}});
    h.party(2, Party::Join);
    h.party(2, Party::Ready);
    h.party(2, Party::Ready);  // Duplicate toggles in one poll are rate limited.
    for (const auto peer : {1u, 2u})
        CHECK(h.roster(peer).members == std::vector<game::PartyMember>{{1, true}, {2, true}});
    h.tick(601);
    REQUIRE(h.phase() == Phase::Playing);
    h.net.clear();
    h.party(1, Party::PlayAgain);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    h.tick(610);
    REQUIRE(h.phase() == Phase::Ended);
    h.net.clear();
    h.party(2, Party::PlayAgain);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    h.party(1, Party::PlayAgain);
    for (const auto peer : {1u, 2u}) {
        const auto info = h.last(peer, Type::RoomInfo, game::read_room_info);
        CHECK(info.code == code);
        CHECK(info.settings.rules == settings.rules);
        CHECK(h.last(peer, Type::ServerWelcome, game::read_server_welcome).map == settings.map);
        CHECK(h.last(peer, Type::PlayerJoined, game::read_player_joined).peer == peer);
        CHECK(h.phase(peer) == Phase::Warmup);
        CHECK(h.roster(peer).members == std::vector<game::PartyMember>{{1, false}, {2, false}});
    }
    h.party(1, Party::LeaveTogether);
    CHECK(h.roster(1).return_to_lobby);
    CHECK(h.roster(2).return_to_lobby);
    h.leave(1);
    h.leave(2);
    h.tick(3600);
    h.join(3, "returning", code);
    CHECK(h.last(3, Type::ServerReject, game::read_server_reject).reason == Reason::RoomNotFound);
    CHECK(h.net.count_to(3, Type::ServerWelcome) == 0);
}

TEST_CASE("Results lead back to a connected party that can vote and launch a rematch",
          "[server][rooms][party]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    auto settings = h.last(1, Type::RoomInfo, game::read_room_info).settings;
    settings.rules.time_limit = 10;
    h.send(1, settings);
    for (const auto peer : {1u, 2u}) {
        h.party(peer, Party::Join);
        h.party(peer, Party::Ready);
    }
    h.tick(601);
    REQUIRE(h.phase() == Phase::Playing);
    h.party(1, Party::ReturnToLobby);
    CHECK_FALSE(h.roster(2).in_lobby);
    h.tick(610);
    REQUIRE(h.phase() == Phase::Ended);
    h.party(2, Party::ReturnToLobby);
    CHECK_FALSE(h.roster(1).in_lobby);
    h.send(2, game::VoteCastMsg{0});
    REQUIRE(h.last(1, Type::VoteTally, game::read_vote_tally).choices.at(0).votes == 1);
    h.net.clear();
    h.party(1, Party::ReturnToLobby);
    for (const auto peer : {1u, 2u}) {
        const auto state = h.roster(peer);
        CHECK_FALSE(state.return_to_lobby);
        CHECK(state.in_lobby);
        CHECK(state.members == std::vector<game::PartyMember>{{1, false}, {2, false}});
    }
    h.party(2, Party::Ready);
    h.party(1, Party::ReturnToLobby);  // A second click cannot erase a guest's readiness.
    h.tick(3660);
    REQUIRE(h.phase() == Phase::Ended);
    CHECK(h.roster(1).members == std::vector<game::PartyMember>{{1, false}, {2, true}});
    h.party(2, Party::PlayAgain);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    h.party(1, Party::PlayAgain);
    for (const auto peer : {1u, 2u}) {
        CHECK(h.last(peer, Type::RoomInfo, game::read_room_info).code == code);
        CHECK(h.phase(peer) == Phase::Warmup);
        CHECK_FALSE(h.roster(peer).in_lobby);
        CHECK(h.roster(peer).members == std::vector<game::PartyMember>{{1, false}, {2, false}});
    }
    CHECK(h.net.count(Type::MatchSummary) == 0);
    CHECK(h.net.disconnected.empty());
}

TEST_CASE("A party lobby cannot trap outsiders or outlive the host", "[server][rooms][party]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    auto settings = h.last(1, Type::RoomInfo, game::read_room_info).settings;
    settings.rules.time_limit = 10;
    h.send(1, settings);
    h.party(1, Party::Join);
    h.party(2, Party::Join);
    h.tick(1210);
    REQUIRE(h.phase() == Phase::Ended);
    h.party(1, Party::ReturnToLobby);
    REQUIRE(h.roster(2).in_lobby);
    h.tick(1210);
    REQUIRE(h.phase() == Phase::Ended);
    SECTION("disconnect") {
        h.leave(1);
        CHECK_FALSE(h.roster(2).in_lobby);
        h.tick(1);
    }
    SECTION("host opts out") {
        h.party(1, Party::Leave);
        CHECK_FALSE(h.roster(2).in_lobby);
        h.tick(1);
    }
    SECTION("a normal code join starts a bounded wait") {
        h.join(3, "solo", code);
        CHECK_FALSE(h.roster(3).in_lobby);
        h.tick(3599);
        CHECK(h.phase(3) == Phase::Ended);
        h.party(1, Party::ReturnToLobby);
        h.tick(1);
        CHECK(h.phase(3) == Phase::Warmup);
    }
    CHECK(h.phase(2) == Phase::Warmup);
    CHECK_FALSE(h.roster(2).in_lobby);
}

TEST_CASE("A lone private host can rematch without a party", "[server][rooms][party]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    auto settings = h.last(1, Type::RoomInfo, game::read_room_info).settings;
    settings.rules.time_limit = 10;
    h.send(1, settings);
    h.tick(1210);
    REQUIRE(h.phase() == Phase::Ended);
    h.net.clear();
    h.party(1, Party::PlayAgain);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    h.leave(2);
    h.party(1, Party::PlayAgain);
    CHECK(h.phase() == Phase::Warmup);
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).code == code);
}

TEST_CASE("Party exit follows opt-in connections only and stays private",
          "[server][rooms][party]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.join(3, "solo", code);
    h.watch(4, {"viewer", code});
    h.join(5, "public");
    h.create_private(6);
    h.net.clear();
    h.party(4, Party::Join);
    h.party(5, Party::Join);
    h.party(3, Party::Ready);
    eng::ByteWriter writer;
    game::write(writer, game::PartyActionMsg{Party::Join});
    h.net.queue_message(3, {writer.data().begin(), writer.data().end()},
                        eng::NetChannel::Sequenced);
    h.pump();
    CHECK(h.net.count(Type::PartyState) == 0);
    h.party(1, Party::Join);
    h.party(2, Party::Join);
    h.party(3, Party::Join);
    h.party(3, Party::Leave);
    h.party(2, Party::LeaveTogether);
    REQUIRE_FALSE(h.roster(1).return_to_lobby);
    REQUIRE(h.roster(1).members.size() == 2);
    h.leave(2);
    CHECK(h.roster(1).members == std::vector<game::PartyMember>{{1, false}});
    h.join(7, "new peer", code);
    CHECK(h.roster(7).members == std::vector<game::PartyMember>{{1, false}});
    h.party(1, Party::LeaveTogether);
    CHECK(h.roster(1).return_to_lobby);
    for (const auto peer : {3u, 7u}) {
        CHECK_FALSE(h.roster(peer).return_to_lobby);
        CHECK(h.roster(peer).members.empty());
    }
    for (const auto peer : {4u, 5u, 6u})
        CHECK(h.net.count_to(peer, Type::PartyState) == 0);
    CHECK(h.net.disconnected.empty());
}

TEST_CASE("Only the private owner can close and reopen spectating without resetting live play",
          "[server][rooms][spectators]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.watch(3, {"viewer", code});
    h.tick(600);
    REQUIRE(h.last(1, Type::MatchState, game::read_match_state).phase == game::MatchPhase::Playing);
    auto settings = h.last(1, Type::RoomInfo, game::read_room_info).settings;
    REQUIRE(settings.spectators);
    settings.spectators = false;
    h.net.clear();
    h.send(2, settings);
    h.send(3, settings);
    CHECK(h.net.sent.empty());
    auto invalid = settings;
    invalid.map = "maps/second.glb";  // A live map change rejects the whole request.
    h.send(1, invalid);
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.spectators);
    CHECK(h.net.disconnected.empty());
    h.send(1, settings);
    CHECK_FALSE(h.last(2, Type::RoomInfo, game::read_room_info).settings.spectators);
    h.watch(4, {"new", code});
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{3, 4});
    for (const auto peer : {3u, 4u})
        CHECK(h.last(peer, Type::ServerReject, game::read_server_reject).reason ==
              Reason::SpectatorsOff);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    settings.spectators = true;
    h.send(1, settings);  // still on cooldown
    CHECK_FALSE(h.last(1, Type::RoomInfo, game::read_room_info).settings.spectators);
    h.net.clear();
    h.tick(1803);
    h.send(1, settings);
    CHECK(h.last(2, Type::RoomInfo, game::read_room_info).settings.spectators);
    h.watch(5, {"new", code});
    h.tick(3);
    CHECK(h.last(5, Type::ServerWelcome, game::read_server_welcome).player_id == game::kNoPlayer);
    CHECK(h.net.count_to(5, Type::Snapshot) == 0);  // no footage from the closed period
    CHECK(h.net.count_to(1, Type::ServerWelcome) == 0);
    CHECK_FALSE(h.net.anything_sent_to(3));
    CHECK(h.router.player_count() == 2);
}

TEST_CASE("A private custom map reaches current and late spectators before their welcomes",
          "[server][rooms][spectators][box_map]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.watch(2, {"first", code});
    h.tick(1);
    h.net.clear();
    auto map = game::starter_box_map();
    map.modes = {Mode::Tdm};
    const auto json = game::write_box_map(map);
    h.upload(1, json);
    h.watch(3, {"late", code});
    h.tick(1);
    for (const auto peer : {2u, 3u}) {
        h.check_download(peer, json);
        CHECK(h.last(peer, Type::ServerWelcome, game::read_server_welcome).player_id ==
              game::kNoPlayer);
        CHECK(h.net.count_to(peer, Type::PlayerJoined) == 0);
    }
}

TEST_CASE("A spectator preview in the host's map-change poll cannot consume the new layout",
          "[server][rooms][spectators][library]") {
    Rooms h;
    const auto code = h.create_private(1, kSecret);
    auto map = game::starter_box_map();
    map.modes = {Mode::Tdm};
    const auto preview = game::write_box_map(map);
    REQUIRE(h.publish(1, preview) == Status::Ok);
    h.watch(2, {"first", code});
    h.tick(1);
    h.net.clear();

    map.name = "Private arena";
    const auto layout = game::write_box_map(map) + std::string(game::kMapChunkBytes, ' ');
    h.upload(1, layout);
    h.watch(3, {"late", code});
    for (const auto peer : {2u, 3u}) {
        REQUIRE(h.request(peer, Library::Download, game::custom_map_path(preview)) == Status::Ok);
        CHECK(h.net.count_to(peer, Type::MapChunk) == game::map_chunks(preview).size());
        CHECK(h.net.count_to(peer, Type::ServerWelcome) == 0);
    }
    // Both clients consumed their only transfer buffer for the preview.
    h.net.clear();
    h.tick(1);
    for (const auto peer : {2u, 3u})
        h.check_download(peer, layout);
}

TEST_CASE("Only a private room's connected creator can change valid settings", "[server][rooms]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.join(3, "public");
    const auto guest = h.last(2, Type::RoomInfo, game::read_room_info);
    CHECK_FALSE(guest.owner);
    CHECK(guest.code == code);
    CHECK(guest.settings.bots == 0);

    h.net.clear();
    const game::RoomSettingsMsg valid{"maps/second.glb", Mode::Ffa, 2, 3};
    h.send(2, valid);
    h.send(3, valid);
    h.send(1, game::RoomSettingsMsg{"maps/missing.glb", Mode::Tdm});
    h.send(1, game::RoomSettingsMsg{"maps/main.glb", Mode::Ctf});     // missing flags
    h.send(1, game::RoomSettingsMsg{"maps/main.glb", Mode::Search});  // missing knife
    h.send(1, game::RoomSettingsMsg{"maps/main.glb", Mode::Tdm, game::kMaxPlayers - 1,
                                    1});  // no guest slot
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.bots == 0);
    CHECK(h.router.player_count() == 3);
    h.leave(1);
    h.join(1, "replacement", code);
    CHECK_FALSE(h.last(1, Type::RoomInfo, game::read_room_info).owner);
    h.net.clear();
    h.send(1, valid);
    CHECK(h.net.sent.empty());
}

TEST_CASE("only a private host can fill spare Zombies seats with bots",
          "[server][rooms][zombies][seats]") {
    Rooms h(game::Arsenal{}, Mode::Zombies);
    CHECK_FALSE(h.router.admin("bots 2", h.net));
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    const game::RoomSettingsMsg squad{"maps/main.glb", Mode::Zombies, 3, 1};
    h.send(2, squad);
    CHECK(h.router.player_count() == 2);
    SECTION("a full squad still has room for five humans") {
        h.send(1, squad);
        REQUIRE(h.last(1, Type::RoomInfo, game::read_room_info).settings.bots == 3);
        CHECK(h.router.player_count() == 5);
        for (std::uint32_t peer = 3; peer <= 5; ++peer)
            h.join(peer, "friend", code);
        h.join(6, "full", code);
        CHECK(h.last(6, Type::ServerReject, game::read_server_reject).reason == Reason::ServerFull);
        CHECK(h.router.player_count() == game::kMaxZombiePlayers);
    }
    SECTION("adding bots cannot displace existing humans") {
        for (std::uint32_t peer = 3; peer <= 6; ++peer)
            h.join(peer, "friend", code);
        h.net.clear();
        h.send(1, squad);
        CHECK(h.net.count(Type::ServerWelcome) == 0);
        CHECK(h.router.player_count() == 6);
    }
}

TEST_CASE("Only the creator can share a custom map and it arrives before every private welcome",
          "[server][rooms][box_map]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.join(3, "public");
    h.create_private(4);
    auto map = game::starter_box_map();
    map.modes = {Mode::Tdm};
    auto json = game::write_box_map(map);
    REQUIRE(json.size() < game::kBoxMapBytes);
    json.resize(game::kBoxMapBytes, ' ');  // legal JSON at the exact byte cap
    h.net.clear();
    h.upload(2, json);
    h.upload(3, json);
    CHECK(h.net.sent.empty());

    h.upload(1, json);
    h.check_download(1, json);
    h.check_download(2, json);
    CHECK_FALSE(h.net.anything_sent_to(3));
    CHECK_FALSE(h.net.anything_sent_to(4));
    CHECK_FALSE(h.router.status_json().contains("custom-"));
    h.net.clear();
    h.join(5, "late", code);
    h.check_download(5, json);
    CHECK(h.net.count_to(1, Type::MapChunk) == 0);

    h.tick(60);
    h.net.clear();
    h.send(1, game::RoomSettingsMsg{game::custom_map_path(json), Mode::Tdm, 1, 1});
    h.check_download(2, json);  // bot changes do not need another upload
    CHECK(h.last(2, Type::RoomInfo, game::read_room_info).settings.bots == 1);

    h.tick(60);
    h.net.clear();
    map.author = "Another author";  // same display name, different bytes
    const auto edit = game::write_box_map(map);
    h.upload(1, edit);
    h.check_download(5, edit);
    h.tick(60);
    h.net.clear();
    h.send(1, game::RoomSettingsMsg{"maps/main.glb", Mode::Tdm});
    h.join(6, "later", code);
    CHECK(h.last(6, Type::ServerWelcome, game::read_server_welcome).map == "maps/main.glb");
    CHECK(h.net.count(Type::MapChunk) == 0);
}

TEST_CASE("Invalid private maps leave the current world and roster intact",
          "[server][rooms][box_map]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    auto map = game::starter_box_map();
    map.modes = {Mode::Tdm};
    auto json = game::write_box_map(map);
    h.net.clear();
    SECTION("oversized transfer") {
        json.resize(game::kBoxMapBytes + 1, ' ');
        h.send(1, game::MapChunkMsg{65537, 0, json.substr(0, game::kMapChunkBytes)});
        h.send(1, game::RoomSettingsMsg{game::custom_map_path(json)});
    }
    SECTION("malformed JSON") {
        h.upload(1, "{");
    }
    SECTION("missing spawns") {
        map.markers.clear();
        h.upload(1, game::write_box_map(map));
    }
    SECTION("undeclared mode") {
        h.upload(1, json, Mode::Ffa);
    }
    SECTION("untrusted path") {
        for (const auto& chunk : game::map_chunks(json))
            h.send(1, chunk);
        h.send(1, game::RoomSettingsMsg{"maps/custom-other.json"});
    }
    SECTION("live match") {
        h.tick(600);
        REQUIRE(h.last(1, Type::MatchState, game::read_match_state).phase ==
                game::MatchPhase::Playing);
        h.net.clear();
        h.upload(1, json);
    }
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.map == "maps/main.glb");
    CHECK(h.net.count(Type::MapChunk) == 0);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    CHECK_FALSE(h.net.anything_sent_to(2));
    CHECK(h.router.player_count() == 2);
}

TEST_CASE("A settings change re-welcomes the room and preserves input and snapshot clocks",
          "[server][rooms]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.join(3, "public");
    for (std::uint32_t sequence = 1; sequence <= 90; ++sequence) {
        h.net.queue_message(2, test::input_bytes(sequence, {}));
        h.pump();
        h.tick(1);
    }
    h.net.clear();
    h.send(1, game::RoomSettingsMsg{"maps/second.glb", Mode::Ffa, 2, 3});
    for (const auto peer : {1u, 2u}) {
        const auto welcome = h.last(peer, Type::ServerWelcome, game::read_server_welcome);
        CHECK(welcome.server_tick == 90);
        CHECK(welcome.map == "maps/second.glb");
        CHECK(h.last(peer, Type::MatchState, game::read_match_state).mode == Mode::Ffa);
        const auto info = h.last(peer, Type::RoomInfo, game::read_room_info);
        CHECK(info.owner == (peer == 1));
        CHECK(info.code == code);
        CHECK(info.settings.bots == 2);
        CHECK(info.settings.skill == 3);
    }
    CHECK_FALSE(h.net.anything_sent_to(3));
    CHECK(h.router.player_count() == 5);
    h.net.clear();
    h.net.queue_message(2, test::input_bytes(91, {}));
    h.pump();
    h.tick(3);
    const auto snapshot = h.last(2, Type::Snapshot, game::read_snapshot);
    CHECK(snapshot.server_tick == 93);
    CHECK(snapshot.last_processed_input == 91);
    h.send(1, game::RoomSettingsMsg{"maps/main.glb", Mode::Tdm});  // rate limited
    CHECK(h.net.count(Type::ServerWelcome) == 0);
}

TEST_CASE("Private house rules reach players and spectators before play and stay out of Quick Play",
          "[server][rooms][house]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.watch(3, {"watcher", code});
    h.join(4, "public");
    h.tick(3);
    h.net.clear();
    game::RoomSettingsMsg settings{"maps/main.glb", Mode::Tdm};
    settings.rules.gravity_scale = 0.5f;
    settings.rules.speed_scale = 1.5f;
    settings.rules.time_limit = 12;
    settings.rules.hardcore = true;
    h.send(2, settings);
    h.send(4, settings);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    h.send(1, settings);
    h.tick(1);
    for (const auto peer : {1u, 2u, 3u}) {
        const auto welcome = h.last(peer, Type::ServerWelcome, game::read_server_welcome);
        CHECK(welcome.rules == settings.rules);
        CHECK(welcome.mode == settings.mode);
    }
    CHECK(h.net.count_to(4, Type::ServerWelcome) == 0);
    CHECK(h.last(2, Type::RoomInfo, game::read_room_info).settings.rules == settings.rules);
    CHECK(h.router.first().rules() == game::HouseRules{});
    h.tick(600);
    REQUIRE(h.phase(1) == Phase::Playing);
    h.net.clear();
    auto changed = settings;
    changed.spectators = false;
    changed.rules.time_limit = 10;
    h.send(1, changed);
    CHECK(h.net.disconnected.empty());
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.rules == settings.rules);
    h.join(5, "late", code);
    h.watch(6, {"late watcher", code});
    h.join(7, "also public");
    h.tick(1);
    for (const auto peer : {5u, 6u})
        CHECK(h.last(peer, Type::ServerWelcome, game::read_server_welcome).rules == settings.rules);
    CHECK(h.last(7, Type::ServerWelcome, game::read_server_welcome).rules == game::HouseRules{});
    h.tick(720);
    CHECK(h.phase(1) == Phase::Ended);
    CHECK(h.stats.size() == 0);
}

TEST_CASE("Settings freeze for a live match and reopen at the results screen", "[server][rooms]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.tick(600);
    REQUIRE(h.last(1, Type::MatchState, game::read_match_state).phase == game::MatchPhase::Playing);
    const game::RoomSettingsMsg settings{"maps/second.glb", Mode::Ffa};
    h.net.clear();
    h.send(1, settings);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.mode == Mode::Tdm);
    h.tick(18100);
    REQUIRE(h.last(1, Type::MatchState, game::read_match_state).phase == game::MatchPhase::Ended);
    CHECK(h.stats.size() == 0);
    h.send(1, settings);
    CHECK(h.last(2, Type::ServerWelcome, game::read_server_welcome).map == settings.map);
    CHECK(h.last(2, Type::MatchState, game::read_match_state).phase == game::MatchPhase::Warmup);
}

TEST_CASE("Ready-up waits past the ordinary timeout for the current humans only",
          "[server][rooms][series]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.watch(3, {"watcher", code});
    h.join(4, "public");
    game::RoomSettingsMsg settings{"maps/main.glb", Mode::Tdm, 1};
    settings.ready_up = true;
    h.send(1, settings);
    const auto guest = h.last(2, Type::ServerWelcome, game::read_server_welcome);
    h.act(2, Action::Ready);
    h.act(2, Action::Ready);  // duplicate within the toggle cooldown
    REQUIRE(h.competition().ready == game::ready_bit(guest.player_id));
    h.act(3, Action::Ready);
    h.act(4, Action::Ready);
    CHECK(h.net.count_to(3, Type::CompetitionState) == 0);
    CHECK(h.net.count_to(4, Type::CompetitionState) == 0);
    h.tick(3601);
    REQUIRE(h.phase() == Phase::Warmup);
    h.act(2, Action::Ready);
    CHECK(h.competition().ready == 0);
    h.tick(15);
    h.act(2, Action::Ready);
    h.leave(2);
    CHECK(h.competition().ready == 0);
    h.act(1, Action::Ready);
    // A join after the last ready request but before the next tick must
    // still be counted. It cannot inherit the previous occupant's bit.
    h.join(5, "replacement", code);
    CHECK(h.last(5, Type::ServerWelcome, game::read_server_welcome).player_id == guest.player_id);
    h.tick(1);
    CHECK(h.phase() == Phase::Warmup);
    h.act(5, Action::Ready);
    h.tick(1);
    CHECK(h.phase() == Phase::Playing);
    CHECK(h.competition(5).ready == 0);
}

TEST_CASE("Private vetoes validate the mode, channel, team and current pool before changing maps",
          "[server][rooms][series]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.watch(3, {"watcher", code});
    h.join(4, "public");
    h.net.clear();
    game::RoomSettingsMsg settings{"maps/main.glb", Mode::Ffa};
    settings.best_of = 1;
    h.send(1, settings);
    settings.mode = Mode::Survival;
    h.send(1, settings);
    settings.mode = Mode::Tdm;
    settings.overtime = true;
    h.send(1, settings);
    settings.overtime = false;
    h.send(2, settings);
    CHECK(h.net.count(Type::ServerWelcome) == 0);

    h.send(1, settings);
    REQUIRE(h.competition().stage == Stage::Ban);
    CHECK(h.competition().maps == std::vector<std::string>{"maps/main.glb", "maps/second.glb"});
    h.tick(601);
    REQUIRE(h.phase() == Phase::Warmup);
    h.net.clear();
    h.act(2, Action::Map);
    h.act(3, Action::Map);
    h.act(4, Action::Map);
    h.act(1, Action::Map, 2);
    eng::ByteWriter writer;
    game::write(writer, game::CompetitionActionMsg{Action::Map, 0});
    h.net.queue_message(1, {writer.data().begin(), writer.data().end()},
                        eng::NetChannel::Sequenced);
    h.pump();
    CHECK(h.net.sent.empty());
    h.act(1, Action::Map, 0);
    REQUIRE(h.competition(2).stage == Stage::Pick);
    CHECK(h.competition(2).turn == game::Team::B);
    h.act(1, Action::Map, 1);
    h.act(2, Action::Map, 0);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    h.act(2, Action::Map, 1);
    CHECK(h.competition().stage == Stage::Playing);
    CHECK(h.competition().picks == std::vector<std::uint8_t>{1});
    CHECK(h.last(2, Type::RoomInfo, game::read_room_info).settings.map == "maps/second.glb");
    CHECK(h.last(1, Type::ServerWelcome, game::read_server_welcome).map == "maps/second.glb");
    CHECK_FALSE(h.net.anything_sent_to(3));
    CHECK_FALSE(h.net.anything_sent_to(4));
    h.tick(599);
    CHECK(h.phase() == Phase::Warmup);
    h.tick(1);
    CHECK(h.phase() == Phase::Playing);
}

TEST_CASE("A bot-only side takes the first legal veto action without bypassing human ready-up",
          "[server][rooms][series]") {
    Rooms h;
    h.create_private(1);
    game::RoomSettingsMsg settings{"maps/main.glb", Mode::Tdm, 1};
    settings.best_of = 1;
    settings.ready_up = true;
    h.send(1, settings);
    const auto human = h.last(1, Type::ServerWelcome, game::read_server_welcome);
    REQUIRE(human.team == game::Team::B);
    h.act(1, Action::Ready);
    h.tick(1);
    REQUIRE(h.competition().stage == Stage::Pick);
    CHECK(h.competition().banned == 1);
    h.act(1, Action::Map, 1);
    h.tick(1);
    CHECK(h.phase() == Phase::Warmup);
    h.act(1, Action::Ready);
    h.tick(1);
    CHECK(h.phase() == Phase::Playing);
}

TEST_CASE("A series carries wins across maps, renews ready-up and ends on a majority",
          "[server][rooms][series]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.watch(3, {"watcher", code});
    game::RoomSettingsMsg settings{"maps/main.glb", Mode::Tdm};
    settings.best_of = 3;
    settings.ready_up = true;
    settings.pauses = true;
    h.send(1, settings);
    h.act(1, Action::Map, 0);
    h.act(2, Action::Map, 1);
    h.act(1, Action::Map, 0);
    REQUIRE(h.competition().stage == Stage::Playing);

    for (std::uint32_t map = 0; map < 2; ++map) {
        CAPTURE(map);
        CHECK(h.competition().index == map);
        CHECK(h.competition().score[0] == map);
        CHECK(h.competition().ready == 0);
        CHECK(h.competition().pauses[0] == 2);
        h.act(1, Action::Ready);
        h.tick(1);
        CHECK(h.phase() == Phase::Warmup);
        h.act(2, Action::Ready);
        h.tick(60);
        REQUIRE(h.phase() == Phase::Playing);
        h.act(1, Action::Pause);
        h.act(1, Action::Resume);
        CHECK(h.competition().pauses[0] == 1);
        // Give A the only kill on each map.
        const auto snapshot = h.last(1, Type::Snapshot, game::read_snapshot);
        REQUIRE(snapshot.players.size() == 2);
        game::InputCommand fire;
        fire.yaw = game::yaw_towards(snapshot.players[0].position, snapshot.players[1].position);
        fire.pitch = -0.075f;
        game::set_button(fire, game::Button::Fire, true);
        h.net.queue_message(1, test::input_bytes(map + 1, fire));
        h.pump();
        h.tick(60);
        REQUIRE(h.net.count_to(2, Type::PlayerDied) == 1);
        h.net.clear();
        h.tick(18000);
        REQUIRE(h.phase() == Phase::Ended);
        CHECK(h.competition(2).index == map);
        CHECK(h.competition(2).score[0] == map + 1);
        CHECK(h.competition(2).score[1] == 0);
        if (map == 0) {
            REQUIRE(h.competition().stage == Stage::Playing);
            h.party(1, Party::Join);
            h.party(1, Party::ReturnToLobby);
            CHECK_FALSE(h.roster(1).in_lobby);
            h.party(1, Party::PlayAgain);
            CHECK(h.competition().stage == Stage::Playing);
            auto reset = settings;
            reset.best_of = 0;
            h.send(1, reset);
            CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.best_of == 3);
            h.net.clear();
            h.tick(1200);
            REQUIRE(h.phase() == Phase::Warmup);
            const auto welcome = h.last(2, Type::ServerWelcome, game::read_server_welcome);
            CHECK(welcome.map == "maps/second.glb");
            CHECK(welcome.team == game::Team::B);
            // The delayed feed still shows map one, including its closing action.
            CHECK(h.net.count_to(3, Type::MapChange) == 0);
            CHECK(h.net.count_to(3, Type::ServerWelcome) == 0);
            h.tick(1800);
            CHECK(h.last(3, Type::MapChange, game::read_map_change).map == welcome.map);
            CHECK(h.net.count_to(3, Type::RoomInfo) == 0);
        }
    }
    REQUIRE(h.competition().stage == Stage::Finished);
    h.tick(1300);
    CHECK(h.phase() == Phase::Ended);
    // Even identical settings are accepted for the owner's rematch.
    settings.map = "maps/second.glb";
    h.send(1, settings);
    CHECK(h.phase() == Phase::Warmup);
    CHECK(h.competition().stage == Stage::Pick);
    CHECK(h.competition().score[0] == 0);
}

TEST_CASE("Pause charges are team-specific and only the creator can resume early",
          "[server][rooms][series]") {
    SECTION("A queued Search pause survives a resume request and a disconnect starts it now") {
        game::Arsenal arsenal;
        arsenal.weapons.resize(game::kMaxWeapons);
        arsenal.weapons[game::kKnifeSlot].melee = true;
        Rooms h{std::move(arsenal)};
        const auto code = h.create_private(1);
        h.join(2, "guest", code);
        game::RoomSettingsMsg settings{"maps/main.glb", Mode::Search};
        settings.pauses = true;
        settings.ready_up = true;
        h.send(1, settings);
        h.act(1, Action::Ready);
        h.act(2, Action::Ready);
        h.tick(1);
        REQUIRE(h.phase() == Phase::Playing);
        h.act(2, Action::Pause);
        h.act(1, Action::Resume);
        h.act(1, Action::Pause);
        CHECK(h.competition().pause_team == 1);
        CHECK(h.competition().pause_ticks == 0);
        h.leave(2);
        CHECK(h.competition().pause_ticks == game::kPauseTicks);
        CHECK(h.competition().pauses[0] == 2);
        CHECK(h.competition().pauses[1] == 1);
    }

    SECTION("Immediate pauses expire, consume one charge and survive owner reconnect") {
        Rooms h;
        const auto code = h.create_private(1, kSecret);
        h.join(2, "guest", code);
        h.watch(3, {"watcher", code});
        game::RoomSettingsMsg settings{"maps/main.glb", Mode::Tdm};
        settings.pauses = true;
        h.send(1, settings);
        h.act(2, Action::Pause);
        CHECK(h.competition().pauses[1] == 2);
        h.tick(600);
        REQUIRE(h.phase() == Phase::Playing);
        h.net.clear();
        h.act(3, Action::Pause);
        CHECK(h.net.sent.empty());
        h.act(2, Action::Pause);
        REQUIRE(h.competition().pause_ticks == game::kPauseTicks);
        CHECK(h.competition().pause_team == 1);
        CHECK(h.competition().pauses[1] == 1);
        CHECK(h.net.count_to(3, Type::CompetitionState) == 0);
        h.act(2, Action::Resume);
        h.act(1, Action::Pause);
        h.tick(60);
        CHECK(h.competition().pause_ticks == game::kPauseTicks - 60);
        CHECK(h.competition().pauses[0] == 2);
        h.act(1, Action::Resume);
        CHECK(h.competition(2).pause_team == game::kNoPlayer);
        h.act(2, Action::Pause);
        h.tick(game::kPauseTicks);
        CHECK(h.competition().pause_team == game::kNoPlayer);
        CHECK(h.competition().pauses[1] == 0);
        h.act(2, Action::Pause);
        CHECK(h.competition().pause_team == game::kNoPlayer);
        h.act(1, Action::Pause);
        CHECK(h.competition().pause_team == 0);
        CHECK(h.competition().pauses[0] == 1);
        h.act(1, Action::Resume);
        h.leave(1);
        CHECK(h.competition(2).pause_ticks == game::kPauseTicks);
        CHECK(h.competition(2).pauses[0] == 1);
        h.tick(17);
        h.join(4, "returned", code, false, kSecret);
        CHECK(h.competition(4).pause_ticks == game::kPauseTicks - 17);
        h.act(4, Action::Resume);
        CHECK(h.competition(2).pause_team == game::kNoPlayer);
    }
}

TEST_CASE("Private deaths, snapshots, voice and chat stay out of public play and stats",
          "[server][rooms]") {
    Rooms h;
    h.join(1, "public");
    const auto code = h.create_private(2);
    h.join(3, "guest", code);
    h.tick(660);
    const auto snapshot = h.last(2, Type::Snapshot, game::read_snapshot);
    REQUIRE(snapshot.players.size() == 2);
    CHECK(h.last(1, Type::Snapshot, game::read_snapshot).players.size() == 1);
    h.net.clear();
    h.send(2, game::ClientHello{"duplicate"});  // cannot switch into the public room
    h.send(2, game::ChatSendMsg{"hello"});
    h.send(2, game::VoiceFrameMsg{game::kNoPlayer, 1, {42}});
    CHECK(h.net.count_to(3, Type::ChatMessage) == 1);
    CHECK(h.net.count_to(3, Type::VoiceFrame) == 1);
    CHECK_FALSE(h.net.anything_sent_to(1));

    game::InputCommand fire;
    fire.yaw = game::yaw_towards(snapshot.players[0].position, snapshot.players[1].position);
    fire.pitch = -0.075f;  // chest height at eight metres
    game::set_button(fire, game::Button::Fire, true);
    h.net.queue_message(2, test::input_bytes(1, fire));
    h.pump();
    h.tick(60);
    CHECK(h.net.count_to(3, Type::PlayerDied) == 1);
    CHECK(h.net.count_to(1, Type::PlayerDied) == 0);
    CHECK(h.net.count_to(1, Type::Snapshot) == 20);
    CHECK_FALSE(h.net.used_broadcast());
    CHECK(h.stats.size() == 0);
    const auto status = h.router.status_json();
    CHECK_FALSE(status.contains("creator"));
    CHECK_FALSE(status.contains("guest"));
    CHECK_FALSE(status.contains(code));
}

TEST_CASE("Recording belongs to the permanent public room, including its initial bots",
          "[server][rooms]") {
    test::TempDir dir;
    const auto path = dir.file("public.replay");
    Rooms h{3, game::kMaxPlayers - 1, path};
    h.join(1, "first");
    h.join(2, "overflow");
    h.create_private(3);
    h.watch(4);
    h.net.queue_message(4, test::input_bytes(1, {}));
    h.pump();
    h.leave(4);
    h.tick(1);
    REQUIRE(h.router.first().write_replay());
    const auto replay = game::read_replay_file(path);
    REQUIRE(replay);
    REQUIRE(replay->events.size() == game::kMaxPlayers);
    CHECK(replay->events.front().add_bot == "bot1");
    eng::ByteReader reader{replay->events.back().event.data};
    REQUIRE(game::read_message_type(reader) == Type::ClientHello);
    const auto hello = game::read_client_hello(reader);
    REQUIRE(hello);
    CHECK(hello->name == "first");
}

TEST_CASE("Completed matches from both public rooms enter the archive, private matches stay out",
          "[server][rooms][replay][balance]") {
    std::vector<std::string> logs;
    std::vector<std::string> names;
    test::TempDir dir;
    game::ReplayArchive archive(dir.file("replays"), game::ReplayArchive::Access::ReadWrite);
    Rooms h{3, 0, std::nullopt, [&](const game::Replay& replay) {
                for (const auto& player : replay.players)
                    names.push_back(player.name);
            }};
    h.router.enable_balance([&](std::string_view match) { logs.emplace_back(match); });
    h.router.enable_archive(archive);
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    for (std::uint32_t peer = 1; peer <= game::kMaxPlayers; ++peer)
        h.join(peer, "first");
    h.join(20, "overflow");
    h.join(21, "overflow");
    for (std::uint32_t peer = 3; peer <= game::kMaxPlayers; ++peer)
        h.leave(peer);
    const auto code = h.create_private(30);
    h.join(31, "guest", code);
    for (int i = 0; i < 31; ++i) {
        h.net.clear();
        h.tick(600);
        if (i == 1) {
            for (auto peer : {1u, 20u, 30u}) {
                h.send(peer, game::ReportPlayerMsg{1, Why::Cheating, peer + 1});
                REQUIRE(h.notice(peer).kind == Notice::Reported);
            }
            const game::ReportStore pending(dir.path());
            REQUIRE(pending.reports().size() == 3);
            CHECK(pending.reports().front().replay.empty());
            CHECK(pending.reports()[1].replay.starts_with("pending-"));
            CHECK(pending.reports()[1].replay != pending.reports()[2].replay);
        }
    }
    h.tick(100);
    REQUIRE(h.last(30, Type::MatchState, game::read_match_state).phase == game::MatchPhase::Ended);
    CHECK(names == std::vector<std::string>{"first", "first", "overflow", "overflow"});
    const game::ReportStore saved(dir.path());
    REQUIRE(saved.reports().size() == 3);
    CHECK(saved.reports().front().replay.empty());
    for (const auto& report : saved.reports()) {
        if (report.room == 3)
            continue;
        REQUIRE(report.replay.ends_with(".replay"));
        const auto replay = game::read_replay_file(dir.file("replays") / report.replay);
        REQUIRE(replay);
        REQUIRE(replay->players.size() == 2);
        CHECK(replay->players.front().name == report.name);
    }
    h.router.flush_balance();
    REQUIRE(logs.size() == 2);
    for (const auto& log : logs) {
        CHECK(log.starts_with(R"({"type":"header")"));
        CHECK(log.contains(R"("humans":2)"));
        CHECK(log.contains(R"("type":"end")"));
        CHECK_FALSE(log.contains("overflow"));
    }
    h.watch(40);
    h.net.clear();
    h.send(40, game::VoteCastMsg{0});
    CHECK(h.net.count(Type::VoteTally) == 0);
    h.send(1, game::VoteCastMsg{0});
    CHECK(h.last(2, Type::VoteTally, game::read_vote_tally).choices.front().votes == 1);
    CHECK_FALSE(h.net.anything_sent_to(40));
}

TEST_CASE("A successful vote blocks both the target's address and profile",
          "[server][rooms][profile]") {
    Rooms h;
    h.join(1, "caller");
    h.join(2, "other");
    h.join(3, "target", {}, false, kSecret);
    h.send(1, game::ChatSendMsg{"/votekick target"});
    CHECK(h.net.disconnected.empty());
    h.send(2, game::ChatSendMsg{"/yes"});
    REQUIRE(h.net.disconnected == std::vector<std::uint32_t>{3});
    h.leave(3);
    h.net.addresses[4] = h.net.addresses[3];
    h.join(4, "alias", {}, true);
    CHECK(h.last(4, Type::ServerReject, game::read_server_reject).reason == Reason::Banned);
    h.join(5, "moved", {}, false, kSecret);
    CHECK(h.last(5, Type::ServerReject, game::read_server_reject).reason == Reason::Banned);
    CHECK(h.router.admin("unban 192.0.2.3", h.net));
    h.net.addresses[6] = h.net.addresses[3];
    h.join(6, "alias");
    CHECK(h.net.count_to(6, Type::ServerWelcome) == 1);
    h.join(7, "moved", {}, false, kSecret);
    CHECK(h.net.count_to(7, Type::ServerWelcome) == 1);
}

TEST_CASE("A console ban follows the profile across restarts until its address is unbanned",
          "[server][rooms][moderation][profile]") {
    test::TempDir dir;
    const auto bans = dir.file("bans");
    const auto words = dir.file("words");
    std::ofstream(words) << "bad\n";
    {
        Rooms h;
        h.router.enable_moderation(bans, words);
        h.join(1, "target", {}, false, kSecret);
        REQUIRE(h.router.admin("ban 1", h.net));
        REQUIRE(h.net.disconnected == std::vector<std::uint32_t>{1});
    }
    {
        std::ifstream file(bans);
        std::string line;
        REQUIRE(std::getline(file, line));
        CHECK(line.contains(eng::sha1_hex(kSecret)));
        CHECK_FALSE(line.contains(kSecret));
    }
    {
        Rooms h;
        h.router.enable_moderation(bans, words);
        h.join(2, "alias", {}, true, kSecret);
        CHECK(h.last(2, Type::ServerReject, game::read_server_reject).reason == Reason::Banned);
        h.join(3, "target", {}, false, kOtherSecret);
        CHECK(h.net.count_to(3, Type::ServerWelcome) == 1);
        REQUIRE(h.router.admin("unban 192.0.2.1", h.net));
    }
    Rooms restarted;
    restarted.router.enable_moderation(bans, words);
    restarted.join(4, "alias", {}, false, kSecret);
    CHECK(restarted.net.count_to(4, Type::ServerWelcome) == 1);
}

TEST_CASE("A private room owner can kick a guest without a quorum", "[server][rooms]") {
    Rooms h;
    const auto code = h.create_private(1);
    h.join(2, "guest", code);
    h.join(3, "guest");
    h.net.clear();
    h.send(1, game::ChatSendMsg{"/votekick guest"});
    REQUIRE(h.net.disconnected == std::vector<std::uint32_t>{2});
    CHECK_FALSE(h.net.anything_sent_to(3));
}

TEST_CASE("Default and blocked names get distinct guest labels for the player and their peers",
          "[server][rooms][moderation]") {
    test::TempDir dir;
    Rooms h;
    std::ofstream(dir.file("words")) << "forbidden\n";
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.join(1, "player", {}, false, kSecret);
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 0");
    h.join(2, "player", {}, false, kOtherSecret);
    CHECK(h.last(2, Type::PlayerJoined, game::read_player_joined).name == "Player 1");
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 1");
    h.join(3, "s.a.g.g.1.n");
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 2");
    h.join(4, "F0r-bidden");
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 3");
}

TEST_CASE("Health checks and browser smoke runs stay off public boards after a match",
          "[server][rooms][moderation][profile]") {
    Rooms h;
    // A higher-scoring legacy probe must not use up a leaderboard slot.
    h.stats.record_kill("smoketest");
    h.stats.record_kill("smoketest");
    h.stats.record_kill("Smoke");
    h.join(1, "smoketest");  // Health check, no profile.
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 0");
    h.join(2, "smoketest", {}, false, kSecret);  // Browser with a fresh profile.
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 1");
    h.tick(600);  // Public warmup.
    REQUIRE(h.phase() == Phase::Playing);
    h.net.clear();
    h.tick(18100);
    REQUIRE(h.phase() == Phase::Ended);
    const auto* profile = h.stats.find_profile(eng::sha1_hex(kSecret));
    REQUIRE(profile);
    CHECK(profile->matches == 1);
    CHECK(profile->name == "Player 1");
    CHECK(h.stats.size() == 3);
    const auto board = h.last(1, Type::Leaderboard, game::read_leaderboard);
    REQUIRE(board.entries.size() == 1);
    CHECK(board.entries.front().name == "Smoke");

    const auto saved = game::StatsStore::deserialize(h.stats.serialize());
    REQUIRE(saved);
    CHECK(saved->size() == 3);
    const auto first = saved->top(1);
    REQUIRE(first.size() == 1);
    CHECK(first.front().name == "Smoke");
    CHECK(saved->top(10).size() == 1);
}

TEST_CASE("Joining a public room only sends eligible saved names on both leaderboards",
          "[server][rooms][moderation][profile]") {
    test::TempDir dir;
    Rooms h;
    h.stats.record_kill("player");
    h.stats.record_kill("Player 0");
    h.stats.record_kill("SAGGIN");
    h.stats.record_rating("Forbidden", eng::sha1_hex(kSecret), {1600.0, 110.0, 10});
    h.stats.record_rating("PlayerOne", eng::sha1_hex(kOtherSecret), {1400.0, 110.0, 10});
    std::ofstream(dir.file("words")) << "forbidden\n";
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));

    h.join(1, "viewer");
    const auto board = h.last(1, Type::Leaderboard, game::read_leaderboard);
    REQUIRE(board.entries.size() == 1);
    CHECK(board.entries.front().name == "PlayerOne");
    REQUIRE(board.rated.size() == 1);
    CHECK(board.rated.front().name == "PlayerOne");
}

TEST_CASE("Authoritative display names, filtered chat and server mutes reach room peers",
          "[server][rooms]") {
    Rooms h;
    test::TempDir dir;
    std::ofstream(dir.file("words")) << "bad\n";
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.join(1, "b@d");
    CHECK(h.last(1, Type::PlayerJoined, game::read_player_joined).name == "Player 0");
    h.join(2, "friend");
    CHECK(h.last(2, Type::PlayerJoined, game::read_player_joined).name == "Player 0");
    h.send(1, game::ChatSendMsg{"B@D badge"});
    CHECK(h.last(2, Type::ChatMessage, game::read_chat_message).text == "*** badge");
    h.tick(game::kChatCooldownTicks + 1);
    REQUIRE(h.router.admin("mute 1", h.net));
    h.net.clear();
    h.send(1, game::ChatSendMsg{"hey"});
    h.send(1, game::VoiceFrameMsg{game::kNoPlayer, 1, {1, 2}});
    CHECK_FALSE(h.net.anything_sent_to(2));
    h.net.clear();
    REQUIRE(h.router.admin("suspects", h.net));
    CHECK(h.net.sent.empty());
    CHECK(h.net.disconnected.empty());
    REQUIRE(h.router.admin("say news", h.net));
    CHECK(h.last(2, Type::ChatMessage, game::read_chat_message).sender == game::kNoPlayer);
}

TEST_CASE("Spectator chat is filtered, rate limited and confined to the room's spectators",
          "[server][rooms][spectators][moderation]") {
    Rooms h;
    test::TempDir dir;
    std::ofstream(dir.file("words")) << "bad\n";
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.join(1, "player");
    h.watch(2, {" b@d ", {}, false, kSecret});
    h.watch(3, {"friend"});
    h.join(4, "alias", {}, false, kSecret);
    CHECK(h.last(4, Type::ServerReject, game::read_server_reject).reason == Reason::ProfileInUse);
    const auto code = h.create_private(5);
    h.watch(6, {"other", code});
    h.net.clear();
    h.send(2, game::ChatSendMsg{" B@D\n badge "});
    h.send(2, game::ChatSendMsg{"too fast"});
    CHECK(h.net.count(Type::ChatMessage) == 2);
    for (const auto peer : {2u, 3u}) {
        const auto message = h.last(peer, Type::ChatMessage, game::read_chat_message);
        CHECK(message.sender == game::kNoPlayer);
        CHECK(message.text == "Spectator: *** badge");
    }
    CHECK_FALSE(h.net.anything_sent_to(1));
    CHECK_FALSE(h.net.anything_sent_to(6));
    h.net.clear();
    h.send(1, game::ChatSendMsg{"players only"});
    CHECK_FALSE(h.net.anything_sent_to(2));
    CHECK_FALSE(h.net.anything_sent_to(3));

    h.tick(game::kChatCooldownTicks);
    h.send(2, game::ChatSendMsg{std::string(game::kMaxChatLength, 'a')});
    CHECK(h.last(3, Type::ChatMessage, game::read_chat_message).text.size() ==
          game::kMaxChatLength);
    REQUIRE(h.router.admin("mute 2", h.net));
    h.tick(game::kChatCooldownTicks);
    h.net.clear();
    h.send(2, game::ChatSendMsg{"muted"});
    CHECK(h.net.sent.empty());
    REQUIRE(h.router.admin("ban 2", h.net));
    h.watch(7, {"moved", code, false, kSecret});
    CHECK(h.last(7, Type::ServerReject, game::read_server_reject).reason == Reason::Banned);
}

TEST_CASE("Console changes preserve humans and only use configured maps", "[server][rooms]") {
    Rooms h;
    h.join(1, "kept");
    CHECK(h.router.admin("bots 3", h.net));
    CHECK(h.router.player_count() == 4);
    CHECK_FALSE(h.router.admin("map nowhere ffa", h.net));
    REQUIRE(h.router.admin("map second ffa", h.net));
    CHECK(h.router.first().map_name() == "maps/second.glb");
    CHECK(h.net.count_to(1, Type::ServerWelcome) == 2);
    CHECK(h.router.admin("bots 0", h.net));
    CHECK(h.router.player_count() == 1);
    CHECK(h.router.admin("ban 1 5", h.net));
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{1});
}

TEST_CASE("An in-flight report cannot target a new occupant of the same slot",
          "[server][rooms][reports]") {
    test::TempDir dir;
    Rooms h;
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.join(10, "reporter");
    h.join(11, "same");
    const auto previous = h.last(10, Type::PlayerJoined, game::read_player_joined);
    REQUIRE(previous.peer == 11);
    h.leave(11);
    h.join(12, "same", {}, false, kOtherSecret);
    const auto current = h.last(10, Type::PlayerJoined, game::read_player_joined);
    REQUIRE(current.peer == 12);
    REQUIRE(current.player_id == previous.player_id);
    REQUIRE(current.name == previous.name);
    h.send(10, game::ReportPlayerMsg{previous.player_id, Why::Abuse, previous.peer});
    CHECK(h.notice(10).kind == Notice::Denied);
    CHECK(game::ReportStore(dir.path()).reports().empty());

    // Stale requests do not consume the reporter's cooldown.
    h.send(10, game::ReportPlayerMsg{current.player_id, Why::Abuse, current.peer});
    CHECK(h.notice(10).kind == Notice::Reported);
    const game::ReportStore saved(dir.path());
    REQUIRE(saved.reports().size() == 1);
    CHECK(saved.reports().front().target == eng::sha1_hex(kOtherSecret));
}

TEST_CASE("Reports capture only the targeted player's filtered chat and throttle across reconnects",
          "[server][rooms][reports]") {
    test::TempDir dir;
    std::ofstream(dir.file("words")) << "bad\n";
    Rooms h{4, 1};
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.join(10, "reporter", {}, false, kSecret);
    h.join(11, "target", {}, false, kOtherSecret);
    h.watch(12);
    h.create_private(13);
    const auto reporter = h.last(10, Type::ServerWelcome, game::read_server_welcome).player_id;
    const auto slot = h.last(11, Type::ServerWelcome, game::read_server_welcome).player_id;
    const game::ReportPlayerMsg report{slot, Why::Abuse, 11};
    h.send(10, game::ReportPlayerMsg{reporter, Why::Other, 10});
    CHECK(h.notice(10).kind == Notice::Denied);
    h.send(10, game::ReportPlayerMsg{0, Why::Other, 11});  // Bot
    h.send(12, report);                                    // Spectator
    h.send(13, report);                                    // Target does not belong to this room
    CHECK(game::ReportStore(dir.path()).reports().empty());

    for (const auto* text : {"expired", "first", "second", " B@D\n badge "}) {
        h.send(11, game::ChatSendMsg{text});
        h.send(11, game::ChatSendMsg{"spam"});
        h.tick(game::kChatCooldownTicks);
    }
    h.send(10, game::ChatSendMsg{"elsewhere"});
    REQUIRE(h.router.admin("mute 11", h.net));
    h.send(11, game::ChatSendMsg{"muted"});
    h.net.clear();
    h.send(10, report);
    CHECK(h.notice(10).kind == Notice::Reported);
    CHECK(h.notice(10).reason == Why::Abuse);
    CHECK_FALSE(h.net.anything_sent_to(11));
    CHECK_FALSE(h.net.anything_sent_to(12));
    h.send(10, report);
    CHECK(h.notice(10).kind == Notice::SlowDown);
    h.leave(10);
    h.join(14, "renamed", {}, false, kSecret);
    h.send(14, report);
    CHECK(h.notice(14).kind == Notice::SlowDown);
    const game::ReportStore saved(dir.path());
    REQUIRE(saved.reports().size() == 1);
    const auto& row = saved.reports().front();
    CHECK(row.room == 1);
    CHECK(row.time > 0);
    CHECK(row.map == "maps/main.glb");
    CHECK(row.reason == Why::Abuse);
    CHECK(row.reporter == eng::sha1_hex(kSecret));
    CHECK(row.target == eng::sha1_hex(kOtherSecret));
    CHECK(row.name == "target");
    CHECK(row.chat == "first | second | *** badge");
    CHECK(h.router.admin("reports", h.net));
    h.tick(1800);
    h.send(14, report);
    CHECK(h.notice(14).kind == Notice::Reported);
    CHECK(game::ReportStore(dir.path()).reports().size() == 2);
}

TEST_CASE("The report queue drops the oldest evidence and only an admin can page or resolve it",
          "[server][rooms][reports]") {
    Rooms h;
    h.join(1, "moderator", {}, false, kSecret);
    h.join(2, "target");
    REQUIRE_FALSE(h.router.admin("admin add 2", h.net));
    for (std::uint32_t i = 0; i < game::ReportStore::kCap + 1; ++i) {
        const auto peer = i + 10;
        h.net.clear();
        h.join(peer, "guest");
        h.send(peer, game::ReportPlayerMsg{1, Why::OffensiveName, 2});
        REQUIRE(h.notice(peer).kind == Notice::Reported);
        h.leave(peer);
    }
    h.net.addresses[200] = h.net.addresses[10];
    h.join(200, "guest again");
    h.send(200, game::ReportPlayerMsg{1, Why::Other, 2});
    CHECK(h.notice(200).kind == Notice::SlowDown);
    h.send(2, game::AdminRequestMsg{Remote::Reports});
    h.send(2, game::AdminRequestMsg{Remote::Resolve, 2});
    CHECK(h.net.count(Type::AdminPage) == 0);
    CHECK(h.notice(2).kind == Notice::Denied);
    REQUIRE(h.router.admin("admin add 1", h.net));
    CHECK(h.notice(1).kind == Notice::AdminGranted);
    const auto latest = h.page(1, Remote::Reports);
    REQUIRE(latest.items.size() == game::kAdminPageSize);
    CHECK(latest.more);
    CHECK(latest.items.front().id == game::ReportStore::kCap + 1);
    CHECK(latest.items.front().title.contains("target"));
    CHECK(latest.items.front().detail.contains("maps/main.glb"));
    CHECK(h.net.count_to(2, Type::AdminPage) == 0);
    h.send(1, game::AdminRequestMsg{Remote::Reports, 1});
    CHECK(h.notice(1).kind == Notice::SlowDown);
    CHECK(h.net.count_to(1, Type::AdminPage) == 1);
    h.tick(6);
    constexpr auto last =
        static_cast<std::uint32_t>((game::ReportStore::kCap - 1) / game::kAdminPageSize);
    const auto oldest = h.page(1, Remote::Reports, last);
    REQUIRE(oldest.items.size() == game::kAdminPageSize);
    CHECK_FALSE(oldest.more);
    CHECK(oldest.items.back().id == 2);
    h.send(1, game::AdminRequestMsg{Remote::Resolve, 2});
    CHECK(h.notice(1).kind == Notice::Done);
    h.tick(6);
    CHECK(h.page(1, Remote::Reports, last).items.size() == game::kAdminPageSize - 1);
}

TEST_CASE("Remote actions require a currently trusted profile and use the process peer roster",
          "[server][rooms][moderation]") {
    Rooms h;
    h.join(10, "operator", {}, false, kSecret);
    h.create_private(20);
    h.watch(30);
    h.send(20, game::AdminRequestMsg{Remote::Kick, 10, Why::Cheating});
    CHECK(h.notice(20).kind == Notice::Denied);
    CHECK(h.net.disconnected.empty());
    REQUIRE(h.router.admin("admin add 10", h.net));
    eng::ByteWriter writer;
    game::write(writer, game::AdminRequestMsg{Remote::Kick, 20, Why::Abuse});
    h.net.queue_message(10, {writer.data().begin(), writer.data().end()},
                        eng::NetChannel::Sequenced);
    h.pump();
    CHECK(h.net.disconnected.empty());
    const auto online = h.page(10, Remote::Players);
    REQUIRE(online.items.size() == 3);
    CHECK(online.items[0].id == 10);
    CHECK_FALSE(online.items[0].detail.contains(kSecret));
    CHECK_FALSE(online.items[0].detail.contains(h.net.addresses[10]));
    CHECK(online.items[1].detail.contains("spectator"));
    CHECK(online.items[2].id == 20);
    h.send(10, game::AdminRequestMsg{Remote::Warn, 20, Why::Abuse});
    CHECK(h.notice(20).kind == Notice::Warned);
    CHECK(h.notice(20).reason == Why::Abuse);
    CHECK(h.notice(10).kind == Notice::Done);
    h.send(10, game::AdminRequestMsg{Remote::Kick, 20, Why::Cheating});
    CHECK(h.notice(10).kind == Notice::SlowDown);
    h.leave(10);
    h.watch(11, {"operator", {}, false, kSecret});
    CHECK(h.notice(11).kind == Notice::AdminGranted);
    h.send(11, game::AdminRequestMsg{Remote::Kick, 20, Why::Abuse});
    CHECK(h.notice(11).kind == Notice::SlowDown);
    CHECK(h.net.disconnected.empty());
    h.tick(60);
    h.send(11, game::AdminRequestMsg{Remote::Mute, 20});
    CHECK(h.last(20, Type::ChatMessage, game::read_chat_message).text.contains("muted"));
    h.tick(60);
    h.send(11, game::AdminRequestMsg{Remote::Kick, 20, Why::OffensiveName});
    CHECK(h.notice(20).kind == Notice::Kicked);
    CHECK(h.notice(20).reason == Why::OffensiveName);
    CHECK(h.net.disconnected == std::vector<std::uint32_t>{20});
    h.tick(60);
    const auto choices = h.page(11, Remote::Maps);
    REQUIRE(choices.items.size() == 2);
    h.send(11, game::AdminRequestMsg{Remote::Map, choices.items[1].id});
    CHECK(h.router.first().map_name() == "maps/second.glb");
    h.tick(60);
    h.send(11, game::AdminRequestMsg{Remote::Map, 99});
    CHECK(h.notice(11).kind == Notice::Denied);
    h.tick(60);
    REQUIRE(h.router.admin("admin remove 11", h.net));
    CHECK(h.notice(11).kind == Notice::AdminRevoked);
    h.net.clear();
    h.send(11, game::AdminRequestMsg{Remote::Kick, 30, Why::Abuse});
    h.send(11, game::AdminRequestMsg{Remote::Players});
    CHECK(h.notice(11).kind == Notice::Denied);
    CHECK(h.net.count(Type::AdminPage) == 0);
    CHECK(h.net.disconnected.empty());
}

TEST_CASE("Remote profile bans carry the reason across restarts and can be lifted by opaque ID",
          "[server][rooms][moderation][profile]") {
    test::TempDir dir;
    {
        Rooms h;
        h.router.enable_moderation(dir.file("bans"), dir.file("words"));
        h.join(1, "operator", {}, false, kSecret);
        h.join(2, "target", {}, false, kOtherSecret);
        REQUIRE(h.router.admin("admin add 1", h.net));
        h.send(1, game::AdminRequestMsg{Remote::BanProfile, 2, Why::Cheating, 30});
        CHECK(h.notice(1).kind == Notice::Done);
        CHECK(h.notice(2).kind == Notice::Banned);
        CHECK(h.notice(2).reason == Why::Cheating);
        CHECK(h.net.disconnected == std::vector<std::uint32_t>{2});
    }
    Rooms h;
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.join(2, "same address");
    CHECK(h.net.count_to(2, Type::ServerWelcome) == 1);
    h.join(3, "moved", {}, true, kOtherSecret);
    CHECK(h.notice(3).kind == Notice::Banned);
    CHECK(h.notice(3).reason == Why::Cheating);
    CHECK(h.last(3, Type::ServerReject, game::read_server_reject).reason == Reason::Banned);
    h.join(4, "operator", {}, false, kSecret);
    CHECK(h.notice(4).kind == Notice::AdminGranted);
    const auto bans = h.page(4, Remote::Bans);
    REQUIRE(bans.items.size() == 1);
    CHECK_FALSE(bans.items.front().title.contains(kOtherSecret));
    CHECK_FALSE(bans.items.front().detail.contains(kOtherSecret));
    h.send(4, game::AdminRequestMsg{Remote::Unban, bans.items.front().id});
    REQUIRE(h.notice(4).kind == Notice::Done);
    h.join(5, "back", {}, false, kOtherSecret);
    REQUIRE(h.net.count_to(5, Type::ServerWelcome) == 1);
    h.tick(60);
    h.send(4, game::AdminRequestMsg{Remote::Ban, 5, Why::Abuse, 1});
    CHECK(h.notice(5).kind == Notice::Banned);
    h.net.addresses[6] = h.net.addresses[5];
    h.join(6, "new profile");
    CHECK(h.notice(6).reason == Why::Abuse);
    CHECK(h.last(6, Type::ServerReject, game::read_server_reject).reason == Reason::Banned);
}

TEST_CASE("Shared maps travel from an editor to a second room and earn one vote per finisher",
          "[server][rooms][library]") {
    test::TempDir dir;
    Rooms h;
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    h.create_private(1, kSecret);
    const auto code = h.create_private(2, kOtherSecret);
    h.watch(3, {"viewer", code, false, "11111111111111111111111111111111"});
    h.join(4, "guest");
    auto map = game::starter_box_map();
    map.name = "Pump house";
    map.author = "Maker";
    map.modes = {Mode::Tdm};
    auto json = game::write_box_map(map);
    json.resize(game::kBoxMapBytes, ' ');
    const auto path = game::custom_map_path(json);
    h.net.clear();
    REQUIRE(h.publish(1, json) == Status::Ok);
    CHECK(h.net.count(Type::ServerWelcome) == 0);
    CHECK_FALSE(h.net.anything_sent_to(2));
    const auto listing = h.browse(4);
    REQUIRE(listing.items.size() == 1);
    CHECK(listing.items[0].map == path);
    CHECK(listing.items[0].name == map.name);
    CHECK(listing.items[0].author == map.author);
    CHECK(listing.items[0].modes == map.modes);
    CHECK_FALSE(listing.items[0].voted);
    CHECK_FALSE(listing.items[0].featured);
    CHECK_FALSE(listing.more);
    h.net.clear();
    REQUIRE(h.request(4, Library::Download, path) == Status::Ok);
    REQUIRE(h.net.sent.size() == game::kBoxMapBytes / game::kMapChunkBytes + 1);
    game::MapTransfer transfer;
    for (const auto& packet : h.net.sent) {
        CHECK(packet.peer == 4);
        CHECK(packet.reliable);
        CHECK(packet.channel == eng::NetChannel::Reliable);
        eng::ByteReader reader{packet.data};
        const auto type = game::read_message_type(reader);
        if (type == Type::LibraryResult)
            break;
        REQUIRE(type == Type::MapChunk);
        transfer.receive(reader);
    }
    CHECK(transfer.take(path) == json);
    CHECK(h.request(4, Library::Download, path) == Status::SlowDown);
    CHECK(h.request(2, Library::Vote, path) == Status::Denied);
    h.net.clear();
    game::RoomSettingsMsg settings{path, Mode::Tdm, 1};
    settings.ready_up = true;
    settings.rules.time_limit = 10;
    h.send(2, settings);  // No second upload
    h.tick(1);
    h.check_download(2, json);
    h.check_download(3, json);
    CHECK(h.net.count_to(4, Type::MapChunk) == 0);
    h.act(2, Action::Ready);
    h.tick(1);
    REQUIRE(h.phase(2) == Phase::Playing);
    h.tick(600);
    REQUIRE(h.phase(2) == Phase::Ended);
    h.join(5, "late", code, false, "22222222222222222222222222222222");
    CHECK(h.request(5, Library::Vote, path) == Status::Denied);
    CHECK(h.request(3, Library::Vote, path) == Status::Denied);
    CHECK(h.request(1, Library::Vote, path) == Status::Denied);
    REQUIRE(h.request(2, Library::Vote, path) == Status::Ok);
    h.tick(60);
    CHECK(h.request(2, Library::Vote, path) == Status::Duplicate);
    const auto popular = h.browse(2, Library::Popular);
    REQUIRE(popular.items.size() == 1);
    CHECK(popular.items[0].plays == 1);
    CHECK(popular.items[0].votes == 1);
    CHECK(popular.items[0].voted);
    CHECK_FALSE(h.browse(4).items.at(0).voted);
    CHECK(h.stats.size() == 0);
    {
        const game::MapLibrary saved(dir.file("maps"));
        const auto page = saved.list(Library::Popular, 0, eng::sha1_hex(kOtherSecret));
        REQUIRE(page.items == popular.items);
        CHECK(saved.json(path) == json);
    }

    REQUIRE(h.request(2, Library::Report, path, Why::OffensiveName) == Status::Ok);
    CHECK(h.request(2, Library::Report, path, Why::Other) == Status::SlowDown);
    const game::ReportStore reports(dir.path());
    REQUIRE(reports.reports().size() == 1);
    const auto& report = reports.reports().front();
    CHECK(report.target == eng::sha1_hex(kSecret));
    CHECK(report.reporter == eng::sha1_hex(kOtherSecret));
    CHECK(report.reason == Why::OffensiveName);
    CHECK(report.map == path);
    CHECK(report.name.contains(map.name));

    CHECK(h.request(1, Library::Remove, path) == Status::Denied);
    REQUIRE(h.router.admin("admin add 3", h.net));
    CHECK(h.page(3, Remote::Reports).items.at(0).detail.contains(path));
    h.net.clear();
    REQUIRE(h.request(3, Library::Remove, path) == Status::Ok);
    for (auto peer : {2u, 4u})
        CHECK(h.last(peer, Type::LibraryPage, game::read_library_page).items.empty());
    CHECK(h.request(4, Library::Download, path) == Status::Missing);
    CHECK(h.net.count_to(4, Type::MapChunk) == 0);
    CHECK(game::MapLibrary(dir.file("maps")).json(path).empty());
    h.send(1, settings);
    CHECK(h.last(1, Type::RoomInfo, game::read_room_info).settings.map == "maps/main.glb");
    h.tick(1200);
    CHECK(h.last(2, Type::RoomInfo, game::read_room_info).settings.map == "maps/main.glb");
}

TEST_CASE("Publishing consumes only the active creator's bounded, verified transfer",
          "[server][rooms][library]") {
    test::TempDir dir;
    std::ofstream(dir.file("words")) << "forbidden\n";
    Rooms h;
    h.router.enable_moderation(dir.file("bans"), dir.file("words"));
    const auto code = h.create_private(1, kSecret);
    h.watch(2, {"watcher", code, false, kOtherSecret});
    h.create_private(3);
    h.join(4, "public", {}, false, "11111111111111111111111111111111");
    auto map = game::starter_box_map();
    map.modes = {Mode::Tdm};
    const auto json = game::write_box_map(map);
    const auto path = game::custom_map_path(json);
    CHECK(h.publish(2, json) == Status::Denied);
    CHECK(h.publish(3, json) == Status::Denied);
    CHECK(h.publish(4, json) == Status::Denied);
    for (const auto& chunk : game::map_chunks(json))
        h.send(1, chunk);
    CHECK(h.request(1, Library::Publish, game::custom_map_path("{}")) == Status::Invalid);
    CHECK(h.publish(1, json) == Status::SlowDown);
    h.tick(300);
    CHECK(h.request(1, Library::Publish, path) == Status::Invalid);
    h.tick(300);
    const auto first = game::map_chunks(json).front();
    for (int i = 0; i < 17; ++i)
        h.send(1, first);
    CHECK(h.request(1, Library::Publish, path) == Status::Invalid);
    h.tick(300);
    for (const auto& chunk : game::map_chunks(json))
        h.send(1, chunk);
    h.tick(600);
    CHECK(h.request(1, Library::Publish, path) == Status::Invalid);
    h.tick(300);
    map.author = "forbidden";
    CHECK(h.publish(1, game::write_box_map(map)) == Status::Filtered);
    CHECK(h.browse(4).items.empty());
    h.tick(300);
    REQUIRE(h.publish(1, json) == Status::Ok);
    h.join(5, "guest", code);
    h.tick(600);
    REQUIRE(h.phase(1) == Phase::Playing);
    CHECK(h.publish(1, json) == Status::Denied);
    CHECK(h.browse(2).items.size() == 1);
}

TEST_CASE("Featured maps enter public votes and reach late players and delayed viewers",
          "[server][rooms][library][spectators]") {
    Rooms h;
    h.create_private(1, kSecret);
    auto map = game::starter_box_map();
    map.modes = {Mode::Tdm};
    const auto json = game::write_box_map(map);
    const auto path = game::custom_map_path(json);
    REQUIRE(h.publish(1, json) == Status::Ok);
    h.join(2, "moderator", {}, false, kOtherSecret);
    h.join(3, "player");
    CHECK(h.request(2, Library::Feature, path) == Status::Denied);
    REQUIRE(h.router.admin("admin add 2", h.net));
    for (int i = 0; i < 31; ++i) {
        h.net.clear();
        h.tick(600);
    }
    h.tick(100);
    REQUIRE(h.phase(2) == Phase::Ended);
    const auto option = [&]() -> std::optional<std::uint8_t> {
        const auto tally = h.last(3, Type::VoteTally, game::read_vote_tally);
        for (std::size_t i = 0; i < tally.choices.size(); ++i)
            if (tally.choices[i].map == path)
                return static_cast<std::uint8_t>(i);
        return std::nullopt;
    };
    CHECK_FALSE(option());
    REQUIRE(h.request(2, Library::Feature, path) == Status::Ok);
    REQUIRE(option());
    h.send(3, game::VoteCastMsg{*option()});
    h.tick(60);
    REQUIRE(h.request(2, Library::Unfeature, path) == Status::Ok);
    CHECK_FALSE(option());
    h.tick(60);
    REQUIRE(h.request(2, Library::Feature, path) == Status::Ok);
    REQUIRE(option());
    h.send(3, game::VoteCastMsg{*option()});
    h.net.clear();
    h.tick(h.router.first().intermission_ticks());
    REQUIRE(h.router.first().map_name() == path);
    CHECK(h.router.first().shared_json() == json);
    CHECK(h.net.count_to(1, Type::MapChunk) == 0);
    CHECK(h.net.count_to(3, Type::MapChunk) > 0);
    h.join(4, "late");
    h.check_download(4, json, true);
    h.watch(5);
    h.tick(1);
    CHECK(h.last(5, Type::ServerWelcome, game::read_server_welcome).map != path);
    CHECK(h.net.count_to(5, Type::MapChunk) == 0);
    h.tick(1803);
    CHECK(h.net.count_to(5, Type::MapChunk) > 0);
    h.watch(6);
    h.tick(1);
    h.check_download(6, json, true);
    REQUIRE(h.router.admin("admin remove 2", h.net));
    CHECK(h.request(2, Library::Remove, path) == Status::Denied);
    h.tick(60);
    REQUIRE(h.router.admin("admin add 2", h.net));
    REQUIRE(h.request(2, Library::Remove, path) == Status::Ok);
    CHECK(h.router.first().map_name() == path);
    CHECK(h.router.first().shared_json() == json);
    CHECK(h.request(3, Library::Download, path) == Status::Missing);
}
