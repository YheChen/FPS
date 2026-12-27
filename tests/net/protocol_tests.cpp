#include "game/shared/protocol.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/core/sha1.h"
#include "game/shared/attachments.h"
#include "game/shared/box_map.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/duel.h"
#include "game/shared/objectives.h"
#include "game/shared/player_class.h"
#include "game/shared/replay.h"
#include "game/shared/series.h"
#include "game/shared/traversal.h"
#include "game/shared/weapon.h"
#include "game/shared/zombies.h"
#include "tests/fuzz/message_seeds.h"

namespace {

constexpr std::size_t kClassBytes = 12;
constexpr std::size_t kSnapshotHeader = 28;  // full frame, including the type byte
constexpr std::size_t kEmptySnapshot =
    kSnapshotHeader + 11 + kClassBytes;  // TDM without players or pickups
constexpr auto kUnknownMode =
    static_cast<game::MatchMode>(static_cast<std::uint8_t>(game::kLastMatchMode) + 1u);

template <typename Message>
std::vector<std::uint8_t> encode(const Message& message) {
    eng::ByteWriter writer;
    game::write(writer, message);
    return {writer.data().begin(), writer.data().end()};
}

template <typename Decoder>
auto decode(std::span<const std::uint8_t> bytes, game::MessageType type, Decoder read) {
    eng::ByteReader r{bytes};
    if (game::read_message_type(r) != type) {
        return decltype(read(r)){};
    }
    return read(r);
}

template <typename Message, typename Decoder>
void check_framing(const Message& message, game::MessageType type, Decoder read) {
    auto bytes = encode(message);
    REQUIRE(decode(bytes, type, read).has_value());
    for (std::size_t cut = 1; cut < bytes.size(); ++cut) {
        CAPTURE(cut);
        CHECK_FALSE(decode(std::span{bytes}.first(cut), type, read).has_value());
    }
    bytes.push_back(0xff);
    CHECK_FALSE(decode(bytes, type, read).has_value());
}

// The reason byte used to go nowhere: the client logged it as an integer and
// showed every refusal as "server rejected the connection". It now decides
// behaviour -- VersionMismatch means wait for the other half of the deploy and
// retry, the others mean stop -- so the value has to survive the wire intact.
TEST_CASE("ServerReject carries which refusal it was", "[protocol]") {
    for (const game::RejectReason reason :
         {game::RejectReason::VersionMismatch, game::RejectReason::ServerFull,
          game::RejectReason::BadName, game::RejectReason::RoomNotFound, game::RejectReason::Banned,
          game::RejectReason::BadProfile, game::RejectReason::ProfileInUse,
          game::RejectReason::BadClass, game::RejectReason::SpectatorsOff}) {
        const auto bytes = encode(game::ServerReject{reason});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::ServerReject);
        const auto m = game::read_server_reject(r);
        REQUIRE(m.has_value());
        CHECK(m->reason == reason);
    }
    CHECK_FALSE(decode(encode(game::ServerReject{static_cast<game::RejectReason>(10)}),
                       game::MessageType::ServerReject, game::read_server_reject));
}

TEST_CASE("every reject reason has a name a player could read", "[protocol]") {
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::VersionMismatch)} ==
          "version mismatch");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::ServerFull)} ==
          "server full");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::BadName)} == "bad name");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::RoomNotFound)} ==
          "room not found");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::BadProfile)} ==
          "invalid profile code");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::ProfileInUse)} ==
          "profile already connected");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::BadClass)} ==
          "invalid class");
    CHECK(std::string_view{game::reject_reason_name(game::RejectReason::SpectatorsOff)} ==
          "spectators disabled");
    // A value off the end of the enum must still produce a string: this is
    // reached from a decoded packet, and the alternative is falling off the
    // end of a function that returns a pointer someone then prints.
    CHECK(std::string_view{game::reject_reason_name(static_cast<game::RejectReason>(200))} ==
          "unknown");
}

TEST_CASE("hello/welcome/joined/left round-trip", "[protocol]") {
    {
        const auto bytes = encode(game::ClientHello{"alice"});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::ClientHello);
        const auto m = game::read_client_hello(r);
        REQUIRE(m.has_value());
        CHECK(m->name == "alice");
        CHECK(m->secret.empty());
    }
    {
        game::ServerWelcome welcome;
        welcome.player_id = 3;
        welcome.server_tick = 12345;
        welcome.map = "maps/arena01.glb";
        welcome.team = game::Team::B;
        const auto bytes = encode(welcome);
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::ServerWelcome);
        const auto m = game::read_server_welcome(r);
        REQUIRE(m.has_value());
        CHECK(m->player_id == 3);
        CHECK(m->server_tick == 12345);
        CHECK(m->map == "maps/arena01.glb");
        CHECK(m->tick_rate == 60);
        CHECK(m->snapshot_rate == 20);
        // Team B, not the default. A field that defaults to the value under
        // test round-trips even when it is never written.
        CHECK(m->team == game::Team::B);
    }
    {
        auto bytes = encode(game::PlayerJoined{5, "bob", game::Team::B, true});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::PlayerJoined);
        const auto m = game::read_player_joined(r);
        REQUIRE(m.has_value());
        CHECK(m->player_id == 5);
        CHECK(m->name == "bob");
        CHECK(m->team == game::Team::B);
        CHECK(m->bot);
        CHECK(m->peer == 0);
        constexpr auto type = game::MessageType::PlayerJoined;
        constexpr auto read = game::read_player_joined;
        bytes[bytes.size() - 5] = 2;
        CHECK_FALSE(decode(bytes, type, read));
        CHECK_FALSE(
            decode(encode(game::PlayerJoined{5, "bob", game::Team::B, true, 1}), type, read));
        CHECK_FALSE(
            decode(encode(game::PlayerJoined{5, "bob", game::Team::B, false, 0}), type, read));
        const game::PlayerJoined human{5, "bob", game::Team::B, false, 0x81000005u};
        check_framing(human, type, read);
        const auto joined = decode(encode(human), type, read);
        REQUIRE(joined);
        CHECK_FALSE(joined->bot);
        CHECK(joined->peer == human.peer);
    }
    {
        const auto bytes = encode(game::PlayerLeft{2});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::PlayerLeft);
        CHECK(game::read_player_left(r)->player_id == 2);
    }
}

TEST_CASE("hello distinguishes Quick Play, creation and joining by code", "[protocol][rooms]") {
    constexpr auto type = game::MessageType::ClientHello;
    const auto read = [](eng::ByteReader& r) { return game::read_client_hello(r); };
    for (const auto& hello : {game::ClientHello{"alice"}, game::ClientHello{"alice", {}, true},
                              game::ClientHello{"alice", "AZQJ"}}) {
        check_framing(hello, type, read);
        const auto packet = decode(encode(hello), type, read);
        REQUIRE(packet);
        CHECK(packet->name == hello.name);
        CHECK(packet->room == hello.room);
        CHECK(packet->create_private == hello.create_private);
        CHECK_FALSE(packet->spectator);
        CHECK(packet->watch_room == 0);
    }
}

TEST_CASE("spectators can watch a public match or a private code without joining the replay",
          "[protocol][rooms][spectators]") {
    constexpr auto type = game::MessageType::ClientHello;
    const auto read = [](eng::ByteReader& r) { return game::read_client_hello(r); };
    for (const auto& hello : {game::ClientHello{"alice", {}, false, {}, {}, true},
                              game::ClientHello{"alice", {}, false, {}, {}, true, 0x12345678u},
                              game::ClientHello{"alice", "ABCD", false, {}, {}, true}}) {
        check_framing(hello, type, read);
        const auto bytes = encode(hello);
        CHECK_FALSE(game::valid_replay_message(bytes));
        const auto packet = decode(bytes, type, read);
        REQUIRE(packet);
        CHECK(packet->spectator);
        CHECK(packet->watch_room == hello.watch_room);
        CHECK(packet->room == hello.room);
        CHECK_FALSE(packet->create_private);
    }
}

TEST_CASE("a spectator welcome is slotless and reserved player ids stay invalid",
          "[protocol][rooms][spectators]") {
    constexpr auto type = game::MessageType::ServerWelcome;
    game::ServerWelcome welcome;
    welcome.map = "maps/arena01.glb";
    welcome.player_id = game::kNoPlayer;
    check_framing(welcome, type, game::read_server_welcome);
    const auto packet = decode(encode(welcome), type, game::read_server_welcome);
    REQUIRE(packet);
    CHECK(packet->player_id == game::kNoPlayer);
    welcome.player_id = game::kMaxPlayers;
    CHECK_FALSE(decode(encode(welcome), type, game::read_server_welcome));
    CHECK_FALSE(
        decode(encode(game::PlayerJoined{game::kNoPlayer, "alice", game::Team::A, false, 1}),
               game::MessageType::PlayerJoined, game::read_player_joined));
}

TEST_CASE("a malformed hello never falls back to Quick Play", "[protocol][rooms]") {
    const auto rejects = [](std::span<const std::uint8_t> bytes, game::RejectReason expected) {
        eng::ByteReader reader{bytes};
        REQUIRE(game::read_message_type(reader) == game::MessageType::ClientHello);
        auto reason = static_cast<game::RejectReason>(0);
        CHECK_FALSE(game::read_client_hello(reader, &reason));
        CHECK(reason == expected);
    };
    // A real v24 hello ends after the name. Check its version before trying to read the action.
    const std::uint8_t old[] = {1, 24, 0, 1, 'x'};
    rejects(old, game::RejectReason::VersionMismatch);
    const std::uint8_t before_profiles[] = {1, 26, 0, 1, 'x', 0};
    rejects(before_profiles, game::RejectReason::VersionMismatch);
    const std::uint8_t before_classes[] = {1, 28, 0, 1, 'x', 0, 0};
    rejects(before_classes, game::RejectReason::VersionMismatch);
    const std::uint8_t before_spectators[] = {1, 35, 0, 1, 'x', 0, 0, 0, 5, 1, 0};
    rejects(before_spectators, game::RejectReason::VersionMismatch);
    auto before_competition = encode(game::ClientHello{"alice"});
    before_competition[1] = 36;
    rejects(before_competition, game::RejectReason::VersionMismatch);
    rejects(encode(game::ClientHello{""}), game::RejectReason::BadName);
    rejects(encode(game::ClientHello{std::string(17, 'x')}), game::RejectReason::BadName);

    constexpr auto bad_room = game::RejectReason::RoomNotFound;
    for (const auto* code : {"A", "ABC", "ABCDE", "ABCI", "ABCO", "abcD", "AB2D", "AB-D"}) {
        CAPTURE(code);
        rejects(encode(game::ClientHello{"alice", code}), bad_room);
    }
    // A create request has no room code. Its next byte is the secret length.
    rejects(encode(game::ClientHello{"alice", "ABCD", true}), game::RejectReason::BadProfile);
    auto bytes = encode(game::ClientHello{"alice"});
    bytes.at(9) = 3;  // unknown action after the five-byte name
    rejects(bytes, bad_room);
    bytes.at(9) = 1;  // join with an empty code
    rejects(bytes, bad_room);
    bytes = encode(game::ClientHello{"alice"});
    bytes.at(bytes.size() - 5) = 2;  // spectator must be 0 or 1
    rejects(bytes, bad_room);
    rejects(encode(game::ClientHello{"alice", {}, true, {}, {}, true}), bad_room);
    rejects(encode(game::ClientHello{"alice", "ABCD", false, {}, {}, true, 1}), bad_room);
    rejects(encode(game::ClientHello{"alice", {}, false, {}, {}, false, 1}), bad_room);
}

TEST_CASE("profile hello carries the 16 raw bytes after any room code", "[protocol][profile]") {
    constexpr auto type = game::MessageType::ClientHello;
    const auto read = [](eng::ByteReader& r) { return game::read_client_hello(r); };
    const std::string secret = "00102030405060708090a0b0c0d0e0f0";
    for (const auto& hello : {game::ClientHello{"alice", {}, false, secret},
                              game::ClientHello{"alice", {}, true, secret},
                              game::ClientHello{std::string(16, 'x'), "ABCD", false, secret}}) {
        check_framing(hello, type, read);
        const auto bytes = encode(hello);
        REQUIRE(bytes.size() == (hello.room.empty() ? 44u : 60u));
        CHECK(game::valid_replay_message(bytes));
        const auto secret_start = bytes.size() - kClassBytes - 5 - game::kProfileSecretBytes;
        CHECK(bytes[secret_start - 1] == 16);
        for (std::size_t i = 0; i < 16; ++i)
            CHECK(bytes[secret_start + i] == i * 0x10u);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->room == hello.room);
        CHECK(decoded->create_private == hello.create_private);
        CHECK(decoded->secret == secret);
    }
}

TEST_CASE("a malformed profile never falls back to a guest", "[protocol][profile]") {
    const auto rejects = [](std::span<const std::uint8_t> bytes) {
        eng::ByteReader reader{bytes};
        REQUIRE(game::read_message_type(reader) == game::MessageType::ClientHello);
        auto reason = game::RejectReason::VersionMismatch;
        CHECK_FALSE(game::read_client_hello(reader, &reason));
        CHECK(reason == game::RejectReason::BadProfile);
    };
    for (const auto length : {1u, 15u, 17u, 32u, 255u}) {
        auto bytes = encode(game::ClientHello{"alice"});
        bytes.at(10) = static_cast<std::uint8_t>(length);  // secret length after room action
        bytes.insert(bytes.begin() + 11, length, 0);
        rejects(bytes);
    }
    for (const auto& invalid :
         {std::string(31, 'a'), std::string(33, 'a'), std::string(32, 'A'), std::string(32, 'g')}) {
        CHECK_FALSE(game::valid_profile_secret(invalid));
        rejects(encode(game::ClientHello{"alice", {}, false, invalid}));
    }
}

TEST_CASE("initial and next-spawn classes carry both gun builds",
          "[protocol][class][attachments]") {
    using Part = game::Attachment;
    constexpr game::PlayerClass choice{
        game::kRifleSlot,
        game::kPistolSlot,
        game::GrenadeKind::Flash,
        game::Perk::Hardline,
        {Part::Scope4x, Part::Suppressor, Part::Foregrip, Part::Extended},
        {Part::RedDot, Part::Compensator}};
    const game::ClassChoiceMsg request{choice};
    const auto bytes = encode(request);
    REQUIRE(bytes == std::vector<std::uint8_t>{38, 0, 5, 2, 3, 3, 4, 6, 7, 1, 5, 0, 0});
    constexpr auto type = game::MessageType::ClassChoice;
    check_framing(request, type, game::read_class_choice);
    const auto decoded = decode(bytes, type, game::read_class_choice);
    REQUIRE(decoded);
    CHECK(decoded->choice == choice);
    CHECK(game::valid_replay_message(bytes));

    const game::ClientHello hello{"alice", "ABCD", false, std::string(32, 'a'), choice};
    const auto initial = decode(encode(hello), game::MessageType::ClientHello,
                                [](eng::ByteReader& r) { return game::read_client_hello(r); });
    REQUIRE(initial);
    CHECK(initial->player_class == choice);
}

TEST_CASE("a forged class is rejected both at join and between spawns", "[protocol][class]") {
    game::PlayerClass choice;
    SECTION("secondary in the primary slot") {
        choice.primary = game::kPistolSlot;
    }
    SECTION("knife in the secondary slot") {
        choice.secondary = game::kKnifeSlot;
    }
    SECTION("unknown weapon") {
        choice.secondary = 255;
    }
    SECTION("double frag") {
        choice.tactical = game::GrenadeKind::Frag;
    }
    SECTION("unknown tactical") {
        choice.tactical = static_cast<game::GrenadeKind>(3);
    }
    SECTION("Gun Game's no-perk value") {
        choice.perk = game::Perk::None;
    }
    SECTION("unknown perk") {
        choice.perk = static_cast<game::Perk>(5);
    }
    SECTION("unknown attachment") {
        choice.primary_parts.grip = static_cast<game::Attachment>(255);
    }
    SECTION("suppressor in the optic slot") {
        choice.primary_parts.optic = game::Attachment::Suppressor;
    }
    SECTION("a pistol cannot take a rifle scope") {
        choice.secondary_parts.optic = game::Attachment::Scope4x;
    }
    SECTION("a launcher cannot take an extended magazine") {
        choice.secondary = game::kRocketSlot;
        choice.secondary_parts.magazine = game::Attachment::Extended;
    }
    CHECK_FALSE(decode(encode(game::ClassChoiceMsg{choice}), game::MessageType::ClassChoice,
                       game::read_class_choice));
    const auto hello = encode(game::ClientHello{"alice", {}, false, {}, choice});
    eng::ByteReader reader{hello};
    REQUIRE(game::read_message_type(reader) == game::MessageType::ClientHello);
    auto reason = game::RejectReason::VersionMismatch;
    CHECK_FALSE(game::read_client_hello(reader, &reason));
    CHECK(reason == game::RejectReason::BadClass);
}

TEST_CASE("profile progress carries XP, level-up, best wave, rank and badge",
          "[protocol][profile]") {
    constexpr auto type = game::MessageType::ProfileProgress;
    constexpr auto read = game::read_profile_progress;
    for (const auto& message : {game::ProfileProgressMsg{0, 0, false},
                                game::ProfileProgressMsg{7,
                                                         std::numeric_limits<std::uint32_t>::max(),
                                                         true,
                                                         game::kMaxSurvivalWave,
                                                         game::RankTier::Diamond,
                                                         4,
                                                         {3, 1, 2},
                                                         game::kAllCosmetics}}) {
        check_framing(message, type, read);
        const auto decoded = decode(encode(message), type, read);
        REQUIRE(decoded);
        CHECK(decoded->player_id == message.player_id);
        CHECK(decoded->xp == message.xp);
        CHECK(decoded->level_up == message.level_up);
        CHECK(decoded->best_wave == message.best_wave);
        CHECK(decoded->tier == message.tier);
        CHECK(decoded->badge == message.badge);
        CHECK(decoded->equipped == message.equipped);
        CHECK(decoded->owned == message.owned);
    }
    auto bytes = encode(game::ProfileProgressMsg{1, 500, true});
    REQUIRE(bytes.size() == 18);
    bytes[11] = 1;
    CHECK_FALSE(decode(bytes, type, read));  // locked choice
    bytes[11] = 0;
    bytes[15] = 2;
    CHECK_FALSE(decode(bytes, type, read));  // unknown ownership bit
    bytes[15] = 0;
    bytes[1] = game::kMaxPlayers;
    CHECK_FALSE(decode(bytes, type, read));
    bytes[1] = 1;
    bytes[6] = 2;
    CHECK_FALSE(decode(bytes, type, read));
    bytes[6] = 1;
    bytes[8] = 0xff;
    CHECK_FALSE(decode(bytes, type, read));
    bytes[8] = 0;
    bytes[9] = 6;
    CHECK_FALSE(decode(bytes, type, read));
    bytes[9] = 0;
    bytes[10] = 5;
    CHECK_FALSE(decode(bytes, type, read));
}

TEST_CASE("cosmetic requests contain only a checked choice or a spray edge",
          "[protocol][cosmetics]") {
    constexpr auto equip = game::MessageType::EquipCosmetics;
    const game::EquipCosmeticsMsg choice{{1, 2, 3}};
    check_framing(choice, equip, game::read_equip_cosmetics);
    auto bytes = encode(choice);
    REQUIRE(bytes.size() == 4);
    CHECK(bytes.front() == 45);
    const auto decoded = decode(bytes, equip, game::read_equip_cosmetics);
    REQUIRE(decoded);
    CHECK(decoded->equipped == choice.equipped);
    for (std::size_t i = 1; i < bytes.size(); ++i) {
        auto bad = bytes;
        bad[i] = 4;
        CHECK_FALSE(decode(bad, equip, game::read_equip_cosmetics));
    }
    check_framing(game::SprayRequestMsg{}, game::MessageType::SprayRequest,
                  game::read_spray_request);
    CHECK(encode(game::SprayRequestMsg{}) == std::vector<std::uint8_t>{46});
}

TEST_CASE("spray events require known artwork, finite coordinates and a unit wall normal",
          "[protocol][cosmetics]") {
    constexpr auto type = game::MessageType::SprayPlaced;
    constexpr auto read = game::read_spray_placed;
    const game::SprayPlacedMsg spray{2, {1.25f, -4.0f, 8.0f}, {0.6f, 0.0f, 0.8f}};
    check_framing(spray, type, read);
    const auto bytes = encode(spray);
    REQUIRE(bytes.size() == 26);
    CHECK(bytes.front() == 47);
    const auto decoded = decode(bytes, type, read);
    REQUIRE(decoded);
    CHECK(decoded->spray == spray.spray);
    CHECK(decoded->position == spray.position);
    CHECK(decoded->normal == spray.normal);
    auto bad = spray;
    bad.spray = 0;
    CHECK_FALSE(decode(encode(bad), type, read));
    bad.spray = 4;
    CHECK_FALSE(decode(encode(bad), type, read));
    bad = spray;
    bad.position.z = std::numeric_limits<float>::infinity();
    CHECK_FALSE(decode(encode(bad), type, read));
    for (const auto normal : {glm::vec3{0, 0, 0}, glm::vec3{0, 1, 0}, glm::vec3{2, 0, 0},
                              glm::vec3{std::numeric_limits<float>::quiet_NaN(), 0, 0}}) {
        bad = spray;
        bad.normal = normal;
        CHECK_FALSE(decode(encode(bad), type, read));
    }
}

TEST_CASE("ReportPlayer carries a room slot, a bounded reason and a nonzero connection ID",
          "[protocol][moderation]") {
    constexpr auto type = game::MessageType::ReportPlayer;
    constexpr auto read = game::read_report_player;
    using Reason = game::ReportReason;
    for (const auto reason :
         {Reason::Cheating, Reason::Abuse, Reason::OffensiveName, Reason::Other}) {
        const game::ReportPlayerMsg msg{game::kMaxPlayers - 1, reason, 0x81000002u};
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        REQUIRE(bytes.size() == 7);
        CHECK(bytes.front() == 48);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->player_id == msg.player_id);
        CHECK(decoded->reason == msg.reason);
        CHECK(decoded->peer == msg.peer);
        CHECK(game::report_reason_name(reason) != "Unknown");
    }
    CHECK_FALSE(
        decode(encode(game::ReportPlayerMsg{game::kMaxPlayers, Reason::Other, 1}), type, read));
    CHECK_FALSE(decode(encode(game::ReportPlayerMsg{0, static_cast<Reason>(4), 1}), type, read));
    CHECK_FALSE(decode(encode(game::ReportPlayerMsg{0, Reason::Other, 0}), type, read));
}

TEST_CASE("AdminRequest validates each action, target, reason and duration",
          "[protocol][moderation]") {
    constexpr auto type = game::MessageType::AdminRequest;
    constexpr auto read = game::read_admin_request;
    using Action = game::RemoteAction;
    using Reason = game::ReportReason;
    using Request = game::AdminRequestMsg;
    for (const auto& msg :
         {Request{Action::Players}, Request{Action::Reports, 65535}, Request{Action::Bans, 2},
          Request{Action::Maps, 1}, Request{Action::Warn, 0, Reason::Abuse},
          Request{Action::Kick, 72, Reason::OffensiveName}, Request{Action::Mute, 55},
          Request{Action::Ban, 123, Reason::Other, 1},
          Request{Action::BanProfile, 456, Reason::Cheating, 10080}, Request{Action::Unban, 54321},
          Request{Action::Map, 0}, Request{Action::Resolve, 4}}) {
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        REQUIRE(bytes.size() == 9);
        CHECK(bytes.front() == 49);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->action == msg.action);
        CHECK(decoded->target == msg.target);
        CHECK(decoded->reason == msg.reason);
        CHECK(decoded->minutes == msg.minutes);
    }
    for (const auto& invalid :
         {Request{static_cast<Action>(12)}, Request{Action::Players, 65536},
          Request{Action::Ban, 1, static_cast<Reason>(4), 2}, Request{Action::Ban, 1},
          Request{Action::BanProfile, 1, Reason::Other, 10081},
          Request{Action::Warn, 1, Reason::Other, 1}, Request{Action::Mute, 2, Reason::Abuse},
          Request{Action::Unban, 0}, Request{Action::Resolve, 0}}) {
        CHECK_FALSE(decode(encode(invalid), type, read));
    }
}

TEST_CASE("AdminPage bounds evidence text and rejects ambiguous rows", "[protocol][moderation]") {
    using Action = game::RemoteAction;
    using Page = game::AdminPageMsg;
    constexpr auto type = game::MessageType::AdminPage;
    constexpr auto read = game::read_admin_page;
    const Page full{Action::Reports,
                    42,
                    true,
                    {{1, "A", "one"},
                     {2, "B", ""},
                     {3, "C", "three"},
                     {4, std::string(64, 'D'), std::string(600, 'x')}}};
    for (const auto& msg : {full, Page{Action::Players, 0, false, {{0, "zero", ""}}},
                            Page{Action::Bans}, Page{Action::Maps, 65535}}) {
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        CHECK(bytes.front() == 50);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->page == msg.page);
        CHECK(decoded->index == msg.index);
        CHECK(decoded->more == msg.more);
        CHECK(decoded->items == msg.items);
    }
    auto bytes = encode(full);
    bytes[6] = 2;
    CHECK_FALSE(decode(bytes, type, read));
    auto oversized = full;
    oversized.items.push_back({5, "extra", ""});
    CHECK_FALSE(decode(encode(oversized), type, read));
    for (const auto& invalid :
         {Page{Action::Map}, Page{Action::Reports, 65536}, Page{Action::Players, 0, true},
          Page{Action::Bans, 0, false, {{0, "invalid", ""}}},
          Page{Action::Reports, 0, false, {{1, "A", ""}, {1, "B", ""}}},
          Page{Action::Players, 0, false, {{9, "", "empty"}}},
          Page{Action::Players, 0, false, {{9, "A\nB", "bad"}}},
          Page{Action::Players, 0, false, {{9, "name", "bad\x7f"}}},
          Page{Action::Maps, 0, false, {{0, std::string(65, 'x'), ""}}},
          Page{Action::Reports, 0, false, {{2, "title", std::string(601, 'x')}}}}) {
        CHECK_FALSE(decode(encode(invalid), type, read));
    }
}

TEST_CASE("ModerationNotice keeps reasons only for reports, warnings and removals",
          "[protocol][moderation]") {
    using Kind = game::ModerationKind;
    using Reason = game::ReportReason;
    using Notice = game::ModerationNoticeMsg;
    constexpr auto type = game::MessageType::ModerationNotice;
    constexpr auto read = game::read_moderation_notice;
    for (const auto msg :
         {Notice{Kind::AdminGranted}, Notice{Kind::AdminRevoked},
          Notice{Kind::Reported, Reason::Cheating}, Notice{Kind::Warned, Reason::Abuse},
          Notice{Kind::Kicked, Reason::OffensiveName}, Notice{Kind::Banned, Reason::Abuse},
          Notice{Kind::Done}, Notice{Kind::Denied}, Notice{Kind::SlowDown}}) {
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        REQUIRE(bytes.size() == 3);
        CHECK(bytes.front() == 51);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->kind == msg.kind);
        CHECK(decoded->reason == msg.reason);
    }
    CHECK_FALSE(decode(encode(Notice{static_cast<Kind>(9)}), type, read));
    CHECK_FALSE(decode(encode(Notice{Kind::Banned, static_cast<Reason>(4)}), type, read));
    CHECK_FALSE(decode(encode(Notice{Kind::AdminGranted, Reason::Cheating}), type, read));
}

TEST_CASE("LibraryRequest distinguishes browsing from actions on an exact JSON digest",
          "[protocol][library]") {
    using Action = game::LibraryAction;
    using Reason = game::ReportReason;
    using Request = game::LibraryRequestMsg;
    constexpr auto type = game::MessageType::LibraryRequest;
    constexpr auto read = game::read_library_request;
    const auto path = game::custom_map_path("map");
    for (const auto& msg :
         {Request{Action::Newest}, Request{Action::Popular, {}, 31}, Request{Action::Publish, path},
          Request{Action::Download, path}, Request{Action::Vote, path},
          Request{Action::Report, path, 0, Reason::OffensiveName}, Request{Action::Remove, path},
          Request{Action::Feature, path}, Request{Action::Unfeature, path}}) {
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        CHECK(bytes.front() == 52);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->action == msg.action);
        CHECK(decoded->map == msg.map);
        CHECK(decoded->page == msg.page);
        CHECK(decoded->reason == msg.reason);
    }
    for (const auto& invalid :
         {Request{static_cast<Action>(9), path}, Request{Action::Newest, path},
          Request{Action::Popular, {}, 32}, Request{Action::Publish},
          Request{Action::Download, path, 1}, Request{Action::Vote, path, 0, Reason::Abuse},
          Request{Action::Report, path, 0, static_cast<Reason>(4)},
          Request{Action::Remove, "maps/arena01.glb"},
          Request{Action::Feature, "maps/custom-" + std::string(40, 'A') + ".json"},
          Request{Action::Download, "../" + path.substr(3)},
          Request{Action::Download, path.substr(1)},
          Request{Action::Download, path.substr(0, 52) + ".jsonx"},
          Request{Action::Download, path.substr(0, 52) + ".jpeg"}}) {
        CHECK_FALSE(decode(encode(invalid), type, read));
    }
}

TEST_CASE("LibraryPage checks labels, unique paths and modes, counters and flags",
          "[protocol][library]") {
    using Action = game::LibraryAction;
    using Mode = game::MatchMode;
    using Page = game::LibraryPageMsg;
    constexpr auto type = game::MessageType::LibraryPage;
    constexpr auto read = game::read_library_page;
    const game::LibraryEntry entry{game::custom_map_path("a"),
                                   std::string(48, 'a'),
                                   "Maker",
                                   {Mode::Ctf, Mode::Tdm},
                                   100000,
                                   3,
                                   true,
                                   true};
    const Page single{Action::Newest, 31, false, {entry}};
    auto full = Page{Action::Popular, 2, true, {entry}};
    for (const auto key : {"b", "c", "d"})
        full.items.push_back({game::custom_map_path(key), "Map", "Author", {Mode::Ffa}});
    for (const auto& msg : {Page{}, full, single}) {
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        CHECK(bytes.front() == 53);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->order == msg.order);
        CHECK(decoded->page == msg.page);
        CHECK(decoded->more == msg.more);
        CHECK(decoded->items == msg.items);
    }
    const auto bytes = encode(single);
    for (const std::size_t field :
         std::array<std::size_t, 3>{4, bytes.size() - 2, bytes.size() - 1}) {
        auto invalid = bytes;
        invalid[field] = 2;
        CHECK_FALSE(decode(invalid, type, read));
    }
    auto overflow = full;
    overflow.items.push_back(entry);
    auto last = full;
    last.page = 31;
    for (const auto& invalid :
         {Page{Action::Publish}, Page{Action::Newest, 32}, Page{Action::Newest, 0, true},
          Page{Action::Popular, 0, false, {entry, entry}}, overflow, last}) {
        CHECK_FALSE(decode(encode(invalid), type, read));
    }
    const auto reject = [&](auto mutate) {
        auto bad = single;
        mutate(bad.items.front());
        CHECK_FALSE(decode(encode(bad), type, read));
    };
    reject([](auto& row) { row.map = "maps/arena01.glb"; });
    reject([](auto& row) { row.name.clear(); });
    reject([](auto& row) { row.name += 'b'; });
    reject([](auto& row) { row.author = "  "; });
    reject([](auto& row) { row.author = "a\nb"; });
    reject([](auto& row) { row.author.assign(49, 'x'); });
    reject([](auto& row) { row.modes.clear(); });
    reject([](auto& row) { row.modes.push_back(Mode::Ctf); });
    reject([](auto& row) { row.modes.push_back(kUnknownMode); });
    reject([](auto& row) { row.modes.resize(17); });
    reject([](auto& row) { row.votes = 0; });
}

TEST_CASE("LibraryResult uses a map for actions and no map for listing errors",
          "[protocol][library]") {
    using Action = game::LibraryAction;
    using Result = game::LibraryResultMsg;
    using Status = game::LibraryStatus;
    constexpr auto type = game::MessageType::LibraryResult;
    constexpr auto read = game::read_library_result;
    const auto path = game::custom_map_path("sample");
    for (const auto& msg :
         {Result{Action::Popular, Status::SlowDown}, Result{Action::Newest, Status::StorageError},
          Result{Action::Download, Status::Ok, path}, Result{Action::Report, Status::Missing, path},
          Result{Action::Publish, Status::Invalid, path},
          Result{Action::Publish, Status::Filtered, path},
          Result{Action::Publish, Status::Full, path}, Result{Action::Publish, Status::Limit, path},
          Result{Action::Vote, Status::Duplicate, path},
          Result{Action::Remove, Status::Denied, path}}) {
        check_framing(msg, type, read);
        const auto bytes = encode(msg);
        CHECK(bytes.front() == 54);
        const auto decoded = decode(bytes, type, read);
        REQUIRE(decoded);
        CHECK(decoded->action == msg.action);
        CHECK(decoded->status == msg.status);
        CHECK(decoded->map == msg.map);
    }
    for (const auto& invalid :
         {Result{Action::Popular, Status::Ok}, Result{Action::Newest, Status::SlowDown, path},
          Result{Action::Publish, Status::Invalid},
          Result{Action::Vote, Status::Ok, "maps/test.glb"},
          Result{Action::Remove, static_cast<Status>(10), path},
          Result{static_cast<Action>(9), Status::Denied, path}}) {
        CHECK_FALSE(decode(encode(invalid), type, read));
    }
}

TEST_CASE("Zombies settings accept up to three allies and reject a fourth", "[protocol][zombies]") {
    constexpr auto type = game::MessageType::RoomSettings;
    game::RoomSettingsMsg request{"maps/coldstore.glb", game::MatchMode::Zombies};
    for (std::uint8_t bots = 0; bots < game::kMaxPlayers; ++bots) {
        request.bots = bots;
        const auto decoded = decode(encode(request), type, game::read_room_settings);
        CHECK(decoded.has_value() == (bots <= 3));
        if (decoded)
            CHECK(decoded->bots == bots);
    }
}

TEST_CASE("challenge progress separates saved completions from new notices",
          "[protocol][challenges]") {
    constexpr auto type = game::MessageType::ChallengeProgress;
    constexpr auto read = game::read_challenge_progress;
    game::ChallengeProgressMsg message;
    auto& state = message.progress;
    state.day = 20'000;
    state.challenges[0] = game::challenge_definition(state.day, 0).goal;
    state.challenges[5] = game::challenge_definition(state.day, 5).goal;
    state.achievements[0] = game::achievement_definition(0).goal;
    state.earned[0] = state.day - 1;
    state.achievements.back() = game::achievement_definition(game::kAchievementCount - 1).goal;
    state.earned.back() = state.day;
    const auto initial = decode(encode(message), type, read);
    REQUIRE(initial);
    CHECK(initial->progress == state);
    CHECK(initial->completed == 0);

    message.completed =
        (std::uint64_t{1} << (game::kChallengeCount + game::kAchievementCount - 1)) | (1u << 5) |
        1u;
    const auto bytes = encode(message);
    REQUIRE(bytes.size() == 301);
    CHECK(bytes.front() == 44);
    check_framing(message, type, read);
    const auto decoded = decode(bytes, type, read);
    REQUIRE(decoded);
    CHECK(decoded->progress == state);
    CHECK(decoded->completed == message.completed);
}

TEST_CASE("challenge progress rejects bad dates, impossible counters and false notices",
          "[protocol][challenges]") {
    constexpr auto type = game::MessageType::ChallengeProgress;
    constexpr auto read = game::read_challenge_progress;
    game::ChallengeProgressMsg message;
    auto& state = message.progress;
    CHECK_FALSE(decode(encode(message), type, read));
    state.day = game::kLastChallengeDay + 1;
    CHECK_FALSE(decode(encode(message), type, read));
    state.day = 20'000;
    REQUIRE(decode(encode(message), type, read));

    SECTION("counters above goal") {
        state.challenges[3] = std::numeric_limits<std::uint16_t>::max();
        CHECK_FALSE(decode(encode(message), type, read));
        state.challenges[3] = 0;
        state.achievements[0] = std::numeric_limits<std::uint16_t>::max();
        CHECK_FALSE(decode(encode(message), type, read));
    }
    SECTION("achievement date missing, in the future or attached to an incomplete goal") {
        state.achievements[0] = game::achievement_definition(0).goal;
        CHECK_FALSE(decode(encode(message), type, read));
        state.earned[0] = state.day + 1;
        CHECK_FALSE(decode(encode(message), type, read));
        state.earned[0] = state.day;
        state.achievements[0] = 0;
        CHECK_FALSE(decode(encode(message), type, read));
    }
    SECTION("unfinished and unknown slots cannot trigger notices") {
        for (const auto bit : {0, 6, 45, 46, 49, 50, 63}) {
            message.completed = std::uint64_t{1} << bit;
            CHECK_FALSE(decode(encode(message), type, read));
        }
    }
    SECTION("an old achievement cannot trigger a new notice") {
        state.achievements[0] = game::achievement_definition(0).goal;
        state.earned[0] = state.day - 1;
        message.completed = 1u << 6;
        CHECK_FALSE(decode(encode(message), type, read));
    }
}

TEST_CASE("shared SHA-1 produces lowercase digest strings across block boundaries", "[profile]") {
    CHECK(eng::sha1_hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(eng::sha1_hex(std::string(64, 'a')) == "0098ba824b5c16427bd7a1122a5a442a25ec644d");
    CHECK(eng::sha1_hex("00112233445566778899aabbccddeeff") ==
          "2ab31b2b0c25d5f6cbc9e082f80ab7cd27ec6315");
}

TEST_CASE("party actions carry an intent and no client-supplied peer", "[protocol][party]") {
    using Action = game::PartyAction;
    constexpr auto type = game::MessageType::PartyAction;
    for (const auto action : {Action::Join, Action::Ready, Action::Leave, Action::LeaveTogether,
                              Action::PlayAgain, Action::ReturnToLobby}) {
        const game::PartyActionMsg msg{action};
        const auto packet = encode(msg);
        CHECK(packet.size() == 2);
        const auto decoded = decode(packet, type, game::read_party_action);
        REQUIRE(decoded);
        CHECK(decoded->action == action);
        check_framing(msg, type, game::read_party_action);
    }
    CHECK_FALSE(decode(encode(game::PartyActionMsg{static_cast<Action>(6)}), type,
                       game::read_party_action));
}

TEST_CASE("party rosters preserve peer identity and ready flags", "[protocol][party]") {
    constexpr auto type = game::MessageType::PartyState;
    const auto roundtrip = [&](const game::PartyStateMsg& msg) {
        check_framing(msg, type, game::read_party_state);
        const auto packet = encode(msg);
        CHECK(packet.size() == 3 + 5 * msg.members.size());
        const auto decoded = decode(packet, type, game::read_party_state);
        REQUIRE(decoded);
        CHECK(decoded->members == msg.members);
        CHECK(decoded->return_to_lobby == msg.return_to_lobby);
        CHECK(decoded->in_lobby == msg.in_lobby);
    };
    roundtrip({});
    roundtrip({{}, true});
    roundtrip({{{1, false}, {2, true}}, false, true});
    game::PartyStateMsg full;
    for (std::uint32_t i = 0; i < game::kMaxPlayers; ++i)
        full.members.push_back({0x80000001u + i, i % 2 != 0});
    roundtrip(full);
}

TEST_CASE("party rosters reject invalid peers, sizes and flag values", "[protocol][party]") {
    constexpr auto type = game::MessageType::PartyState;
    const auto rejects = [&](const game::PartyStateMsg& msg) {
        CHECK_FALSE(decode(encode(msg), type, game::read_party_state));
    };
    rejects({{{0, true}}});
    rejects({{{7, true}, {3, false}, {7, false}}});
    rejects({{{1, true}}, true});
    rejects({{}, false, true});
    rejects({{{1, true}}, true, true});
    game::PartyStateMsg too_many;
    for (std::uint32_t i = 0; i <= game::kMaxPlayers; ++i)
        too_many.members.push_back({i + 1u, false});
    rejects(too_many);

    auto packet = encode(game::PartyStateMsg{{{3, false}}});
    packet.back() = 2;
    CHECK_FALSE(decode(packet, type, game::read_party_state));
    packet = encode(game::PartyStateMsg{});
    packet[1] = 3;
    CHECK_FALSE(decode(packet, type, game::read_party_state));
}

TEST_CASE("private room settings and per-recipient room info round-trip", "[protocol][rooms]") {
    constexpr auto settings_type = game::MessageType::RoomSettings;
    constexpr auto info_type = game::MessageType::RoomInfo;
    const game::RoomSettingsMsg settings{"maps/arena04.glb",
                                         game::MatchMode::Search,
                                         game::kMaxPlayers - 1,
                                         3,
                                         false,
                                         true,
                                         5,
                                         true,
                                         true};
    const auto check_settings = [&](const game::RoomSettingsMsg& received) {
        CHECK(received.map == settings.map);
        CHECK(received.mode == settings.mode);
        CHECK(received.bots == settings.bots);
        CHECK(received.skill == settings.skill);
        CHECK_FALSE(received.spectators);
        CHECK(received.ready_up);
        CHECK(received.best_of == 5);
        CHECK(received.overtime);
        CHECK(received.pauses);
    };
    check_framing(settings, settings_type, game::read_room_settings);
    const auto request = decode(encode(settings), settings_type, game::read_room_settings);
    REQUIRE(request);
    check_settings(*request);
    for (bool owner : {false, true}) {
        const game::RoomInfoMsg info{"WXYZ", owner, settings};
        check_framing(info, info_type, game::read_room_info);
        const auto packet = decode(encode(info), info_type, game::read_room_info);
        REQUIRE(packet);
        CHECK(packet->code == info.code);
        CHECK(packet->owner == owner);
        check_settings(packet->settings);
    }
}

TEST_CASE("house rules arrive in room setup and the welcome for every player and spectator",
          "[protocol][rooms][rules]") {
    using Type = game::MessageType;
    const game::HouseRules rules{90,   8, 0.5f, 1.5f,  1.25f, 0.75f,
                                 2.0f, 8, true, false, false, true};
    game::RoomSettingsMsg request{"maps/arena01.glb", game::MatchMode::Ffa};
    request.rules = rules;
    const game::RoomInfoMsg info{"ABCD", false, request};
    check_framing(request, Type::RoomSettings, game::read_room_settings);
    check_framing(info, Type::RoomInfo, game::read_room_info);
    const auto settings = decode(encode(request), Type::RoomSettings, game::read_room_settings);
    const auto reply = decode(encode(info), Type::RoomInfo, game::read_room_info);
    REQUIRE(settings);
    REQUIRE(reply);
    CHECK(settings->rules == rules);
    CHECK(reply->settings.rules == rules);

    for (const auto id : {std::uint8_t{3}, game::kNoPlayer}) {
        game::ServerWelcome welcome;
        welcome.map = request.map;
        welcome.mode = request.mode;
        welcome.player_id = id;
        welcome.rules = rules;
        const auto joined = decode(encode(welcome), Type::ServerWelcome, game::read_server_welcome);
        REQUIRE(joined);
        CHECK(joined->rules == rules);
        CHECK(joined->mode == request.mode);
        for (std::size_t i = 1; i <= 4; ++i) {
            auto bytes = encode(welcome);
            bytes.at(bytes.size() - i) = 2;
            CHECK_FALSE(decode(bytes, Type::ServerWelcome, game::read_server_welcome));
        }
    }
}

TEST_CASE("invalid house rules are refused both before and after setup",
          "[protocol][rooms][rules]") {
    using Type = game::MessageType;
    const auto rejects = [](game::HouseRules rules, game::MatchMode mode = game::MatchMode::Tdm) {
        game::RoomSettingsMsg request{"maps/arena01.glb", mode};
        request.rules = rules;
        game::ServerWelcome welcome;
        welcome.map = request.map;
        welcome.rules = rules;
        welcome.mode = mode;
        CHECK_FALSE(decode(encode(request), Type::RoomSettings, game::read_room_settings));
        CHECK_FALSE(decode(encode(welcome), Type::ServerWelcome, game::read_server_welcome));
        CHECK_FALSE(decode(encode(game::RoomInfoMsg{"ABCD", true, request}), Type::RoomInfo,
                           game::read_room_info));
    };
    rejects({.time_limit = 9});
    rejects({.time_limit = 1801});
    rejects({.score_limit = 1001});
    rejects({.score_limit = 16}, game::MatchMode::Duel);
    rejects({.gravity_scale = std::numeric_limits<float>::quiet_NaN()});
    rejects({.jump_scale = std::numeric_limits<float>::infinity()});
    rejects({.speed_scale = 0.0f});
    rejects({.health_scale = 1.6f});
    rejects({.damage_scale = -1.0f});
    rejects({.weapons = 0});
    rejects({.weapons = 1}, game::MatchMode::Infected);
}

TEST_CASE("snapshot and weapon validation honor only the announced house rules",
          "[protocol][rules]") {
    using Type = game::MessageType;
    const game::HouseRules rules{.health_scale = 1.5f, .weapons = 8, .grenades = false};
    game::Snapshot snapshot;
    snapshot.server_tick = 1;
    snapshot.players.emplace_back().health = 150;
    snapshot.owned = 8;
    const auto read = [&](const game::HouseRules& config) {
        eng::ByteWriter writer;
        game::write_snapshot(writer, snapshot, 0, nullptr);
        eng::ByteReader reader{writer.data()};
        REQUIRE(game::read_message_type(reader) == Type::Snapshot);
        return game::read_snapshot_delta(reader, {}, 0, config);
    };
    CHECK_FALSE(read({}));
    REQUIRE(read(rules));
    snapshot.players.front().health = 151;
    CHECK_FALSE(read(rules));
    snapshot.players.front().health = 100;
    snapshot.owned = 9;
    CHECK_FALSE(read(rules));

    game::WeaponStatusMsg status;
    status.slot = game::kSniperSlot;
    status.owned = 8;
    status.quickdraw = true;
    const auto decode_status = [&](eng::ByteReader& r) {
        return game::read_weapon_status_for_rules(r, rules);
    };
    CHECK_FALSE(decode(encode(status), Type::WeaponStatus, game::read_weapon_status));
    CHECK(decode(encode(status), Type::WeaponStatus, decode_status));
    status.grenades = 1;
    CHECK_FALSE(decode(encode(status), Type::WeaponStatus, decode_status));
    status.grenades = 0;
    status.owned = 9;
    CHECK_FALSE(decode(encode(status), Type::WeaponStatus, decode_status));
}

TEST_CASE("room requests and replies enforce the same settings bounds", "[protocol][rooms]") {
    constexpr auto settings_type = game::MessageType::RoomSettings;
    constexpr auto info_type = game::MessageType::RoomInfo;
    const game::RoomSettingsMsg valid{std::string(64, 'x'), game::MatchMode::Ffa, 0, 0};
    const auto settings_bytes = encode(valid);
    const auto decoded = decode(settings_bytes, settings_type, game::read_room_settings);
    REQUIRE(decoded);
    CHECK(decoded->spectators);
    CHECK_FALSE(decoded->ready_up);
    CHECK(decoded->best_of == 0);
    CHECK_FALSE(decoded->overtime);
    CHECK_FALSE(decoded->pauses);
    CHECK(settings_bytes.size() == 103);
    for (const auto length : std::array<std::uint8_t, 3>{1, 3, 5}) {
        const game::RoomSettingsMsg series{valid.map, game::MatchMode::Tdm, 0, 1, true, false,
                                           length};
        const auto packet = decode(encode(series), settings_type, game::read_room_settings);
        REQUIRE(packet);
        CHECK(packet->best_of == length);
    }
    const auto rejects = [&](const game::RoomSettingsMsg& settings) {
        CHECK_FALSE(decode(encode(settings), settings_type, game::read_room_settings));
        CHECK_FALSE(decode(encode(game::RoomInfoMsg{"ABCD", false, settings}), info_type,
                           game::read_room_info));
    };
    rejects({""});
    rejects({std::string(65, 'x')});
    rejects({"../outside.glb"});
    rejects({"/maps/arena01.glb"});
    rejects({std::string("foo\0bar", 7)});
    rejects({valid.map, kUnknownMode});
    rejects({valid.map, valid.mode, game::kMaxPlayers, 0});
    rejects({valid.map, valid.mode, 0, 4});
    for (const auto length : std::array<std::uint8_t, 4>{2, 4, 7, 255}) {
        rejects({valid.map, game::MatchMode::Search, 0, 1, true, true, length});
    }

    for (const auto* code : {"", "ABC", "ABCDE", "OIAB", "AbCD"}) {
        CHECK_FALSE(
            decode(encode(game::RoomInfoMsg{code, false, valid}), info_type, game::read_room_info));
    }
    const auto info_bytes = encode(game::RoomInfoMsg{"ABCD", false, valid});
    CHECK(info_bytes.size() == 109);
    // All five trailing fields reject 2, including best_of between the flags.
    for (std::size_t offset = 1; offset <= 5; ++offset) {
        auto request = settings_bytes;
        request.at(request.size() - offset) = 2;
        CHECK_FALSE(decode(request, settings_type, game::read_room_settings));
        auto reply = info_bytes;
        reply.at(reply.size() - offset) = 2;
        CHECK_FALSE(decode(reply, info_type, game::read_room_info));
    }
    auto bytes = info_bytes;
    bytes[6] = 2;  // owner follows the type, code length and four letters
    CHECK_FALSE(decode(bytes, info_type, game::read_room_info));
}

TEST_CASE("competition actions carry only a request and an optional map index",
          "[protocol][rooms]") {
    using Action = game::CompetitionAction;
    using Request = game::CompetitionActionMsg;
    constexpr auto type = game::MessageType::CompetitionAction;
    for (const auto request :
         {Request{Action::Ready}, Request{Action::Map, 0}, Request{Action::Map, 15},
          Request{Action::Pause}, Request{Action::Resume}}) {
        check_framing(request, type, game::read_competition_action);
        const auto bytes = encode(request);
        CHECK(bytes.size() == 3);
        CHECK(decode(bytes, type, game::read_competition_action) == request);
    }
    for (const auto request :
         {Request{static_cast<Action>(4)}, Request{Action::Map, 16}, Request{Action::Ready, 1},
          Request{Action::Pause, 1}, Request{Action::Resume, 1}}) {
        CHECK_FALSE(decode(encode(request), type, game::read_competition_action));
    }
}

TEST_CASE("private competition updates round-trip through veto, play, pauses and results",
          "[protocol][rooms]") {
    constexpr auto type = game::MessageType::CompetitionState;
    game::CompetitionStateMsg state;
    const auto check = [&] {
        CHECK(decode(encode(state), type, game::read_competition_state) == state);
    };
    check();
    state.ready = 0x8001;
    state.pause_team = 0;  // Pending until the round ends, with no series configured.
    check();
    state.pause_team = game::kNoPlayer;
    state.stage = game::SeriesStage::Ban;
    for (std::size_t i = 0; i < game::kMaxSeriesMaps; ++i)
        state.maps.push_back(std::string(64, static_cast<char>('a' + i)));
    check();
    state.banned = 0xffe0;
    state.turn = game::Team::B;
    state.stage = game::SeriesStage::Pick;
    state.picks = {2, 4};
    check();
    state.stage = game::SeriesStage::Playing;
    state.turn = game::Team::A;
    state.picks = {2, 4, 0, 3, 1};
    state.score = {1, 2};
    state.index = 3;
    state.pauses = {2, 0};
    state.pause_team = 1;
    state.pause_ticks = 3600;
    check();
    CHECK(encode(state).size() == 1062);
    check_framing(state, type, game::read_competition_state);
    state.pause_team = game::kNoPlayer;
    state.pause_ticks = 0;
    state.score = {2, 2};  // The fourth result still refers to map index 3.
    check();
    state.index = 4;
    state.score = {3, 2};
    state.stage = game::SeriesStage::Finished;
    check();
    state.maps = {"a", "b"};
    state.banned = 0;
    state.picks = {0, 1, 1, 0, 1};  // A small rotation repeats after each full pass.
    check();
}

TEST_CASE("competition updates reject impossible rotations, scores and pause data",
          "[protocol][rooms]") {
    constexpr auto type = game::MessageType::CompetitionState;
    game::CompetitionStateMsg state;
    state.stage = game::SeriesStage::Playing;
    state.maps = {"a", "b", "c", "d"};
    state.banned = 8;
    state.picks = {1, 0, 2};
    state.score = {1, 0};
    state.index = 1;
    REQUIRE(decode(encode(state), type, game::read_competition_state));
    const auto rejects = [&](auto change) {
        auto bad = state;
        change(bad);
        CHECK_FALSE(decode(encode(bad), type, game::read_competition_state));
    };
    rejects([](auto& m) { m.stage = static_cast<game::SeriesStage>(5); });
    rejects([](auto& m) { m.stage = game::SeriesStage::Off; });
    rejects([](auto& m) { m.stage = game::SeriesStage::Ban; });
    rejects([](auto& m) { m.stage = game::SeriesStage::Pick; });
    rejects([](auto& m) { m.stage = game::SeriesStage::Finished; });
    rejects([](auto& m) { m.turn = static_cast<game::Team>(2); });
    rejects([](auto& m) { m.maps.clear(); });
    rejects([](auto& m) { m.maps[0] = "b"; });
    rejects([](auto& m) { m.maps[0].clear(); });
    rejects([](auto& m) { m.maps[0].assign(65, 'x'); });
    rejects([](auto& m) { m.maps[0] = "../outside.glb"; });
    rejects([](auto& m) { m.banned = 16; });
    rejects([](auto& m) { m.banned = 15; });
    rejects([](auto& m) { m.picks[0] = 4; });
    rejects([](auto& m) { m.picks[0] = 3; });
    rejects([](auto& m) { m.picks[0] = 0; });
    rejects([](auto& m) { m.picks.pop_back(); });
    rejects([](auto& m) { m.picks = {0, 1, 2, 0, 0}; });
    rejects([](auto& m) { m.index = 3; });
    rejects([](auto& m) { m.score = {0, 0}; });
    rejects([](auto& m) { m.score = {2, 0}; });
    rejects([](auto& m) { m.score = {0, 255}; });
    rejects([](auto& m) { m.pauses[0] = 3; });
    rejects([](auto& m) { m.pauses[1] = 3; });
    rejects([](auto& m) { m.pause_team = 2; });
    rejects([](auto& m) { m.pause_ticks = 1; });
    rejects([](auto& m) {
        m.pause_team = 1;
        m.pause_ticks = 3601;
    });
    auto bytes = encode(state);
    bytes.at(5) = 17;  // map count
    CHECK_FALSE(decode(bytes, type, game::read_competition_state));
    bytes = encode(state);
    bytes.at(16) = 6;  // pick count after four one-byte names and a ban mask
    CHECK_FALSE(decode(bytes, type, game::read_competition_state));
}

TEST_CASE("private map bytes round-trip in bounded ordered chunks", "[protocol][rooms]") {
    constexpr auto type = game::MessageType::MapChunk;
    const auto feed = [&](game::MapTransfer& transfer, const game::MapChunkMsg& chunk) {
        const auto bytes = encode(chunk);
        eng::ByteReader reader{bytes};
        REQUIRE(game::read_message_type(reader) == type);
        transfer.receive(reader);
        CHECK(reader.finished());
    };
    game::MapTransfer transfer;
    std::string json(game::kBoxMapBytes, 'a');
    json.back() = 'z';
    const auto path = game::custom_map_path(json);
    CHECK(path == "maps/custom-" + eng::sha1_hex(json) + ".json");
    CHECK(path.size() <= 64);
    const auto chunks = game::map_chunks(json);
    REQUIRE(chunks.size() == 8);
    for (const auto& chunk : chunks) {
        const auto message = decode(encode(chunk), type, game::read_map_chunk);
        REQUIRE(message);
        CHECK(message->total == json.size());
        CHECK(message->bytes == json.substr(message->offset, game::kMapChunkBytes));
        feed(transfer, chunk);
    }
    CHECK(transfer.take(path) == json);
    CHECK(transfer.take(path).empty());  // cannot replay a previous upload
    CHECK(game::map_chunks(json + "x").empty());

    feed(transfer, chunks[0]);
    CHECK(transfer.take(path).empty());
    feed(transfer, chunks[0]);
    feed(transfer, chunks[2]);  // a gap invalidates the prefix
    for (std::size_t i = 1; i < chunks.size(); ++i)
        feed(transfer, chunks[i]);
    CHECK(transfer.take(path).empty());
    feed(transfer, {2, 0, "{}"});
    CHECK(transfer.take(path).empty());  // wrong digest
    feed(transfer, {2, 0, "{}"});
    CHECK(transfer.take(game::custom_map_path("{}")) == "{}");
}

TEST_CASE("map chunks reject oversized, misaligned and inconsistent lengths", "[protocol][rooms]") {
    constexpr auto type = game::MessageType::MapChunk;
    check_framing(game::MapChunkMsg{8195, 8192, "abc"}, type, game::read_map_chunk);
    const auto rejects = [&](const game::MapChunkMsg& chunk) {
        CHECK_FALSE(decode(encode(chunk), type, game::read_map_chunk));
    };
    rejects({0, 0, ""});
    rejects({65537, 0, std::string(8192, 'x')});
    rejects({8192, 8192, "x"});
    rejects({10, 9, "x"});
    rejects({8194, 8192, "x"});
    rejects({8194, 8192, "xyz"});
    rejects({8193, 0, std::string(8193, 'x')});
    rejects({8193, 0, std::string(8191, 'x')});
}

TEST_CASE("input packet round-trips with reconstructed sequences", "[protocol]") {
    game::InputPacket packet;
    packet.newest_sequence = 100;
    packet.client_tick = 555;
    packet.view_tick = 272;
    packet.snapshot_ack = 288;
    for (int i = 0; i < 3; ++i) {
        game::InputCommand c;
        c.yaw = 0.5f + 0.1f * static_cast<float>(i);
        c.pitch = -0.3f;
        c.buttons = static_cast<std::uint8_t>(i + 1);
        packet.commands.push_back(c);
    }
    const auto bytes = encode(packet);
    eng::ByteReader r{{bytes.data(), bytes.size()}};
    REQUIRE(game::read_message_type(r) == game::MessageType::Input);
    const auto m = game::read_input_packet(r);
    REQUIRE(m.has_value());
    CHECK(m->newest_sequence == 100);
    CHECK(m->client_tick == 555);
    CHECK(m->view_tick == 272);
    CHECK(m->snapshot_ack == 288);
    CHECK(bytes.size() == 54);
    check_framing(packet, game::MessageType::Input, game::read_input_packet);
    REQUIRE(m->commands.size() == 3);
    CHECK(m->commands[0].sequence == 98);  // oldest first
    CHECK(m->commands[1].sequence == 99);
    CHECK(m->commands[2].sequence == 100);
    CHECK(m->commands[2].buttons == 3);
    CHECK(m->commands[0].yaw == Catch::Approx(0.5f));
}

TEST_CASE("inputs and owner corrections support all eight weapon slots", "[protocol][weapon]") {
    game::InputPacket packet;
    packet.newest_sequence = 1;
    auto& command = packet.commands.emplace_back();
    game::WeaponStatusMsg status;
    for (std::uint8_t slot = 0; slot < game::kMaxWeapons; ++slot) {
        command.weapon_slot = slot;
        const auto input =
            decode(encode(packet), game::MessageType::Input, game::read_input_packet);
        REQUIRE(input);
        CHECK(input->commands.front().weapon_slot == slot);
        status.slot = slot;
        status.owned = slot == game::kRocketSlot
                           ? game::class_weapons({game::kRifleSlot, game::kRocketSlot})
                           : std::uint8_t{0x7f};  // Search wallet with every purchasable slot
        const auto bytes = encode(status);
        CHECK(bytes.size() == 118 + kClassBytes);
        const auto correction =
            decode(bytes, game::MessageType::WeaponStatus, game::read_weapon_status);
        REQUIRE(correction);
        CHECK(correction->slot == slot);
        CHECK(correction->owned == status.owned);
    }
    command.weapon_slot = game::kMaxWeapons;
    status.slot = game::kMaxWeapons;
    CHECK_FALSE(decode(encode(packet), game::MessageType::Input, game::read_input_packet));
    CHECK_FALSE(decode(encode(status), game::MessageType::WeaponStatus, game::read_weapon_status));
}

TEST_CASE("streak input round-trips while reserved buttons are rejected", "[protocol][streak]") {
    game::InputPacket packet;
    packet.newest_sequence = 1;
    auto& command = packet.commands.emplace_back();
    game::set_button(command, game::Button::Streak, true);
    const auto read = [&] {
        return decode(encode(packet), game::MessageType::Input, game::read_input_packet);
    };
    const auto received = read();
    REQUIRE(received);
    REQUIRE(received->commands.size() == 1);
    CHECK(game::has_button(received->commands.front(), game::Button::Streak));
    command.buttons = 0x4000u;
    CHECK_FALSE(read());
    command.buttons = 0x8000u;
    CHECK_FALSE(read());
}

TEST_CASE("buy requests preserve use and movement in packets and replays", "[protocol][search]") {
    using Item = game::BuyItem;
    game::InputPacket packet;
    packet.newest_sequence = 1;
    auto& command = packet.commands.emplace_back();
    game::set_button(command, game::Button::Forward, true);
    game::set_button(command, game::Button::Use, true);
    game::set_button(command, game::Button::Streak, true);
    game::set_button(command, game::Button::Tactical, true);
    const auto actions = command.buttons;
    for (const auto item :
         {Item::Rifle, Item::Smg, Item::Shotgun, Item::Sniper, Item::Armor, Item::Grenade,
          Item::Smoke, Item::Flash, Item::Pistol, Item::Lmg, Item::None, static_cast<Item>(11)}) {
        game::set_buy_item(command, item);
        const auto decoded =
            decode(encode(packet), game::MessageType::Input, game::read_input_packet);
        game::Replay recording;
        recording.map_path = "maps/arena01.glb";
        recording.arsenal.weapons.emplace_back();
        recording.end_tick = 1;
        recording.events.push_back(
            {0, {eng::NetEvent::Type::Message, 1, eng::NetChannel::Sequenced, encode(packet)}});
        const auto replay = game::decode_replay(game::encode_replay(recording));
        if (item == static_cast<Item>(11)) {
            CHECK_FALSE(decoded);
            CHECK_FALSE(replay);
            continue;
        }
        REQUIRE(decoded);
        REQUIRE(decoded->commands.size() == 1);
        REQUIRE(replay);
        REQUIRE(replay->events.size() == 1);
        const auto played = decode(replay->events.front().event.data, game::MessageType::Input,
                                   game::read_input_packet);
        REQUIRE(played);
        REQUIRE(played->commands.size() == 1);
        const auto& received = decoded->commands.front();
        CHECK(game::buy_item(received) == item);
        CHECK(received.buttons == actions);
        CHECK(game::buy_item(played->commands.front()) == item);
        CHECK(received.buttons == played->commands.front().buttons);
    }
}

TEST_CASE("duel snapshots carry the round, including a draw, and a duel loadout",
          "[protocol][duel]") {
    CHECK(game::match_mode_from_name("1v1") == game::MatchMode::Duel);
    CHECK(game::match_mode_from_name(game::match_mode_name(game::MatchMode::Duel)) ==
          game::MatchMode::Duel);
    CHECK(game::round_mode(game::MatchMode::Duel));
    CHECK_FALSE(game::free_for_all(game::MatchMode::Duel));
    game::Snapshot snapshot;
    snapshot.objectives.mode = game::MatchMode::Duel;
    game::start_duel_round(snapshot.round, 4);
    snapshot.owned = game::duel_owned(game::duel_weapon(4));
    snapshot.perk = game::Perk::None;
    const auto freeze = decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(freeze);
    CHECK(freeze->round.phase == game::RoundPhase::Buy);
    CHECK(freeze->round.number == 4);
    CHECK(freeze->round.ticks == game::kDuelFreezeTicks);
    CHECK(freeze->owned == snapshot.owned);

    snapshot.round.phase = game::RoundPhase::Result;
    snapshot.round.reason = game::RoundReason::Draw;
    snapshot.round.ticks = game::kDuelResultTicks;
    const auto draw = decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(draw);
    CHECK(draw->round.reason == game::RoundReason::Draw);

    auto bytes = encode(snapshot);
    // Search has no draws.
    snapshot.objectives.mode = game::MatchMode::Search;
    snapshot.owned = 127;
    snapshot.perk = {};
    CHECK_FALSE(decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot));
    snapshot.objectives.mode = game::MatchMode::Duel;
    snapshot.owned = game::duel_owned(game::duel_weapon(4));
    snapshot.perk = game::Perk::None;
    // An out-of-range reason is still rejected.
    snapshot.round.reason =
        static_cast<game::RoundReason>(static_cast<std::uint8_t>(game::RoundReason::Draw) + 1u);
    CHECK_FALSE(decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot));
    CHECK_FALSE(bytes.empty());
}

TEST_CASE("search snapshots append public round state and private funds", "[protocol][search]") {
    game::Snapshot snapshot;
    snapshot.round = {game::RoundPhase::Planted,
                      game::RoundReason::None,
                      game::Team::B,
                      game::Team::A,
                      13,
                      2194,
                      game::kNoPlayer,
                      {-4.5f, 1.5f, 9.0f},
                      1,
                      6,
                      419};
    snapshot.money = 16000;
    const auto normal = encode(snapshot);
    const auto plain = decode(normal, game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(plain);
    CHECK(plain->money == 0);
    CHECK(plain->owned == snapshot.owned);
    snapshot.objectives.mode = game::MatchMode::Search;
    snapshot.owned = 127;
    const auto bytes = encode(snapshot);
    CHECK(bytes.size() == normal.size() + 26);
    const auto packet = decode(bytes, game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(packet);
    CHECK(packet->round.phase == game::RoundPhase::Planted);
    CHECK(packet->round.attackers == game::Team::B);
    CHECK(packet->round.number == 13);
    CHECK(packet->round.ticks == 2194);
    CHECK(packet->round.carrier == game::kNoPlayer);
    CHECK(packet->round.bomb == snapshot.round.bomb);
    CHECK(packet->round.site == 1);
    CHECK(packet->round.actor == 6);
    CHECK(packet->round.progress == 419);
    CHECK(packet->money == 16000);
    CHECK(packet->owned == 127);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    snapshot.round.phase = game::RoundPhase::Result;
    snapshot.round.reason = game::RoundReason::Detonated;
    snapshot.round.winner = game::Team::B;
    snapshot.round.ticks = 180;
    snapshot.round.actor = game::kNoPlayer;
    snapshot.round.progress = 0;
    const auto result = decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(result);
    CHECK(result->round.reason == game::RoundReason::Detonated);
    CHECK(result->round.winner == game::Team::B);
}

TEST_CASE("search snapshots validate phase-specific timers and round fields",
          "[protocol][search]") {
    game::Snapshot snapshot;
    snapshot.objectives.mode = game::MatchMode::Search;
    auto& round = snapshot.round;
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    REQUIRE(read());
    SECTION("invalid phase") {
        round.phase = static_cast<game::RoundPhase>(4);
    }
    SECTION("invalid reason") {
        round.reason = static_cast<game::RoundReason>(5);
    }
    SECTION("invalid attacking side") {
        round.attackers = static_cast<game::Team>(2);
    }
    SECTION("invalid winner") {
        round.winner = static_cast<game::Team>(2);
    }
    SECTION("zero round") {
        round.number = 0;
    }
    SECTION("buy timer") {
        round.ticks = 601;
    }
    SECTION("live timer") {
        round.phase = game::RoundPhase::Live;
        round.ticks = 6900;
        round.carrier = 7;
        REQUIRE(read());
        ++round.ticks;
    }
    SECTION("planted timer") {
        round.phase = game::RoundPhase::Planted;
        round.ticks = 2401;
    }
    SECTION("result timer") {
        round.phase = game::RoundPhase::Result;
        round.ticks = 181;
    }
    SECTION("carrier") {
        round.carrier = game::kMaxPlayers;
    }
    SECTION("position") {
        round.bomb.y = std::numeric_limits<float>::infinity();
    }
    SECTION("invalid site") {
        round.site = 2;
    }
    SECTION("actor") {
        round.actor = game::kMaxPlayers;
    }
    SECTION("progress") {
        round.progress = 421;
    }
    SECTION("money") {
        snapshot.money = 16001;
    }
    CHECK_FALSE(read());
}

TEST_CASE("Search overtime swaps sides every round and can score past seven",
          "[protocol][search]") {
    game::Snapshot snapshot;
    snapshot.objectives.mode = game::MatchMode::Search;
    for (const auto number : std::array<std::uint8_t, 9>{1, 6, 7, 12, 13, 14, 15, 254, 255}) {
        CAPTURE(number);
        snapshot.round.number = number;
        snapshot.round.attackers = number == 1 || number == 6 || number == 14 || number == 254
                                       ? game::Team::A
                                       : game::Team::B;
        const auto packet =
            decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
        REQUIRE(packet);
        CHECK(packet->round == snapshot.round);
        snapshot.round.attackers = game::other_team(snapshot.round.attackers);
        CHECK_FALSE(decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot));
    }
    const game::MatchStateMsg result{game::MatchPhase::Ended, 0, 9, 7, game::MatchMode::Search};
    const auto scores =
        decode(encode(result), game::MessageType::MatchState, game::read_match_state);
    REQUIRE(scores);
    CHECK(scores->score_a == 9);
    CHECK(scores->score_b == 7);
}

TEST_CASE("streak snapshots replicate warnings and sentries for a full lobby",
          "[protocol][streak]") {
    game::Snapshot snapshot;
    snapshot.streak = 12;
    snapshot.rewards = 7;
    snapshot.uav_ticks = 600;
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        snapshot.strikes.push_back({id, {-1.0f, 1.0f, 7.0f}, -3.14f, 120});
        snapshot.sentries.push_back({id, {3.0f, 0.0f, -5.5f}, 0.5f, 1800, 100});
    }
    snapshot.sentries[3].health = 1;
    snapshot.strikes[1].ticks = 1;
    const auto packet = decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(packet);
    CHECK(packet->streak == 12);
    CHECK(packet->rewards == 7);
    CHECK(packet->uav_ticks == 600);
    REQUIRE(packet->strikes.size() == game::kMaxPlayers);
    REQUIRE(packet->sentries.size() == game::kMaxPlayers);
    CHECK(packet->strikes[1].ticks == 1);
    CHECK(packet->strikes.back().owner == game::kMaxPlayers - 1);
    CHECK(packet->strikes.back().position.z == 7.0f);
    CHECK(packet->strikes[7].yaw == -3.14f);
    CHECK(packet->strikes[7].ticks == 120);
    CHECK(packet->sentries[3].owner == 3);
    CHECK(packet->sentries[3].position.z == -5.5f);
    CHECK(packet->sentries[3].yaw == 0.5f);
    CHECK(packet->sentries[3].ticks == 1800);
    CHECK(packet->sentries[3].health == 1);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
}

TEST_CASE("streak snapshots reject invalid deployments and timers", "[protocol][streak]") {
    game::Snapshot snapshot;
    snapshot.strikes.push_back({2, {}, 0.1f, 60});
    snapshot.sentries.push_back({2, {}, -0.1f, 900, 50});
    SECTION("reward mask") {
        snapshot.rewards = 8;
    }
    SECTION("UAV duration") {
        snapshot.uav_ticks = 601;
    }
    SECTION("duplicate strikes") {
        snapshot.strikes.push_back(snapshot.strikes[0]);
    }
    SECTION("duplicate sentries") {
        snapshot.sentries.push_back(snapshot.sentries[0]);
    }
    SECTION("invalid strike owner") {
        snapshot.strikes[0].owner = game::kMaxPlayers;
    }
    SECTION("invalid sentry owner") {
        snapshot.sentries[0].owner = game::kNoPlayer;
    }
    SECTION("strike direction") {
        snapshot.strikes[0].yaw = -3.16f;
    }
    SECTION("sentry direction") {
        snapshot.sentries[0].yaw = 3.16f;
    }
    SECTION("strike position") {
        snapshot.strikes[0].position.x = std::numeric_limits<float>::infinity();
    }
    SECTION("sentry position") {
        snapshot.sentries[0].position.y = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("expired strike") {
        snapshot.strikes[0].ticks = 0;
    }
    SECTION("long strike") {
        snapshot.strikes[0].ticks = 121;
    }
    SECTION("expired sentry") {
        snapshot.sentries[0].ticks = 0;
    }
    SECTION("long sentry") {
        snapshot.sentries[0].ticks = 1801;
    }
    SECTION("destroyed sentry") {
        snapshot.sentries[0].health = 0;
    }
    SECTION("excess health") {
        snapshot.sentries[0].health = 101;
    }
    auto bytes = encode(snapshot);
    // An empty TDM snapshot ends with strike, sentry and rocket counts.
    const auto strike_count_offset = encode(game::Snapshot{}).size() - 3;
    SECTION("excess strike count") {
        bytes.at(strike_count_offset) = game::kMaxPlayers + 1;
    }
    SECTION("excess sentry count") {
        bytes.at(strike_count_offset + 1 + 19) = game::kMaxPlayers + 1;
    }
    CHECK_FALSE(decode(bytes, game::MessageType::Snapshot, game::read_snapshot));
}

TEST_CASE("death events identify valid kill sources", "[protocol][streak]") {
    using Source = game::KillSource;
    for (const auto source : {Source::Weapon, Source::Grenade, Source::Airstrike, Source::Sentry,
                              Source::Rocket, Source::Zombie}) {
        const auto killer = source == Source::Zombie ? game::kNoPlayer : std::uint8_t{6};
        const game::PlayerDiedMsg event{2, killer, source};
        const auto packet =
            decode(encode(event), game::MessageType::PlayerDied, game::read_player_died);
        REQUIRE(packet);
        CHECK(packet->source == source);
        CHECK(packet->killer == killer);
        CHECK(packet->victim == 2);
        check_framing(event, game::MessageType::PlayerDied, game::read_player_died);
    }
    const game::PlayerDiedMsg invalid{2, 6, static_cast<Source>(6)};
    CHECK_FALSE(decode(encode(invalid), game::MessageType::PlayerDied, game::read_player_died));
}

TEST_CASE("death recap reports a single frozen exchange to its victim", "[protocol][recap]") {
    using Source = game::KillSource;
    constexpr auto type = game::MessageType::DeathRecap;
    for (const auto event : {
             game::DeathRecapMsg{3, Source::Weapon, game::kSmgSlot, 42.25f, 100.0f, 57.75f},
             game::DeathRecapMsg{1, Source::Grenade, 0, 0.0f, 100.0f, 0.0f},
             game::DeathRecapMsg{4, Source::Rocket, 0, game::kMaxRecapDamage, 200.0f, 225.0f},
             game::DeathRecapMsg{game::kNoPlayer, Source::Zombie, 0, 0.0f, 38.25f, 0.0f},
             game::DeathRecapMsg{game::kNoPlayer},
         }) {
        const auto packet = encode(event);
        REQUIRE(packet.size() == 16);
        const auto receipt = decode(packet, type, game::read_death_recap);
        REQUIRE(receipt);
        CHECK(receipt->killer == event.killer);
        CHECK(receipt->source == event.source);
        CHECK(receipt->weapon == event.weapon);
        CHECK(receipt->dealt == event.dealt);
        CHECK(receipt->received == event.received);
        CHECK(receipt->health == event.health);
        check_framing(event, type, game::read_death_recap);
    }
}

TEST_CASE("death recap rejects impossible identities, slots, sources and amounts",
          "[protocol][recap]") {
    using Source = game::KillSource;
    const auto rejects = [](const game::DeathRecapMsg& msg) {
        CHECK_FALSE(decode(encode(msg), game::MessageType::DeathRecap, game::read_death_recap));
    };
    rejects({game::kMaxPlayers});
    rejects({1, static_cast<Source>(6)});
    rejects({1, Source::Weapon, game::kMaxWeapons});
    rejects({1, Source::Grenade, game::kSmgSlot});
    rejects({1, Source::Zombie});
    rejects({game::kNoPlayer, Source::Zombie, 0, 1.0f});
    rejects({game::kNoPlayer, Source::Grenade, 0, 0.0f, 0.0f, 1.0f});
    rejects({1, Source::Weapon, 0, 0.0f, 0.0f, 225.25f});
    for (const auto bad :
         {-1.0f, game::kMaxRecapDamage + 1.0f, std::numeric_limits<float>::infinity(),
          std::numeric_limits<float>::quiet_NaN()}) {
        rejects({1, Source::Weapon, 0, bad});
        rejects({1, Source::Weapon, 0, 0.0f, bad});
        rejects({1, Source::Weapon, 0, 0.0f, 0.0f, bad});
    }
}

TEST_CASE("gunfire describes the parts actually used for this shot", "[protocol][attachments]") {
    using Part = game::Attachment;
    constexpr auto type = game::MessageType::FireEvent;
    game::FireEventMsg fire{2, game::kRifleSlot, 37, {1, 2, 3}, {{{1, 2, 1}, 3}}};
    fire.parts = {Part::Scope2x, Part::Suppressor, Part::Foregrip, Part::Extended};
    check_framing(fire, type, game::read_fire_event);
    const auto decoded = decode(encode(fire), type, game::read_fire_event);
    REQUIRE(decoded);
    CHECK(decoded->parts == fire.parts);
    fire.parts.grip = Part::Compensator;
    CHECK_FALSE(decode(encode(fire), type, game::read_fire_event));
    fire.parts = {Part::RedDot};
    fire.slot = game::kKnifeSlot;
    CHECK_FALSE(decode(encode(fire), type, game::read_fire_event));
}

TEST_CASE("only a knife fire event can carry a stab", "[protocol][weapon]") {
    constexpr auto type = game::MessageType::FireEvent;
    game::FireEventMsg attack{2, game::kKnifeSlot, 37, {1, 2, 3}, {{{1, 2, 1}, 3}}};
    for (const bool stab : {false, true}) {
        attack.stab = stab;
        check_framing(attack, type, game::read_fire_event);
        const auto event = decode(encode(attack), type, game::read_fire_event);
        REQUIRE(event);
        CHECK(event->slot == game::kKnifeSlot);
        CHECK(event->stab == stab);
        CHECK(event->input_sequence == 37);
        REQUIRE(event->rays.size() == 1);
        CHECK(event->rays.front().hit_player == 3);
    }
    auto malformed = encode(attack);
    malformed.back() = 2;
    CHECK_FALSE(decode(malformed, type, game::read_fire_event));
    attack.slot = game::kSniperSlot;
    attack.stab = true;
    CHECK_FALSE(decode(encode(attack), type, game::read_fire_event));
}

TEST_CASE("a rocket launch carries one velocity and no immediate hit", "[protocol][rocket]") {
    game::FireEventMsg launch{
        7, game::kRocketSlot, 0x12345678u, {1, 2, 3}, {{{1, 2, -27}, game::kNoPlayer}}};
    const auto read = [&] {
        return decode(encode(launch), game::MessageType::FireEvent, game::read_fire_event);
    };
    const auto event = read();
    REQUIRE(event);
    CHECK(event->input_sequence == launch.input_sequence);
    REQUIRE(event->rays.size() == 1);
    CHECK(event->rays.front().to == launch.rays.front().to);
    check_framing(launch, game::MessageType::FireEvent, game::read_fire_event);
    SECTION("already hit a player") {
        launch.rays.front().hit_player = 2;
    }
    SECTION("invalid speed") {
        launch.rays.front().to.z = -28;
    }
    SECTION("extra ray") {
        launch.rays.push_back(launch.rays.front());
    }
    SECTION("unknown weapon") {
        launch.slot = game::kMaxWeapons;
    }
    CHECK_FALSE(read());
}

TEST_CASE("snapshots carry two distinct rockets from each shooter", "[protocol][rocket]") {
    game::Snapshot snapshot;
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        snapshot.rockets.push_back({id, 17, {1, 2, 3}, {0, 0, -30}});
        snapshot.rockets.push_back({id, 234, {4, 5, 6}, {18, 24, 0}});
    }
    const auto bytes = encode(snapshot);
    constexpr auto header = kEmptySnapshot;
    CHECK(bytes.size() == header + game::kMaxRockets * 29);
    const auto packet = decode(bytes, game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(packet);
    REQUIRE(packet->rockets.size() == game::kMaxRockets);
    const auto& last = packet->rockets.back();
    CHECK(last.shooter == game::kMaxPlayers - 1);
    CHECK(last.input_sequence == 234);
    CHECK(last.position == snapshot.rockets.back().position);
    CHECK(last.velocity == snapshot.rockets.back().velocity);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    auto excess = bytes;
    ++excess.at(header - 1);
    excess.insert(excess.end(), bytes.begin() + header, bytes.begin() + header + 29);
    ++excess.at(bytes.size() + 1);  // keep the extra identity distinct
    CHECK_FALSE(decode(excess, game::MessageType::Snapshot, game::read_snapshot));
}

TEST_CASE("snapshots reject malformed live rockets", "[protocol][rocket]") {
    game::Snapshot snapshot;
    snapshot.rockets.push_back({2, 4, {5, 6, 7}, {0, 0, 30}});
    SECTION("duplicate shooter and sequence") {
        snapshot.rockets.push_back(snapshot.rockets.front());
    }
    SECTION("unknown shooter") {
        snapshot.rockets.front().shooter = game::kMaxPlayers;
    }
    SECTION("invalid position") {
        snapshot.rockets.front().position.x = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("invalid direction") {
        snapshot.rockets.front().velocity.y = std::numeric_limits<float>::infinity();
    }
    SECTION("impossible speed") {
        snapshot.rockets.front().velocity.z = 0;
    }
    CHECK_FALSE(decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot));
}

TEST_CASE("reliable rocket impacts identify the launch, position and tick", "[protocol][rocket]") {
    constexpr auto type = game::MessageType::RocketExploded;
    game::RocketExplodedMsg event{7, 0x12345678u, {5.5f, 1, -2}, 0x87654321u};
    const auto read = [&] { return decode(encode(event), type, game::read_rocket_exploded); };
    const auto decoded = read();
    REQUIRE(decoded);
    CHECK(encode(event).size() == 22);
    CHECK(decoded->shooter == 7);
    CHECK(decoded->input_sequence == event.input_sequence);
    CHECK(decoded->position == event.position);
    CHECK(decoded->tick == event.tick);
    check_framing(event, type, game::read_rocket_exploded);
    event.shooter = game::kMaxPlayers;
    CHECK_FALSE(read());
    event.shooter = 0;
    event.position.z = std::numeric_limits<float>::infinity();
    CHECK_FALSE(read());
}

TEST_CASE("snapshot round-trips", "[protocol]") {
    game::Snapshot snapshot;
    snapshot.server_tick = 999;
    snapshot.last_processed_input = 42;
    game::SnapshotPlayer p;
    p.player_id = 1;
    p.position = {1.0f, 2.0f, 3.0f};
    p.velocity = {-1.0f, 0.0f, 4.0f};
    p.yaw = 0.7f;
    p.pitch = -0.2f;
    p.flags = 1;
    snapshot.players.push_back(p);

    const auto bytes = encode(snapshot);
    eng::ByteReader r{{bytes.data(), bytes.size()}};
    REQUIRE(game::read_message_type(r) == game::MessageType::Snapshot);
    const auto m = game::read_snapshot(r);
    REQUIRE(m.has_value());
    CHECK(m->server_tick == 999);
    CHECK(m->last_processed_input == 42);
    REQUIRE(m->players.size() == 1);
    CHECK(m->players[0].position.y == 2.0f);
    CHECK(m->players[0].flags == 1);
}

std::vector<std::uint8_t> snapshot_bytes(const game::Snapshot& frame, std::uint8_t recipient,
                                         const game::Snapshot* base = nullptr) {
    eng::ByteWriter w;
    game::write_snapshot(w, frame, recipient, base);
    return {w.data().begin(), w.data().end()};
}

auto receive_snapshot(std::span<const std::uint8_t> bytes, std::uint8_t recipient,
                      std::span<const game::Snapshot> history = {},
                      std::size_t door_count = game::kMaxDoors) {
    return decode(bytes, game::MessageType::Snapshot, [&](eng::ByteReader& r) {
        return game::read_snapshot_delta(r, history, recipient, {}, door_count);
    });
}

game::Snapshot survival_snapshot() {
    game::Snapshot frame;
    frame.server_tick = 60;
    frame.objectives.mode = game::MatchMode::Survival;
    frame.objectives.objective_counts[0] = 2;
    frame.money = 16000;
    frame.players.resize(4);
    frame.players[1].player_id = 3;
    frame.players[1].flags = game::kFlagTeamB;
    frame.players[2].player_id = 7;
    frame.players[3].player_id = 15;
    frame.survival = {5, 15, 0, (1u << 7) | (1u << 15), 1u << 3};
    frame.survival.bleed_ticks[7] = 900;
    frame.survival.bleed_ticks[15] = 1;
    frame.survival.revive_ticks[15] = 180;
    return frame;
}

TEST_CASE("Survival snapshots replace wave, timer pairs and wallet together",
          "[protocol][survival][snapshot]") {
    const auto base = survival_snapshot();
    check_framing(base, game::MessageType::Snapshot, game::read_snapshot);
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->objectives == base.objectives);
    CHECK(full->survival == base.survival);
    CHECK(full->money == base.money);

    auto next = base;
    next.server_tick += 3;
    const auto delta = [&] { return snapshot_bytes(next, 0, &base); };
    CHECK(delta().size() == 20);
    SECTION("funds change alone") {
        next.money -= 200;
        CHECK(delta().size() == 20 + 13 + 2 * 4);
    }
    SECTION("revival clears inherited timers") {
        next.objectives.objective_counts[0]++;
        next.survival.down_mask = 1u << 7;
        next.survival.bleed_ticks[15] = 0;
        next.survival.revive_ticks[15] = 0;
    }
    SECTION("a break carries no stale downed or boss slots") {
        next.survival = {5, 0, 1200};
        CHECK(delta().size() == 20 + 13);
    }
    SECTION("hidden boss") {
        next.players.erase(next.players.begin() + 1);
        CHECK_FALSE(receive_snapshot(delta(), 0, {&*full, 1}));  // stale inherited mask
        next.survival.boss_mask = 0;
    }
    const auto got = receive_snapshot(delta(), 0, {&*full, 1});
    REQUIRE(got);
    CHECK(got->objectives == next.objectives);
    CHECK(got->survival == next.survival);
    CHECK(got->money == next.money);
}

TEST_CASE("Survival rejects impossible waves, timers and slot masks",
          "[protocol][survival][snapshot]") {
    auto frame = survival_snapshot();
    auto& view = frame.survival;
    const auto read = [&] { return receive_snapshot(snapshot_bytes(frame, 0), 0); };
    REQUIRE(read());
    SECTION("wave") {
        view.wave = game::kMaxSurvivalWave;
        view.remaining = 64005;
        REQUIRE(read());
        ++view.wave;
        game::MatchStateMsg state;
        state.mode = game::MatchMode::Survival;
        state.score_a = view.wave;
        CHECK_FALSE(decode(encode(state), game::MessageType::MatchState, game::read_match_state));
    }
    SECTION("too many enemies for this wave") {
        ++view.remaining;
    }
    SECTION("break") {
        view.break_ticks = 1201;
    }
    SECTION("bled out") {
        view.bleed_ticks[7] = 0;
    }
    SECTION("bleed timer") {
        view.bleed_ticks[7] = 901;
    }
    SECTION("revive progress") {
        view.revive_ticks[15] = 181;
    }
    SECTION("funds") {
        frame.money = 16001;
    }
    SECTION("absent casualty") {
        frame.players.pop_back();
    }
    SECTION("downed enemy") {
        frame.players[2].flags = game::kFlagTeamB;
    }
    SECTION("downed boss") {
        view.boss_mask = 1u << 15;
    }
    SECTION("friendly boss") {
        view.boss_mask = 1;
    }
    SECTION("two bosses") {
        frame.players[0].flags = game::kFlagTeamB;
        view.boss_mask |= 1;
    }
    SECTION("boss outside every fifth wave") {
        view.wave = 6;
    }
    CHECK_FALSE(read());
}

TEST_CASE("weapon changes and owner class updates have independent delta masks",
          "[protocol][snapshot][attachments]") {
    using Part = game::Attachment;
    game::Snapshot base;
    base.server_tick = 3;
    base.players.emplace_back();
    base.players.emplace_back().player_id = 1;
    base.players.back().parts = {Part::Scope4x, Part::Suppressor};
    base.active_class.secondary_parts.optic = Part::RedDot;
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    REQUIRE(full->players.size() == 2);
    CHECK(full->players[1].parts == base.players[1].parts);
    CHECK(full->active_class == base.active_class);

    auto next = base;
    next.server_tick += 3;
    const auto delta = [&] { return snapshot_bytes(next, 0, &base); };
    const auto read = [&] { return receive_snapshot(delta(), 0, {&*full, 1}); };
    SECTION("only the held gun and its parts are public") {
        next.players[1].slot = game::kPistolSlot;
        next.players[1].parts = {Part::RedDot};
        CHECK(delta().size() == 20 + 2 + 5);
        const auto received = read();
        REQUIRE(received);
        REQUIRE(received->players.size() == 2);
        CHECK(received->players[1].slot == game::kPistolSlot);
        CHECK(received->players[1].parts == next.players[1].parts);
        CHECK(received->active_class == base.active_class);
    }
    SECTION("a change to only the owner's holstered build replaces inventory") {
        next.active_class.secondary_parts = {};
        CHECK(delta().size() == 20 + 6 + kClassBytes);
        const auto received = read();
        REQUIRE(received);
        CHECK(received->active_class == next.active_class);
        REQUIRE(received->players.size() == 2);
        CHECK(received->players[1].parts == base.players[1].parts);
    }
    SECTION("unknown weapon even without parts") {
        next.players[1].slot = game::kMaxWeapons;
        next.players[1].parts = {};
        CHECK_FALSE(read());
    }
    SECTION("active slot and parts must agree") {
        next.players[1].slot = game::kKnifeSlot;
        CHECK_FALSE(read());
    }
    SECTION("private state validates both builds") {
        next.active_class.secondary_parts.grip = Part::Foregrip;
        CHECK_FALSE(read());
    }
}

TEST_CASE("snapshots keep the owner exact and round remote poses to the nearest step",
          "[protocol][snapshot]") {
    constexpr float pi = std::numbers::pi_v<float>;
    game::Snapshot frame;
    frame.server_tick = 3;
    game::SnapshotPlayer p;
    p.position = {-127.9989f, 2.1337f, 127.9959f};
    p.velocity = {-3.9437f, 0.016f, 9.5678f};
    p.yaw = 1.234567f;
    p.pitch = -1.412345f;
    frame.players.push_back(p);
    p.player_id = 15;
    frame.players.push_back(p);
    const auto bytes = snapshot_bytes(frame, 15);
    CHECK(bytes.size() == kEmptySnapshot + 28 + 44);
    const auto got = receive_snapshot(bytes, 15);
    REQUIRE(got);
    REQUIRE(got->players.size() == 2);
    const auto& owner = got->players.back();
    CHECK(owner.player_id == 15);
    CHECK(owner.position == p.position);
    CHECK(owner.velocity == p.velocity);
    CHECK(owner.yaw == p.yaw);
    CHECK(owner.pitch == p.pitch);
    const auto& other = got->players.front();
    CHECK(other.player_id == 0);
    for (int i = 0; i < 3; ++i) {
        CHECK(std::abs(other.position[i] - p.position[i]) <= 1.0f / 512.0f);
        CHECK(std::abs(other.velocity[i] - p.velocity[i]) <= 1.0f / 512.0f);
    }
    CHECK(std::abs(other.yaw - p.yaw) <= 0.000049f);
    CHECK(std::abs(other.pitch - p.pitch) <= 0.000025f);
    CHECK_FALSE(receive_snapshot(bytes, 0));  // cannot reconcile another player's frame

    auto& remote = frame.players.front();
    remote.position = {-129.0f, 0.0f, 128.0f};
    remote.velocity = {128.0f, -128.0f, -0.5f};
    remote.yaw = 8.0f * pi + 0.5f;
    remote.pitch = -pi / 2.0f;
    const auto edge = receive_snapshot(snapshot_bytes(frame, 15), 15);
    REQUIRE(edge);
    const auto& saturated = edge->players.front();
    CHECK(saturated.position == glm::vec3{-128.0f, 0.0f, 32767.0f / 256.0f});
    CHECK(saturated.velocity == glm::vec3{32767.0f / 256.0f, -128.0f, -0.5f});
    CHECK(saturated.yaw == Catch::Approx(0.5f).margin(0.00005f));
    CHECK(saturated.pitch == -pi / 2.0f);
}

TEST_CASE("All 64 breakable slots survive full, delta and restore snapshots",
          "[protocol][breakables]") {
    game::Snapshot first;
    first.server_tick = 10;
    first.broken = (std::uint64_t{1} << 63) | 1;
    constexpr auto observer = game::kNoPlayer;
    const auto full = receive_snapshot(snapshot_bytes(first, observer), observer);
    REQUIRE(full);
    CHECK(full->broken == first.broken);
    auto next = first;
    ++next.server_tick;
    const auto delta = [&] { return snapshot_bytes(next, observer, &*full); };
    CHECK(delta().size() == 20);
    for (auto mask : {first.broken, ~std::uint64_t{0}, std::uint64_t{0}}) {
        next.broken = mask;
        auto bytes = delta();
        auto frame = receive_snapshot(bytes, observer, {&*full, 1});
        REQUIRE(frame);
        CHECK(frame->broken == mask);
        CHECK(bytes.size() == (mask == first.broken ? 20 : 28));
        bytes.pop_back();
        CHECK_FALSE(receive_snapshot(bytes, observer, {&*full, 1}));
    }
}

TEST_CASE("Door snapshots replace all open slots independently of broken cover",
          "[protocol][snapshot][doors]") {
    game::Snapshot first;
    first.server_tick = 10;
    first.broken = 1;
    first.open_doors = 0x80000001u;
    constexpr auto observer = game::kNoPlayer;
    const auto full_bytes = snapshot_bytes(first, observer);
    const auto full = receive_snapshot(full_bytes, observer);
    REQUIRE(full);
    CHECK(full->open_doors == first.open_doors);
    CHECK(full->broken == first.broken);
    for (std::size_t cut = kSnapshotHeader - 4; cut < kSnapshotHeader; ++cut)
        CHECK_FALSE(receive_snapshot(std::span{full_bytes}.first(cut), observer));

    auto next = first;
    ++next.server_tick;
    for (const auto mask : {0x80000001u, 0xffffffffu, 0u}) {
        next.open_doors = mask;
        auto bytes = snapshot_bytes(next, observer, &*full);
        auto frame = receive_snapshot(bytes, observer, {&*full, 1});
        REQUIRE(frame);
        CHECK(frame->open_doors == mask);
        CHECK(frame->broken == first.broken);
        CHECK(bytes.size() == (mask == first.open_doors ? 20 : 24));
        bytes.push_back(0);
        CHECK_FALSE(receive_snapshot(bytes, observer, {&*full, 1}));
        bytes.pop_back();
        while (bytes.size() > 20) {
            bytes.pop_back();
            CHECK_FALSE(receive_snapshot(bytes, observer, {&*full, 1}));
        }
    }
}

TEST_CASE("Door state cannot refer to a slot outside the current map", "[protocol][doors]") {
    CHECK(game::valid_door_mask(0, 0));
    CHECK_FALSE(game::valid_door_mask(1, 0));
    CHECK(game::valid_door_mask(5, 3));
    CHECK_FALSE(game::valid_door_mask(8, 3));
    CHECK_FALSE(game::valid_door_mask(0x80000000u, 31));
    CHECK(game::valid_door_mask(0xffffffffu, 32));
    CHECK_FALSE(game::valid_door_mask(0, 33));

    constexpr auto observer = game::kNoPlayer;
    game::Snapshot base;
    base.server_tick = 10;
    base.open_doors = 4;
    const auto full = snapshot_bytes(base, observer);
    CHECK(receive_snapshot(full, observer, {}, 3));
    CHECK_FALSE(receive_snapshot(full, observer, {}, 2));
    auto next = base;
    ++next.server_tick;
    const auto inherited = snapshot_bytes(next, observer, &base);
    CHECK_FALSE(receive_snapshot(inherited, observer, {&base, 1}, 2));
    next.open_doors = 8;
    const auto replacement = snapshot_bytes(next, observer, &base);
    CHECK_FALSE(receive_snapshot(replacement, observer, {&base, 1}, 3));
}

TEST_CASE("delta snapshots add, hide and update slots against the named history entry",
          "[protocol][snapshot]") {
    game::Snapshot base;
    base.server_tick = 60;
    base.players.resize(3);
    base.players[1].player_id = 2;
    base.players[1].position.z = -1.2345f;
    base.players[2].player_id = 15;
    base.players[2].tech = {0, 0, 1, true, {2.5f, 1.0f, 7.2f}};
    base.pickup_ticks = {0, 12, 0};
    base.objectives.mode = game::MatchMode::Search;
    base.money = 1400;
    base.strikes.push_back({15, {}, 0.5f, 60});
    base.rockets.push_back({15, 789, {}, {0.0f, 0.0f, -30.0f}});
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    std::array<game::Snapshot, game::kSnapshotHistory> history{};
    history[3].server_tick = 63;  // newer, but not the chosen baseline
    history[17] = *full;

    auto next = base;
    next.server_tick = 66;
    next.last_processed_input = 4321;
    next.players[0].position.x = 0.0001f;
    next.players[0].velocity.y = 0.0002f;
    next.players[0].pitch = -0.000003f;
    next.players[1].player_id = 9;
    next.players[1].health = 20;
    next.players[2].position.y = 3.333f;
    next.players[2].flags = game::kFlagSprinting;
    next.players[2].light_step = true;
    next.players[2].tech = {};
    next.players[2].armor = 67;
    next.money = 1000;
    next.round.ticks -= 6;
    next.streak = 2;
    next.strikes.clear();
    next.sentries.push_back({9, {}, -1.0f, 400, 80});
    next.rockets[0].position.z = -3.0f;
    const auto bytes = snapshot_bytes(next, 0, &base);
    CHECK(bytes.size() < snapshot_bytes(next, 0).size());
    CHECK_FALSE(receive_snapshot(bytes, 0));
    CHECK_FALSE(decode(bytes, game::MessageType::Snapshot, game::read_snapshot));
    const auto got = receive_snapshot(bytes, 0, history);
    REQUIRE(got);
    CHECK(got->last_processed_input == next.last_processed_input);
    CHECK(got->server_tick == 66);
    REQUIRE(got->players.size() == 3);
    CHECK(got->players[0].position == next.players[0].position);
    CHECK(got->players[0].velocity == next.players[0].velocity);
    CHECK(got->players[0].pitch == next.players[0].pitch);
    CHECK(got->players[1].player_id == 9);
    CHECK(got->players[1].health == 20);
    CHECK(got->players[2].player_id == 15);
    CHECK(got->players[2].tech.mantle_ticks == 0);
    CHECK(got->players[2].tech.mantle_target == glm::vec3{0.0f});
    CHECK(got->players[2].light_step);
    CHECK(got->players[2].armor == 67);
    CHECK(got->players[2].flags == game::kFlagSprinting);
    CHECK(got->pickup_ticks == next.pickup_ticks);
    CHECK(got->streak == next.streak);
    CHECK(got->money == next.money);
    CHECK(got->round == next.round);
    CHECK(got->strikes.empty());
    CHECK(got->sentries == next.sentries);
    CHECK(got->rockets == next.rockets);
    CHECK(snapshot_bytes(*got, 0) == snapshot_bytes(next, 0));
    CHECK(history[17].players[1].player_id == 2);
    CHECK(history[17].strikes.size() == 1);
}

TEST_CASE("16-player deltas stay bounded and repeated sub-step changes never drift",
          "[protocol][snapshot]") {
    game::Snapshot raw;
    raw.server_tick = 3;
    raw.players.resize(game::kMaxPlayers);
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        raw.players[id].player_id = id;
    }
    raw.pickup_ticks.resize(game::kMaxPickups);
    SECTION("all 16 players change all eight pose components") {
        raw.objectives.mode = game::MatchMode::KillConfirmed;
        auto next = raw;
        next.server_tick += 3;
        for (auto& p : next.players) {
            p.position = {-1.111f, 2.222f, 3.333f};
            p.velocity = {-4.444f, 5.555f, -6.666f};
            p.yaw = 1.234f;
            p.pitch = -0.876f;
        }
        auto bytes = snapshot_bytes(next, 0, &raw);
        CHECK(bytes.size() == 324);  // header + 16 masks + one exact and 15 quantized poses
        const auto moved = receive_snapshot(bytes, 0, {&raw, 1});
        REQUIRE(moved);
        CHECK(snapshot_bytes(*moved, 0) == snapshot_bytes(next, 0));

        // Fill every remaining field and list, including the largest objective section.
        for (auto& p : next.players) {
            p.flags = game::kFlagAlive;
            p.health = 95;
            p.armor = 10;
            p.tech = {0, 0, 1, false, {2.345f, 1.234f, 0.999f}};
            p.parts.optic = game::Attachment::Scope4x;
            next.strikes.push_back({p.player_id, {}, 0.0f, 30});
            next.sentries.push_back({p.player_id, {}, 0.0f, 900, 50});
            next.rockets.push_back({p.player_id, 1, {}, {0, 0, 30}});
            next.rockets.push_back({p.player_id, 2, {}, {0, 0, -30}});
        }
        next.streak = 2;
        next.pickup_ticks.back() = 5;
        next.broken = 1;
        next.open_doors = 1;
        next.objectives.tags.resize(game::kMaxTags);
        bytes = snapshot_bytes(next, 0, &raw);
        CHECK(bytes.size() == 2720);
        const auto maximum = receive_snapshot(bytes, 0, {&raw, 1});
        REQUIRE(maximum);
        CHECK(snapshot_bytes(*maximum, 0) == snapshot_bytes(next, 0));
    }
    SECTION("sub-step changes accumulate only on the server") {
        auto client = receive_snapshot(snapshot_bytes(raw, 0), 0);
        REQUIRE(client);
        for (int step = 1; step <= 100; ++step) {
            auto next = raw;
            next.server_tick += 3;
            next.players[15].position.x += 0.0004f;
            const auto bytes = snapshot_bytes(next, 0, &raw);
            if (step == 1) {
                CHECK(bytes.size() == 20);  // only the delta header, including masks
            }
            CHECK(bytes.size() <= 24);  // one field mask and one coordinate at most
            client = receive_snapshot(bytes, 0, {&*client, 1});
            REQUIRE(client);
            CHECK(std::abs(client->players[15].position.x - next.players[15].position.x) <=
                  1.0f / 512.0f);
            raw = next;
        }
    }
}

TEST_CASE("deltas replace variable sections and changing mode forces a full frame",
          "[protocol][snapshot]") {
    game::Snapshot base;
    base.server_tick = 30;
    base.players.emplace_back();
    base.objectives.mode = game::MatchMode::KillConfirmed;
    base.objectives.tags.push_back({game::Team::B, {}, 45});
    base.pickup_ticks = {100, 200};
    auto next = base;
    next.server_tick += 3;
    next.objectives.tags.clear();
    next.objectives.objective_counts[15] = 123;
    next.pickup_ticks.clear();
    const auto got = receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&base, 1});
    REQUIRE(got);
    CHECK(got->pickup_ticks.empty());
    CHECK(got->objectives == next.objectives);

    next.objectives.mode = game::MatchMode::Tdm;
    CHECK(snapshot_bytes(next, 0, &base) == snapshot_bytes(next, 0));
    next.objectives.mode = base.objectives.mode;
    base.server_tick = 0;
    CHECK(snapshot_bytes(next, 0, &base) == snapshot_bytes(next, 0));
    base.server_tick = next.server_tick;
    CHECK(snapshot_bytes(next, 0, &base) == snapshot_bytes(next, 0));
}

TEST_CASE("malformed deltas cannot invent players, omit a new row or use invalid fields",
          "[protocol][snapshot]") {
    game::Snapshot base;
    base.server_tick = 30;
    base.players.resize(2);
    base.players[1].player_id = 1;
    auto next = base;
    next.server_tick += 3;
    next.players[1].yaw = -0.2f;
    auto bytes = snapshot_bytes(next, 0, &base);
    const auto read = [&](std::span<const std::uint8_t> data) {
        return receive_snapshot(data, 0, {&base, 1});
    };
    REQUIRE(bytes.size() == 24);
    REQUIRE(read(bytes));
    for (std::size_t cut = 1; cut < bytes.size(); ++cut) {
        CHECK_FALSE(read(std::span{bytes}.first(cut)));
    }
    SECTION("unknown baseline") {
        bytes[9] = 27;
    }
    SECTION("future baseline") {
        bytes[1] = 29;
    }
    SECTION("recipient missing") {
        bytes[14] = 2;
    }
    SECTION("invalid recipient") {
        bytes[13] = game::kMaxPlayers;
    }
    SECTION("inherit a missing slot") {
        bytes[14] |= 4;
    }
    SECTION("changed but absent slot") {
        bytes[14] = 1;
    }
    SECTION("zero field mask") {
        bytes[20] = 0;
    }
    SECTION("unknown field mask") {
        bytes[21] = 0x80;
    }
    SECTION("unknown section") {
        bytes[19] = 0x80;
    }
    SECTION("zombie section in TDM") {
        bytes[19] = 0x01;
    }
    SECTION("breakable section missing the replacement mask") {
        bytes[18] = 0x80;
    }
    SECTION("round section in TDM") {
        bytes[18] = 0x40;
    }
    SECTION("invalid angle") {
        bytes[22] = 0;
        bytes[23] = 0x80;
    }
    SECTION("non-finite owner coordinate") {
        next.players[0].position.x = 1.0f;
        bytes = snapshot_bytes(next, 0, &base);
        bytes[24] = 0xc0;
        bytes[25] = 0x7f;
    }
    SECTION("invalid changed health") {
        next.players[0].health = 101;
        bytes = snapshot_bytes(next, 0, &base);
    }
    SECTION("trailing data") {
        bytes.push_back(0);
    }
    CHECK_FALSE(read(bytes));
}

TEST_CASE("snapshots carry private class state and each visible player's Light Step",
          "[protocol][class]") {
    game::Snapshot snapshot;
    snapshot.players.resize(2);
    snapshot.players[0].flags = game::kFlagSprinting | game::kFlagAlive;
    snapshot.players[0].light_step = true;
    snapshot.players[1].player_id = 1;
    snapshot.owned = game::class_weapons({game::kSniperSlot, game::kRocketSlot});
    for (const auto mode :
         {game::MatchMode::Ffa, game::MatchMode::Tdm, game::MatchMode::Ctf,
          game::MatchMode::Domination, game::MatchMode::Search, game::MatchMode::KillConfirmed,
          game::MatchMode::Hardpoint, game::MatchMode::Survival, game::MatchMode::Infected}) {
        snapshot.objectives.mode = mode;
        for (const auto perk : {game::Perk::Quickdraw, game::Perk::LightStep,
                                game::Perk::FlakJacket, game::Perk::Hardline}) {
            snapshot.perk = perk;
            const auto packet =
                decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
            REQUIRE(packet);
            CHECK(packet->owned == snapshot.owned);
            CHECK(packet->perk == perk);
            REQUIRE(packet->players.size() == 2);
            CHECK(packet->players[0].flags == snapshot.players[0].flags);
            CHECK(packet->players[0].light_step);
            CHECK_FALSE(packet->players[1].light_step);
        }
    }
}

TEST_CASE("snapshots reject invalid perks and masks outside the mode's rules",
          "[protocol][class]") {
    game::Snapshot snapshot;
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    snapshot.perk = game::Perk::None;
    CHECK_FALSE(read());
    snapshot.perk = static_cast<game::Perk>(5);
    CHECK_FALSE(read());
    snapshot.perk = game::Perk::LightStep;
    snapshot.owned = 1u << game::kKnifeSlot;
    CHECK_FALSE(read());
    snapshot.objectives.mode = game::MatchMode::Search;
    REQUIRE(read());
    snapshot.owned = 1u << game::kRifleSlot;  // no knife
    CHECK_FALSE(read());
    snapshot.owned = 255;  // launcher plus purchased guns
    CHECK_FALSE(read());
    snapshot.objectives.mode = game::MatchMode::Survival;
    REQUIRE(read());
    snapshot.owned = (1u << game::kRocketSlot) | (1u << game::kKnifeSlot);
    CHECK_FALSE(read());  // missing the starting primary
    snapshot.owned = (1u << game::kSmgSlot) | (1u << game::kKnifeSlot);
    CHECK_FALSE(read());  // missing the starting secondary
}

TEST_CASE("snapshots carry health, armor and every pickup's remaining ticks",
          "[protocol][pickup]") {
    game::Snapshot snapshot;
    snapshot.objectives.mode = game::MatchMode::Domination;
    snapshot.players.resize(2);
    snapshot.players[0].health = 0;
    snapshot.players[0].armor = 100;
    snapshot.players[1].player_id = 1;
    snapshot.players[1].tech.mantle_ticks = 1;
    snapshot.players[1].health = 37;
    snapshot.players[1].armor = 84;
    snapshot.pickup_ticks = {0, 1800, 1, 273, 631, 1024, 255, 256};
    const auto bytes = encode(snapshot);
    const auto packet = decode(bytes, game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(packet);
    REQUIRE(packet->players.size() == 2);
    CHECK(packet->players[0].health == 0);
    CHECK(packet->players[0].armor == 100);
    CHECK(packet->players[1].health == 37);
    CHECK(packet->players[1].armor == 84);
    CHECK(packet->pickup_ticks == snapshot.pickup_ticks);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
}

TEST_CASE("snapshot pickup lists cover every supported map size", "[protocol][pickup]") {
    game::Snapshot snapshot;
    snapshot.streak = 4;
    for (std::size_t count = 0; count <= game::kMaxPickups; ++count) {
        CAPTURE(count);
        snapshot.pickup_ticks.assign(count, 0x0123);
        const auto bytes = encode(snapshot);
        REQUIRE(bytes.size() == kEmptySnapshot + 2 * count);
        CHECK(bytes[kSnapshotHeader + 1] == count);
        if (count > 0) {
            CHECK(bytes[kSnapshotHeader + 2] == 0x23);
            CHECK(bytes[kSnapshotHeader + 3] == 0x01);
        }
        const auto packet = decode(bytes, game::MessageType::Snapshot, game::read_snapshot);
        REQUIRE(packet);
        CHECK(packet->pickup_ticks == snapshot.pickup_ticks);
        CHECK(packet->streak == snapshot.streak);
    }
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
}

TEST_CASE("snapshots reject invalid pickup counts", "[protocol][pickup]") {
    constexpr auto count_offset = kSnapshotHeader + 1;  // after the mode
    auto bytes = encode(game::Snapshot{});
    SECTION("seventeen timers even when the entire payload is present") {
        bytes.at(count_offset) = 17;
        bytes.insert(bytes.begin() + count_offset + 1, 34, 0);
    }
    SECTION("more timers than the packet contains") {
        bytes.at(count_offset) = 16;
    }
    SECTION("unreported timer before the streak") {
        bytes.insert(bytes.begin() + count_offset + 1, 2, 0);
    }
    CHECK_FALSE(decode(bytes, game::MessageType::Snapshot, game::read_snapshot));
}

TEST_CASE("snapshots reject invalid health, armor and respawn timers", "[protocol][pickup]") {
    game::Snapshot snapshot;
    snapshot.pickup_ticks.resize(game::kMaxPickups);
    auto& player = snapshot.players.emplace_back();
    SECTION("health") {
        player.health = 101;
    }
    SECTION("armor") {
        player.armor = 101;
    }
    SECTION("first timer") {
        snapshot.pickup_ticks.front() = 1801;
    }
    SECTION("last timer") {
        snapshot.pickup_ticks.back() = 65535;
    }
    CHECK_FALSE(decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot));
}

TEST_CASE("movement snapshots preserve slide timers and the active mantle target",
          "[protocol][movement]") {
    game::Snapshot snapshot;
    snapshot.players.resize(3);
    snapshot.players[0].flags = game::kFlagSprinting;
    snapshot.players[1].player_id = 1;
    snapshot.players[1].tech = {0, 13, game::kMantleTicks, true, {5.5f, 0.85f, 2.0f}};
    snapshot.players[2].player_id = 2;
    snapshot.players[2].tech = {game::kSlideTicks, game::kSlideCooldownTicks, 0, false};
    const auto bytes = encode(snapshot);
    const auto packet = decode(bytes, game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(packet);
    REQUIRE(packet->players.size() == 3);
    CHECK(packet->players[0].flags == game::kFlagSprinting);
    const auto& mantle = packet->players[1].tech;
    CHECK(mantle.mantle_ticks == game::kMantleTicks);
    CHECK(mantle.mantle_target == snapshot.players[1].tech.mantle_target);
    CHECK(mantle.jump_held);
    CHECK(mantle.slide_cooldown == 13);
    const auto& slide = packet->players[2].tech;
    CHECK(slide.slide_ticks == game::kSlideTicks);
    CHECK(slide.slide_cooldown == game::kSlideCooldownTicks);
    CHECK_FALSE(slide.jump_held);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    snapshot.players[1].tech.mantle_ticks = 0;
    CHECK(encode(snapshot).size() + 12 == bytes.size());
}

TEST_CASE("full snapshots and cooldown-only deltas preserve jump state and teleport timers",
          "[protocol][movement]") {
    game::Snapshot frame;
    frame.server_tick = 30;
    auto& player = frame.players.emplace_back();
    player.tech.jump_held = true;
    player.tech.teleport_cooldown = game::kTeleportCooldownTicks;
    auto base = receive_snapshot(snapshot_bytes(frame, 0), 0);
    REQUIRE(base);
    CHECK(base->players.front().tech.jump_held);
    CHECK(base->players.front().tech.teleport_cooldown == game::kTeleportCooldownTicks);
    for (int remaining : {27, 1, 0}) {
        frame.server_tick += 3;
        player.tech.teleport_cooldown = static_cast<std::uint8_t>(remaining);
        const auto bytes = snapshot_bytes(frame, 0, &*base);
        CHECK(bytes.size() == 20 + 2 + 4);  // header, mask, movement
        base = receive_snapshot(bytes, 0, {&*base, 1});
        REQUIRE(base);
        CHECK(base->players.front().tech.jump_held);
        CHECK(base->players.front().tech.teleport_cooldown == remaining);
    }
}

TEST_CASE("movement snapshots reject invalid flags, timers and targets", "[protocol][movement]") {
    game::Snapshot snapshot;
    auto& player = snapshot.players.emplace_back();
    SECTION("reserved flags") {
        player.flags = 0x80;
    }
    SECTION("slide") {
        player.tech.slide_ticks = game::kSlideTicks + 1;
    }
    SECTION("cooldown") {
        player.tech.slide_cooldown = game::kSlideCooldownTicks + 1;
    }
    SECTION("teleport cooldown") {
        player.tech.teleport_cooldown = game::kTeleportCooldownTicks + 1;
    }
    SECTION("mantle") {
        player.tech.mantle_ticks = game::kMantleTicks + 1;
    }
    SECTION("invalid target") {
        player.tech.mantle_ticks = 1;
        player.tech.mantle_target.z = std::numeric_limits<float>::quiet_NaN();
    }
    auto bytes = encode(snapshot);
    SECTION("reserved bits in the jump and teleport byte") {
        bytes.at(kSnapshotHeader + 16 + 1 + 3) = 0x40;
    }
    CHECK_FALSE(decode(bytes, game::MessageType::Snapshot, game::read_snapshot));
}

TEST_CASE("matches, snapshots, rooms and votes carry the same bounded mode",
          "[protocol][objectives]") {
    using Type = game::MessageType;
    for (const auto mode :
         {game::MatchMode::Ffa, game::MatchMode::Tdm, game::MatchMode::Ctf,
          game::MatchMode::Domination, game::MatchMode::Search, game::MatchMode::GunGame,
          game::MatchMode::KillConfirmed, game::MatchMode::Hardpoint, game::MatchMode::Survival,
          game::MatchMode::Infected, game::MatchMode::Oitc, game::MatchMode::Duel,
          game::MatchMode::Zombies, kUnknownMode}) {
        CAPTURE(mode);
        game::MatchStateMsg match;
        match.mode = mode;
        game::Snapshot snapshot;
        snapshot.objectives.mode = mode;
        if (mode == game::MatchMode::GunGame) {
            snapshot.perk = game::Perk::None;
            snapshot.owned = 1u << game::kPistolSlot;
        } else if (mode == game::MatchMode::Oitc) {
            snapshot.perk = game::Perk::None;
            snapshot.owned = game::kChamberWeapons;
        }
        if (mode == game::MatchMode::Duel) {
            snapshot.perk = game::Perk::None;
            snapshot.owned = game::duel_owned(game::kPistolSlot);
        }
        const game::RoomSettingsMsg settings{"maps/arena01.glb", mode};
        const game::VoteTallyMsg tally{{{settings.map, mode, 0}}};
        const auto state = decode(encode(match), Type::MatchState, game::read_match_state);
        const auto snap = decode(encode(snapshot), Type::Snapshot, game::read_snapshot);
        const auto room = decode(encode(settings), Type::RoomSettings, game::read_room_settings);
        const auto vote = decode(encode(tally), Type::VoteTally, game::read_vote_tally);
        if (mode == kUnknownMode) {
            CHECK_FALSE(state);
            CHECK_FALSE(snap);
            CHECK_FALSE(room);
            CHECK_FALSE(vote);
        } else {
            REQUIRE(state);
            REQUIRE(snap);
            REQUIRE(room);
            REQUIRE(vote);
            CHECK(state->mode == mode);
            CHECK(snap->objectives.mode == mode);
            CHECK(room->mode == mode);
            CHECK(vote->choices.front().mode == mode);
        }
    }
}

TEST_CASE("party mode names and starting teams survive replay encoding",
          "[protocol][replay][party]") {
    CHECK(game::match_mode_from_name("infected") == game::MatchMode::Infected);
    CHECK(game::match_mode_from_name("oitc") == game::MatchMode::Oitc);
    CHECK_FALSE(game::free_for_all(game::MatchMode::Infected));
    CHECK(game::free_for_all(game::MatchMode::Oitc));
    for (const auto mode : {game::MatchMode::Infected, game::MatchMode::Oitc}) {
        CAPTURE(mode);
        CHECK_FALSE(game::series_mode(mode));
        CHECK(game::match_mode_from_name(game::match_mode_name(mode)) == mode);
        game::Replay replay;
        replay.map_path = "maps/arena01.glb";
        replay.mode = mode;
        replay.start_tick = 700;
        replay.end_tick = 750;
        replay.arsenal.weapons.resize(game::kMaxWeapons);
        replay.arsenal.weapons[game::kKnifeSlot].melee = true;
        replay.players.push_back({7, "bot", {}, true, 0, game::Team::B});
        const auto loaded = game::decode_replay(game::encode_replay(replay));
        REQUIRE(loaded);
        CHECK(loaded->mode == mode);
        CHECK(loaded->start_tick == replay.start_tick);
        REQUIRE(loaded->players.size() == 1);
        CHECK(loaded->players.front().team == game::Team::B);
        replay.events.push_back({701, {}, {}, game::ReplayControl::PauseA});
        CHECK(game::encode_replay(replay).empty());
        replay.events.clear();
        replay.events.push_back(
            {701,
             {eng::NetEvent::Type::Disconnected, 1, eng::NetChannel::Reliable, {}},
             {},
             game::ReplayControl::None,
             1});
        CHECK(game::encode_replay(replay).empty());
        replay.events.clear();
        replay.arsenal.weapons.pop_back();
        CHECK(game::encode_replay(replay).empty());
    }
}

TEST_CASE("party clocks and scores respect match phase and player limits", "[protocol][party]") {
    game::MatchStateMsg state{game::MatchPhase::Playing, 180, 15, 1, game::MatchMode::Infected};
    const auto read = [&] {
        return decode(encode(state), game::MessageType::MatchState, game::read_match_state);
    };
    REQUIRE(read());
    ++state.score_b;
    CHECK_FALSE(read());
    --state.score_b;
    ++state.seconds_remaining;
    CHECK_FALSE(read());
    state.mode = game::MatchMode::Oitc;
    state.seconds_remaining = 0;
    CHECK_FALSE(read());
    state.score_a = state.score_b = 0;
    REQUIRE(read());
    state.seconds_remaining = 20;
    CHECK_FALSE(read());
    state.phase = game::MatchPhase::Ended;
    REQUIRE(read());
}

TEST_CASE("Infected snapshots validate the team, health and inventory after a conversion",
          "[protocol][snapshot][infected]") {
    game::Snapshot base;
    base.server_tick = 90;
    base.objectives.mode = game::MatchMode::Infected;
    base.players.resize(3);
    base.players[0].flags = game::kFlagTeamB;
    base.players[0].health = 150;
    base.players[1].player_id = 8;
    base.players[2].player_id = 11;
    check_framing(base, game::MessageType::Snapshot, game::read_snapshot);
    REQUIRE(receive_snapshot(snapshot_bytes(base, 8), 8));
    auto next = base;
    next.server_tick += 3;
    const auto delta = [&] {
        return receive_snapshot(snapshot_bytes(next, 8, &base), 8, {&base, 1});
    };
    next.players[0].flags = 0;
    CHECK_FALSE(delta());  // a survivor cannot inherit 150 HP
    next.players[0].flags = game::kFlagTeamB;
    next.uav_ticks = 1;
    CHECK_FALSE(delta());  // the survivor does not receive the reveal
    next.uav_ticks = 0;
    next.players[1].flags = game::kFlagTeamB;
    next.players[1].health = 0;
    CHECK_FALSE(delta());  // an infected player cannot inherit a class
    next.owned = 1u << game::kKnifeSlot;
    next.perk = game::Perk::None;
    REQUIRE(delta());
    next.players[1].health = 150;
    next.uav_ticks = 60;
    const auto result = delta();
    REQUIRE(result);
    CHECK(result->players[1].health == 150);
    CHECK(result->players[1].flags == game::kFlagTeamB);
    CHECK(result->owned == game::kInfectedWeapons);
    CHECK(result->perk == game::Perk::None);
    CHECK(result->uav_ticks == 60);
    SECTION("extra health") {
        next.players[1].health = 151;
    }
    SECTION("extra weapon") {
        next.owned = game::kChamberWeapons;
    }
    SECTION("class perk") {
        next.perk = game::Perk::Quickdraw;
    }
    SECTION("remote Light Step") {
        next.players[0].light_step = true;
    }
    SECTION("reward") {
        next.rewards = 1;
    }
    SECTION("excess reveal time") {
        ++next.uav_ticks;
    }
    CHECK_FALSE(delta());
}

TEST_CASE("One in the Chamber snapshots require just the pistol and knife",
          "[protocol][snapshot][oitc]") {
    game::Snapshot frame;
    frame.objectives.mode = game::MatchMode::Oitc;
    frame.players.emplace_back();
    frame.owned = (1u << game::kPistolSlot) | (1u << game::kKnifeSlot);
    frame.perk = game::Perk::None;
    check_framing(frame, game::MessageType::Snapshot, game::read_snapshot);
    const auto read = [&] { return receive_snapshot(snapshot_bytes(frame, 0), 0); };
    const auto full = read();
    REQUIRE(full);
    CHECK(full->owned == game::kChamberWeapons);
    CHECK(full->perk == game::Perk::None);
    SECTION("missing pistol") {
        frame.owned = game::kInfectedWeapons;
    }
    SECTION("extra weapon") {
        frame.owned = game::class_weapons({});
    }
    SECTION("perk") {
        frame.perk = game::Perk::Quickdraw;
    }
    SECTION("extra health even with the team B flag") {
        frame.players.front().flags = game::kFlagTeamB;
        frame.players.front().health = 101;
    }
    SECTION("pickup") {
        frame.pickup_ticks.push_back(0);
    }
    SECTION("radar") {
        frame.uav_ticks = 1;
    }
    SECTION("sentry") {
        frame.sentries.push_back({0, {}, 0.0f, 1, 100});
    }
    SECTION("rocket") {
        frame.rockets.push_back({0, 4, {5, 6, 7}, {0, 0, 30}});
    }
    CHECK_FALSE(read());
}

TEST_CASE("flag snapshots validate carrier and countdown against status",
          "[protocol][objectives]") {
    game::Snapshot snapshot;
    auto& state = snapshot.objectives;
    state.mode = game::MatchMode::Ctf;
    state.flags[0] = {game::FlagStatus::Carried, 7, {1.5f, 0.0f, -4.0f}, 0};
    state.flags[1] = {game::FlagStatus::Dropped, game::kNoPlayer, {3.0f, 0.2f, 1.0f}, 1025};
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    const auto packet = read();
    REQUIRE(packet);
    CHECK(packet->objectives.flags[0].carrier == 7);
    CHECK(packet->objectives.flags[0].status == game::FlagStatus::Carried);
    CHECK(packet->objectives.flags[0].position.z == -4.0f);
    CHECK(packet->objectives.flags[1].return_ticks == 1025);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    SECTION("out of range") {
        state.flags[0].carrier = game::kMaxPlayers;
    }
    SECTION("missing carrier") {
        state.flags[0].carrier = game::kNoPlayer;
    }
    SECTION("dropped and carried") {
        state.flags[1].carrier = 1;
    }
    SECTION("timer while carried") {
        state.flags[0].return_ticks = 4;
    }
    SECTION("excess timer") {
        state.flags[1].return_ticks = game::kFlagReturnTicks + 1;
    }
    SECTION("unknown flag state") {
        state.flags[0].status = static_cast<game::FlagStatus>(3);
    }
    SECTION("nonfinite") {
        state.flags[1].position.x = std::numeric_limits<float>::infinity();
    }
    CHECK_FALSE(read());
}

TEST_CASE("domination snapshots validate progress, teams and positions", "[protocol][objectives]") {
    game::Snapshot snapshot;
    snapshot.objectives.mode = game::MatchMode::Domination;
    auto& point = snapshot.objectives.points[2];
    point = {{3.0f, 1.0f, -2.0f}, 1, 0, 117, true};
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    const auto packet = read();
    REQUIRE(packet);
    const auto& decoded = packet->objectives.points[2];
    CHECK(decoded.owner == 1);
    CHECK(decoded.capturing == 0);
    CHECK(decoded.contested);
    CHECK(decoded.progress == 117);
    CHECK(decoded.position.z == -2.0f);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    SECTION("bad owner") {
        point.owner = 2;
    }
    SECTION("bad attacker") {
        point.capturing = 9;
    }
    SECTION("excess progress") {
        point.progress = game::kPointCaptureTicks + 1;
    }
    SECTION("nonfinite") {
        point.position.y = std::numeric_limits<float>::quiet_NaN();
    }
    CHECK_FALSE(read());
}

TEST_CASE("Gun Game snapshots carry every rung and exactly one weapon without a perk",
          "[protocol][objectives]") {
    game::Snapshot snapshot;
    snapshot.objectives.mode = game::MatchMode::GunGame;
    snapshot.objectives.rungs = {0, 7, 2, 3, 6, 5, 1, 4};
    snapshot.perk = game::Perk::None;
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    game::WeaponStatusMsg status;
    const auto correction = [&] {
        return decode(encode(status), game::MessageType::WeaponStatus, game::read_weapon_status);
    };
    for (std::uint8_t slot = 0; slot < game::kMaxWeapons; ++slot) {
        snapshot.owned = static_cast<std::uint8_t>(1u << slot);
        const auto packet = read();
        REQUIRE(packet);
        CHECK(packet->objectives.rungs == snapshot.objectives.rungs);
        CHECK(packet->owned == snapshot.owned);
        CHECK(packet->perk == game::Perk::None);
        status.owned = snapshot.owned;
        status.slot = slot;
        const auto loadout = correction();
        REQUIRE(loadout);
        CHECK(loadout->owned == snapshot.owned);
        CHECK(loadout->slot == slot);
    }
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    status.slot = game::kPistolSlot;
    CHECK_FALSE(correction());
    status.owned = 0;
    CHECK_FALSE(correction());
    status.owned = 1u << game::kPistolSlot;
    status.quickdraw = true;
    CHECK_FALSE(correction());
    status.quickdraw = false;
    status.grenades = 1;
    CHECK_FALSE(correction());
    status.grenades = 0;
    status.tactical = game::GrenadeKind::Smoke;
    CHECK_FALSE(correction());
    SECTION("unknown rung") {
        snapshot.objectives.rungs.back() = game::kMaxWeapons;
    }
    SECTION("class equipment") {
        snapshot.owned = game::class_weapons({});
    }
    SECTION("no weapon") {
        snapshot.owned = 0;
    }
    SECTION("class perk") {
        snapshot.perk = game::Perk::Quickdraw;
    }
    SECTION("remote class perk") {
        snapshot.players.emplace_back().light_step = true;
    }
    SECTION("unspent reward") {
        snapshot.rewards = 1;
    }
    SECTION("active radar") {
        snapshot.uav_ticks = 1;
    }
    SECTION("active strike") {
        snapshot.strikes.push_back({0, {}, 0.0f, 1});
    }
    SECTION("active sentry") {
        snapshot.sentries.push_back({0, {}, 0.0f, 1, 100});
    }
    CHECK_FALSE(read());
}

TEST_CASE("Kill Confirmed snapshots bound the tag list and preserve live objective scores",
          "[protocol][objectives]") {
    game::Snapshot snapshot;
    auto& state = snapshot.objectives;
    state.mode = game::MatchMode::KillConfirmed;
    state.objective_counts.back() = 17;
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    const auto empty = read();
    REQUIRE(empty);
    CHECK(empty->objectives.tags.empty());
    CHECK(empty->objectives.objective_counts == state.objective_counts);
    state.tags.resize(game::kMaxTags);
    state.tags.back() = {game::Team::B, {2.0f, 1.5f, -1.0f}, 1};
    const auto packet = read();
    REQUIRE(packet);
    REQUIRE(packet->objectives.tags.size() == game::kMaxTags);
    CHECK(packet->objectives.tags.front().ticks == game::kTagLifetimeTicks);
    const auto& last = packet->objectives.tags.back();
    CHECK(last.team == game::Team::B);
    CHECK(last.position == state.tags.back().position);
    CHECK(last.ticks == 1);
    CHECK(packet->objectives.objective_counts == state.objective_counts);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    SECTION("excess count with a complete extra record") {
        const auto bytes = encode(snapshot);
        constexpr auto count_offset = kSnapshotHeader + 1;  // after the mode
        constexpr std::size_t first_tag = count_offset + 1;
        CHECK(bytes.size() == kEmptySnapshot + 1 + 2 * game::kMaxPlayers + 15 * game::kMaxTags);
        auto excess = bytes;
        ++excess[count_offset];
        excess.insert(excess.begin() + first_tag, bytes.begin() + first_tag,
                      bytes.begin() + first_tag + 15);
        CHECK_FALSE(decode(excess, game::MessageType::Snapshot, game::read_snapshot));
        state.tags.emplace_back();
        CHECK(encode(snapshot) == bytes);
        return;
    }
    SECTION("unknown team") {
        state.tags.back().team = static_cast<game::Team>(2);
    }
    SECTION("nonfinite position") {
        state.tags.back().position.z = std::numeric_limits<float>::infinity();
    }
    SECTION("expired") {
        state.tags.back().ticks = 0;
    }
    SECTION("excess lifetime") {
        state.tags.front().ticks = game::kTagLifetimeTicks + 1;
    }
    CHECK_FALSE(read());
}

TEST_CASE("Hardpoint snapshots reveal the next hill only during the rotation warning",
          "[protocol][objectives]") {
    game::Snapshot snapshot;
    auto& state = snapshot.objectives;
    state.mode = game::MatchMode::Hardpoint;
    state.hill_index = game::kMaxHills - 1;
    state.hill.position = {3.5f, 0.0f, -7.0f};
    state.hill.owner = 1;
    state.next_hill = {-3.5f, 0.0f, 7.0f};
    state.objective_counts[2] = 23;
    state.hill_ticks = game::kHillWarningTicks + 1;
    const auto read = [&] {
        return decode(encode(snapshot), game::MessageType::Snapshot, game::read_snapshot);
    };
    const auto early = read();
    REQUIRE(early);
    CHECK(early->objectives.hill.owner == 1);
    CHECK(early->objectives.hill_index == state.hill_index);
    CHECK(early->objectives.hill.position == state.hill.position);
    CHECK(early->objectives.next_hill == glm::vec3{0.0f});
    CHECK(early->objectives.objective_counts == state.objective_counts);
    CHECK(encode(snapshot).size() == kEmptySnapshot + 17 + 2 * game::kMaxPlayers);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    state.hill_ticks = game::kHillWarningTicks;
    state.hill.owner = game::kNoPlayer;
    state.hill.contested = true;
    const auto warning = read();
    REQUIRE(warning);
    CHECK(warning->objectives.hill_ticks == game::kHillWarningTicks);
    CHECK(warning->objectives.hill.contested);
    CHECK(warning->objectives.hill.owner == game::kNoPlayer);
    CHECK(warning->objectives.next_hill == state.next_hill);
    CHECK(warning->objectives.objective_counts == state.objective_counts);
    CHECK(encode(snapshot).size() == kEmptySnapshot + 29 + 2 * game::kMaxPlayers);
    check_framing(snapshot, game::MessageType::Snapshot, game::read_snapshot);
    SECTION("unknown hill") {
        state.hill_index = game::kMaxHills;
    }
    SECTION("invalid team") {
        state.hill.contested = false;
        state.hill.owner = 2;
    }
    SECTION("contested and owned") {
        state.hill.owner = 0;
    }
    SECTION("invalid contested flag") {
        auto bytes = encode(snapshot);
        bytes.at(kSnapshotHeader + 1 + 1 + 12 + 1) = 2;  // header, mode, index, position and owner
        CHECK_FALSE(decode(bytes, game::MessageType::Snapshot, game::read_snapshot));
        return;
    }
    SECTION("nonfinite live hill") {
        state.hill.position.x = std::numeric_limits<float>::infinity();
    }
    SECTION("nonfinite next hill") {
        state.next_hill.y = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("expired") {
        state.hill_ticks = 0;
    }
    SECTION("excess time") {
        state.hill_ticks = game::kHillTicks + 1;
    }
    CHECK_FALSE(read());
}

TEST_CASE("reliable objective feed validates the index for each kind", "[protocol][objectives]") {
    using Kind = game::ObjectiveKind;
    using Team = game::Team;
    constexpr std::array<game::ObjectiveEventMsg, 10> events{{
        {Kind::Taken, 1, 6, Team::A},
        {Kind::Dropped, 1, 6, Team::A},
        {Kind::Returned, 1, game::kNoPlayer, Team::B},
        {Kind::Captured, 1, 6, Team::A},
        {Kind::PointCaptured, 2, 6, Team::B},
        {Kind::Confirmed, 1, 6, Team::A},
        {Kind::Denied, 1, 6, Team::B},
        {Kind::HillChanged, game::kMaxHills - 1, game::kNoPlayer, Team::A},
        {Kind::Promoted, game::kMaxWeapons - 1, 6, Team::A},
        {Kind::Demoted, game::kMaxWeapons - 2, 6, Team::B},
    }};
    for (auto event : events) {
        CAPTURE(event.kind);
        const auto read = [&] {
            return decode(encode(event), game::MessageType::ObjectiveEvent,
                          game::read_objective_event);
        };
        const auto packet = read();
        REQUIRE(packet);
        CHECK(packet->kind == event.kind);
        CHECK(packet->index == event.index);
        CHECK(packet->team == event.team);
        CHECK(packet->player == event.player);
        check_framing(event, game::MessageType::ObjectiveEvent, game::read_objective_event);
        ++event.index;
        CHECK_FALSE(read());
        --event.index;
        if (event.kind == Kind::Promoted || event.kind == Kind::Demoted) {
            event.index = 0;
            CHECK(read().has_value() == (event.kind == Kind::Demoted));
            event.index = 1;
        }
        if (event.kind == Kind::Confirmed || event.kind == Kind::Denied) {
            event.team = game::other_team(event.team);
            CHECK_FALSE(read());
            event.team = packet->team;
        }
        if (event.kind == Kind::HillChanged || event.kind == Kind::Confirmed ||
            event.kind == Kind::Denied || event.kind == Kind::Promoted ||
            event.kind == Kind::Demoted) {
            event.player = event.kind == Kind::HillChanged ? 0 : game::kNoPlayer;
            CHECK_FALSE(read());
            event.player = packet->player;
        }
        event.team = static_cast<game::Team>(2);
        CHECK_FALSE(read());
        event.team = packet->team;
        event.player = game::kMaxPlayers;
        CHECK_FALSE(read());
        event.player = packet->player;
        event.kind = static_cast<Kind>(10);
        CHECK_FALSE(read());
    }
}

TEST_CASE("combat messages round-trip", "[protocol]") {
    {
        // A shotgun blast: one event, several pellet rays.
        game::FireEventMsg fire;
        fire.shooter = 2;
        fire.slot = 1;
        // Four distinct bytes, so a field read in the wrong byte order or at
        // the wrong offset cannot come back equal.
        fire.input_sequence = 0x0A0B0C0Du;
        fire.from = {1.0f, 1.6f, 3.0f};
        fire.rays.push_back({{5.0f, 1.2f, -8.0f}, game::kNoPlayer});
        fire.rays.push_back({{6.0f, 1.3f, -8.5f}, 3});
        const auto bytes = encode(fire);
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::FireEvent);
        const auto m = game::read_fire_event(r);
        REQUIRE(m.has_value());
        CHECK(m->shooter == 2);
        CHECK(m->slot == 1);
        CHECK(m->input_sequence == 0x0A0B0C0Du);
        CHECK(m->from.y == 1.6f);
        REQUIRE(m->rays.size() == 2);
        CHECK(m->rays[0].to.z == -8.0f);
        CHECK(m->rays[0].hit_player == game::kNoPlayer);
        CHECK(m->rays[1].hit_player == 3);
    }
    {
        const auto bytes = encode(game::PlayerDamagedMsg{1, 0, 75.0f, 25.0f});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_player_damaged(r);
        REQUIRE(m.has_value());
        CHECK(m->health == 75.0f);
    }
    {
        const auto bytes = encode(game::PlayerDiedMsg{3, game::kNoPlayer});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_player_died(r);
        REQUIRE(m.has_value());
        CHECK(m->killer == game::kNoPlayer);
    }
    {
        const auto bytes = encode(game::PlayerRespawnedMsg{4, {1, 2, 3}});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        CHECK(game::read_player_respawned(r)->position.y == 2.0f);
    }
    {
        const auto bytes = encode(game::ScoreUpdateMsg{1, 12, 7});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_score_update(r);
        CHECK(m->kills == 12);
        CHECK(m->deaths == 7);
    }
    {
        const auto bytes = encode(game::MatchStateMsg{game::MatchPhase::Ended, 8, 13, 21});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_match_state(r);
        CHECK(m->phase == game::MatchPhase::Ended);
        CHECK(m->seconds_remaining == 8);
        // Different from each other AND from the seconds, so a field read in
        // the wrong order cannot pass by coincidence.
        CHECK(m->score_a == 13);
        CHECK(m->score_b == 21);
    }
    {
        // Grenades (M55). These two are the reason the message-type bound
        // moved: the reader refused both while every existing test passed,
        // and a round-trip is what says so.
        game::GrenadeStateMsg live;
        live.grenades.push_back({7, 3, {1.5f, 2.5f, -3.5f}});
        live.grenades.push_back({8, 4, {-9.0f, 0.25f, 11.0f}});
        const auto bytes = encode(live);
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::GrenadeState);
        const auto m = game::read_grenade_state(r);
        REQUIRE(m.has_value());
        REQUIRE(m->grenades.size() == 2u);
        CHECK(m->grenades[0].id == 7);
        CHECK(m->grenades[0].thrower == 3);
        CHECK(m->grenades[0].position.z == -3.5f);
        CHECK(m->grenades[1].id == 8);
        CHECK(m->grenades[1].position.x == -9.0f);
    }
    {
        const auto bytes = encode(game::GrenadeExplodedMsg{9, 2, {4.0f, 1.0f, -2.0f}});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        REQUIRE(game::read_message_type(r) == game::MessageType::GrenadeExploded);
        const auto m = game::read_grenade_exploded(r);
        REQUIRE(m.has_value());
        CHECK(m->id == 9);
        CHECK(m->thrower == 2);
        CHECK(m->position.y == 1.0f);
    }
    {
        // An empty list still round-trips: the server does not send one, but a
        // reader that only worked for non-empty would be a trap for the day it
        // does.
        const auto bytes = encode(game::GrenadeStateMsg{});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_grenade_state(r);
        REQUIRE(m.has_value());
        CHECK(m->grenades.empty());
    }
    {
        const auto bytes = encode(game::WeaponStatusMsg{17, true});
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_weapon_status(r);
        REQUIRE(m.has_value());
        CHECK(m->ammo == 17);
        CHECK(m->reloading);
        // Appended by M55. Their absence from the constructor above is the
        // point: an old-shaped literal must still decode to sane defaults.
        CHECK(m->grenades == 0);
        CHECK_FALSE(m->cooking);
    }
    {
        game::WeaponStatusMsg status{5, false, 2, 8, false, 1, true};
        status.owned = game::class_weapons({game::kShotgunSlot});
        const auto bytes = encode(status);
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        const auto m = game::read_weapon_status(r);
        REQUIRE(m.has_value());
        CHECK(m->grenades == 1);
        CHECK(m->cooking);
    }
}

// Protocol 13 (M57): the status is the server's whole weapon state machine
// plus the input sequence it is current to, because the client resumes its
// own predicted tick from it. Every field is given a value no other field
// has, so two swapped in the reader cannot both come back right.
game::WeaponStatusMsg full_status() {
    game::WeaponStatusMsg status;
    status.ammo = 4;
    status.reloading = false;
    status.slot = 1;
    status.owned = game::class_weapons({game::kSmgSlot, game::kRocketSlot});
    status.quickdraw = true;
    status.magazine = 6;
    status.switching = true;
    status.grenades = 1;
    status.cooking = false;
    status.input_sequence = 0x01020304u;
    status.switch_remaining_seconds = 0.25f;
    for (std::size_t i = 0; i < game::kMaxWeapons; ++i) {
        const float f = static_cast<float>(i);
        status.weapons[i] = {static_cast<std::uint8_t>(10 + i), 0.5f + f, 1.5f + f, i % 2 == 1};
    }
    return status;
}

TEST_CASE("WeaponStatus carries the whole loadout and the input it is current to", "[protocol]") {
    const auto bytes = encode(full_status());
    eng::ByteReader r{{bytes.data(), bytes.size()}};
    REQUIRE(game::read_message_type(r) == game::MessageType::WeaponStatus);
    const auto m = game::read_weapon_status(r);
    REQUIRE(m.has_value());
    CHECK(m->ammo == 4);
    CHECK(m->slot == 1);
    CHECK(m->owned == full_status().owned);
    CHECK(m->quickdraw);
    CHECK(m->magazine == 6);
    CHECK(m->switching);
    CHECK(m->grenades == 1);
    CHECK(m->input_sequence == 0x01020304u);
    CHECK(m->switch_remaining_seconds == 0.25f);
    for (std::size_t i = 0; i < game::kMaxWeapons; ++i) {
        INFO("weapon " << i);
        const float f = static_cast<float>(i);
        CHECK(m->weapons[i].ammo == 10 + i);
        CHECK(m->weapons[i].cooldown_seconds == 0.5f + f);
        CHECK(m->weapons[i].reload_remaining_seconds == 1.5f + f);
        CHECK(m->weapons[i].trigger_was_held == (i % 2 == 1));
    }
}

TEST_CASE("owner weapon corrections carry reload, cadence and upgrade masks",
          "[protocol][zombies]") {
    auto status = full_status();
    status.zombie_perks = 0x0f;
    status.upgrades = 1u << game::kSmgSlot;
    const auto read = [&] {
        return decode(encode(status), game::MessageType::WeaponStatus, game::read_weapon_status);
    };
    REQUIRE(read());
    CHECK(read()->zombie_perks == status.zombie_perks);
    CHECK(read()->upgrades == status.upgrades);
    SECTION("unknown machine") {
        status.zombie_perks = 0x20;
    }
    SECTION("perk limit") {
        status.zombie_perks = 0x1f;
    }
    SECTION("unowned weapon") {
        status.upgrades = 1u << game::kRifleSlot;
    }
    SECTION("melee") {
        status.upgrades = 1u << game::kKnifeSlot;
    }
    CHECK_FALSE(read());
}

TEST_CASE("a reliable spawn correction can arrive before its first class snapshot",
          "[protocol][attachments]") {
    auto status = full_status();
    status.active_class = {game::kSmgSlot, game::kRocketSlot};
    status.active_class.primary_parts = {game::Attachment::Scope2x, game::Attachment::Suppressor,
                                         game::Attachment::Foregrip, game::Attachment::Extended};
    constexpr auto type = game::MessageType::WeaponStatus;
    check_framing(status, type, game::read_weapon_status);
    const auto decoded = decode(encode(status), type, game::read_weapon_status);
    REQUIRE(decoded);
    CHECK(decoded->active_class == status.active_class);
    status.active_class.secondary_parts.muzzle = game::Attachment::Suppressor;
    CHECK_FALSE(decode(encode(status), type, game::read_weapon_status));
}

TEST_CASE("owner corrections reject forged Quickdraw and impossible weapon masks",
          "[protocol][class]") {
    const auto read = [](const std::vector<std::uint8_t>& bytes) {
        return decode(bytes, game::MessageType::WeaponStatus, game::read_weapon_status);
    };
    auto status = full_status();
    auto bytes = encode(status);
    bytes.at(bytes.size() - kClassBytes - 4) = 2;
    CHECK_FALSE(read(bytes));
    status.owned = 255;  // Survival launcher class plus every purchase
    REQUIRE(read(encode(status)));
    status.owned = (1u << game::kSmgSlot) | (1u << game::kRocketSlot);  // missing knife
    CHECK_FALSE(read(encode(status)));
    status.owned = game::class_weapons(game::PlayerClass{});  // no SMG
    CHECK_FALSE(read(encode(status)));
}

TEST_CASE("grenade kinds survive inventory, flight and the reliable burst", "[protocol][grenade]") {
    using Kind = game::GrenadeKind;
    using Msg = game::MessageType;
    for (const auto kind : {Kind::Frag, Kind::Smoke, Kind::Flash}) {
        auto status = full_status();
        status.tactical = kind;
        const auto inventory = decode(encode(status), Msg::WeaponStatus, game::read_weapon_status);
        REQUIRE(inventory);
        CHECK(inventory->tactical == kind);
        game::GrenadeStateMsg live;
        for (std::uint8_t i = 0; i < 2u * game::kMaxPlayers; ++i)
            live.grenades.push_back({i, static_cast<std::uint8_t>(i / 2), {1, 2, 3}, kind});
        const auto flight = decode(encode(live), Msg::GrenadeState, game::read_grenade_state);
        REQUIRE(flight);
        REQUIRE(flight->grenades.size() == live.grenades.size());
        CHECK(flight->grenades.back().kind == kind);
        check_framing(live, Msg::GrenadeState, game::read_grenade_state);

        const game::GrenadeExplodedMsg burst{0, game::kNoPlayer, {4, 5, 6}, kind, 0x12345678u};
        const auto event = decode(encode(burst), Msg::GrenadeExploded, game::read_grenade_exploded);
        REQUIRE(event);
        CHECK(event->kind == kind);
        CHECK(event->tick == burst.tick);
        check_framing(burst, Msg::GrenadeExploded, game::read_grenade_exploded);
    }
}

TEST_CASE("malformed grenade kinds and counts are rejected", "[protocol][grenade]") {
    using Msg = game::MessageType;
    const auto invalid = static_cast<game::GrenadeKind>(3);
    auto status = full_status();
    status.tactical = invalid;
    CHECK_FALSE(decode(encode(status), Msg::WeaponStatus, game::read_weapon_status));
    status.tactical = game::GrenadeKind::Smoke;
    status.grenades = 2;
    CHECK_FALSE(decode(encode(status), Msg::WeaponStatus, game::read_weapon_status));
    game::GrenadeStateMsg live;
    live.grenades.push_back({2, 1, {}, invalid});
    CHECK_FALSE(decode(encode(live), Msg::GrenadeState, game::read_grenade_state));
    game::GrenadeExplodedMsg burst;
    burst.kind = invalid;
    CHECK_FALSE(decode(encode(burst), Msg::GrenadeExploded, game::read_grenade_exploded));
    live.grenades.resize(game::GrenadeStateMsg::kMaxLive);
    live.grenades.front().kind = game::GrenadeKind::Flash;
    auto bytes = encode(live);
    ++bytes.at(1);
    bytes.resize(bytes.size() + 15);
    CHECK_FALSE(decode(bytes, Msg::GrenadeState, game::read_grenade_state));
}

TEST_CASE("a flash delivers one bounded finite intensity", "[protocol][grenade]") {
    const auto read = [](float value) {
        return decode(encode(game::FlashedMsg{value}), game::MessageType::Flashed,
                      game::read_flashed);
    };
    for (float value : {0.0f, 0.375f, 1.0f}) {
        const auto msg = read(value);
        REQUIRE(msg);
        CHECK(msg->intensity == value);
    }
    check_framing(game::FlashedMsg{1.0f}, game::MessageType::Flashed, game::read_flashed);
    CHECK_FALSE(read(-0.01f));
    CHECK_FALSE(read(1.01f));
    CHECK_FALSE(read(std::numeric_limits<float>::infinity()));
    CHECK_FALSE(read(std::numeric_limits<float>::quiet_NaN()));
}

TEST_CASE("a WeaponStatus that would wedge the predicted tick is rejected", "[protocol]") {
    const auto decodes = [](const std::vector<std::uint8_t>& bytes) {
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        return game::read_weapon_status(r).has_value();
    };
    REQUIRE(decodes(encode(full_status())));

    // A negative timer, or an absurd one. The client runs its own weapon
    // tick from these, and a cooldown of a day is a gun that never fires.
    for (const float bad : {-0.01f, 61.0f}) {
        INFO("timer " << bad);
        auto status = full_status();
        status.weapons[2].cooldown_seconds = bad;
        CHECK_FALSE(decodes(encode(status)));
        status = full_status();
        status.weapons[4].reload_remaining_seconds = bad;
        CHECK_FALSE(decodes(encode(status)));
        status = full_status();
        status.switch_remaining_seconds = bad;
        CHECK_FALSE(decodes(encode(status)));
    }
    // Each weapon's trigger flag ends its ten-byte slot record.
    auto bytes = encode(full_status());
    bytes.at(16 + 10 * game::kMaxWeapons - 1) = 2;
    CHECK_FALSE(decodes(bytes));
    // Short by one, and long by one.
    bytes = encode(full_status());
    bytes.pop_back();
    CHECK_FALSE(decodes(bytes));
    bytes = encode(full_status());
    bytes.push_back(0);
    CHECK_FALSE(decodes(bytes));
}

TEST_CASE("weapon correction preserves bounded recoil and aim progress", "[protocol][recoil]") {
    auto status = full_status();
    status.recoil = {-0.25f, 0.75f, 32, 0.125f};
    status.ads_fraction = 0.625f;
    const auto read = [&] {
        return decode(encode(status), game::MessageType::WeaponStatus, game::read_weapon_status);
    };
    const auto packet = read();
    REQUIRE(packet);
    CHECK(packet->recoil.yaw == -0.25f);
    CHECK(packet->recoil.pitch == 0.75f);
    CHECK(packet->recoil.shots == 32);
    CHECK(packet->recoil.idle == 0.125f);
    CHECK(packet->ads_fraction == 0.625f);
    check_framing(status, game::MessageType::WeaponStatus, game::read_weapon_status);

    SECTION("bad shot index") {
        status.recoil.shots = 33;
    }
    SECTION("yaw exceeds bounds") {
        status.recoil.yaw = -1.01f;
    }
    SECTION("pitch exceeds bounds") {
        status.recoil.pitch = 1.01f;
    }
    SECTION("nonfinite kick") {
        status.recoil.pitch = std::numeric_limits<float>::infinity();
    }
    SECTION("negative timer") {
        status.recoil.idle = -0.1f;
    }
    SECTION("timer exceeds bounds") {
        status.recoil.idle = 61.0f;
    }
    SECTION("negative ADS") {
        status.ads_fraction = -0.1f;
    }
    SECTION("excess ADS") {
        status.ads_fraction = 1.01f;
    }
    SECTION("nonfinite ADS") {
        status.ads_fraction = std::numeric_limits<float>::quiet_NaN();
    }
    CHECK_FALSE(read());
}

TEST_CASE("hit confirmations validate kind and victim", "[protocol][hit]") {
    using Kind = game::HitKind;
    game::HitConfirmMsg event;
    event.victim = 7;
    const auto read = [&] {
        return decode(encode(event), game::MessageType::HitConfirm, game::read_hit_confirm);
    };
    for (const auto kind : {Kind::Body, Kind::Headshot, Kind::Kill}) {
        event.kind = kind;
        const auto packet = read();
        REQUIRE(packet);
        CHECK(packet->kind == kind);
        CHECK(packet->victim == 7);
        check_framing(event, game::MessageType::HitConfirm, game::read_hit_confirm);
    }
    event.kind = static_cast<Kind>(3);
    CHECK_FALSE(read());
    event.kind = Kind::Body;
    event.victim = game::kMaxPlayers;
    CHECK_FALSE(read());
    event.victim = game::kNoPlayer;
    CHECK_FALSE(read());
    // Zombies (M126) are not players. A hit on one names the zombie marker.
    event.victim = game::kZombieTarget;
    REQUIRE(read());
    CHECK(read()->victim == game::kZombieTarget);
}

TEST_CASE("hostile combat messages are rejected", "[protocol]") {
    {
        game::PlayerDamagedMsg hit{1, 0, 150.0f, 1.0f};
        const auto read = [&] {
            return decode(encode(hit), game::MessageType::PlayerDamaged, game::read_player_damaged);
        };
        REQUIRE(read());
        hit.health += 0.5f;
        CHECK_FALSE(read());
    }
    // Shooter id out of range.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::FireEvent));
        w.u8(99);  // invalid shooter
        for (int i = 0; i < 6; ++i) {
            w.f32(0.0f);
        }
        w.u8(game::kNoPlayer);
        eng::ByteReader r{w.data()};
        game::read_message_type(r);
        CHECK(game::read_fire_event(r) == std::nullopt);
    }
    // Negative health.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::PlayerDamaged));
        w.u8(0);
        w.u8(1);
        w.f32(-5.0f);
        eng::ByteReader r{w.data()};
        game::read_message_type(r);
        CHECK(game::read_player_damaged(r) == std::nullopt);
    }
    // Invalid match phase.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::MatchState));
        w.u8(7);
        w.u16(100);
        eng::ByteReader r{w.data()};
        game::read_message_type(r);
        CHECK(game::read_match_state(r) == std::nullopt);
    }
}

TEST_CASE("warmup uses its own match phase", "[protocol][match]") {
    game::MatchStateMsg state{game::MatchPhase::Warmup, 60};
    const auto packet =
        decode(encode(state), game::MessageType::MatchState, game::read_match_state);
    REQUIRE(packet);
    CHECK(packet->phase == game::MatchPhase::Warmup);
    CHECK(packet->seconds_remaining == 60);
    state.phase = static_cast<game::MatchPhase>(3);
    CHECK_FALSE(decode(encode(state), game::MessageType::MatchState, game::read_match_state));
}

TEST_CASE("the highlight preserves tracks, tracers and kills on the same tick",
          "[protocol][highlight]") {
    game::HighlightMsg clip;
    clip.hero = 3;
    clip.score = 250;
    clip.duration_ticks = 120;
    clip.tracks = {{3,
                    "Ace",
                    game::Team::A,
                    {{0, {1, 2, 3}, 0.5f, -0.25f, game::kFlagAlive, 2},
                     {120, {4, 5, 6}, 1.0f, 0.2f, game::kFlagCrouching, 0}}},
                   {1, "Two", game::Team::B, {{45, {2, 3, 4}, 0.0f, 0.0f, game::kFlagTeamB, 1}}}};
    clip.events = {{120, 3, game::kNoPlayer, 2, {4, 5, 6}, {2, 3, 4}}, {120, 3, 1, 0, {}, {}}};
    constexpr auto type = game::MessageType::Highlight;
    const auto bytes = encode(clip);
    check_framing(clip, type, game::read_highlight);
    const auto result = decode(bytes, type, game::read_highlight);
    REQUIRE(result);
    CHECK(result->hero == 3);
    CHECK(result->score == 250);
    CHECK(result->duration_ticks == 120);
    REQUIRE(result->tracks.size() == 2);
    CHECK(result->tracks[1].name == "Two");
    CHECK(result->tracks[1].id == 1);
    CHECK(result->tracks[1].team == game::Team::B);
    const auto& samples = result->tracks[0].samples;
    REQUIRE(samples.size() == 2);
    CHECK(samples[0].position == clip.tracks[0].samples[0].position);
    CHECK(samples[0].yaw == Catch::Approx(0.5f).margin(0.00005f));
    CHECK(samples[0].pitch == Catch::Approx(-0.25f).margin(0.000025f));
    CHECK(samples[0].slot == 2);
    CHECK(samples[1].tick == 120);
    CHECK(samples[1].flags == game::kFlagCrouching);
    REQUIRE(result->events.size() == 2);
    CHECK(result->events[0].actor == 3);
    CHECK(result->events[0].victim == game::kNoPlayer);
    CHECK(result->events[0].slot == 2);
    CHECK(result->events[0].from == clip.events[0].from);
    CHECK(result->events[0].to == clip.events[0].to);
    CHECK(result->events[1].victim == 1);
    CHECK(result->events[1].tick == 120);
}

TEST_CASE("highlight stab flags are valid only on knife attacks", "[protocol][highlight]") {
    constexpr auto type = game::MessageType::Highlight;
    game::HighlightMsg clip;
    clip.score = 100;
    clip.duration_ticks = 60;
    clip.tracks = {{0, "A", game::Team::A, {{}}}, {1, "B", game::Team::B, {{}}}};
    clip.events = {{0, 0, game::kNoPlayer, game::kKnifeSlot},
                   {60, 0, game::kNoPlayer, game::kKnifeSlot, {}, {}, true}};
    check_framing(clip, type, game::read_highlight);
    const auto result = decode(encode(clip), type, game::read_highlight);
    REQUIRE(result);
    REQUIRE(result->events.size() == 2);
    CHECK_FALSE(result->events.front().stab);
    CHECK(result->events.back().stab);
    CHECK(result->events.back().slot == game::kKnifeSlot);

    auto malformed = encode(clip);
    malformed.back() = 2;
    CHECK_FALSE(decode(malformed, type, game::read_highlight));
    SECTION("kill") {
        clip.events.back().victim = 1;
    }
    SECTION("gun") {
        clip.events.back().slot = game::kRifleSlot;
    }
    CHECK_FALSE(decode(encode(clip), type, game::read_highlight));
}

TEST_CASE("a maximum highlight stays under 60 KB", "[protocol][highlight]") {
    game::HighlightMsg clip;
    clip.score = 100;
    clip.duration_ticks = game::kHighlightMaxTicks;
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        auto& track = clip.tracks.emplace_back();
        track.id = id;
        track.name.assign(game::kMaxNameLength, 'n');
        for (std::uint16_t i = 0; i < game::kHighlightMaxSamples; ++i) {
            auto& sample = track.samples.emplace_back();
            sample.tick = static_cast<std::uint16_t>(3 * i);
        }
    }
    clip.events.resize(game::kHighlightMaxEvents);
    const auto bytes = encode(clip);
    REQUIRE(bytes.size() == 53450);
    CHECK(bytes.size() < 60000);
    const auto result = decode(bytes, game::MessageType::Highlight, game::read_highlight);
    REQUIRE(result);
    REQUIRE(result->tracks.size() == game::kMaxPlayers);
    CHECK(result->tracks.back().samples.size() == 160);
    CHECK(result->events.size() == 64);

    // An oversized count is rejected even if the bytes after it look valid.
    auto bad = bytes;
    bad[8] = game::kMaxPlayers + 1;
    CHECK_FALSE(decode(bad, game::MessageType::Highlight, game::read_highlight));
    bad = bytes;
    bad[9 + 1 + 1 + game::kMaxNameLength + 1] = 161;
    CHECK_FALSE(decode(bad, game::MessageType::Highlight, game::read_highlight));
    bad = bytes;
    bad[bytes.size() - 64 * 30 - 1] = 65;
    CHECK_FALSE(decode(bad, game::MessageType::Highlight, game::read_highlight));
}

TEST_CASE("highlight readers reject invalid cameras, references and timing",
          "[protocol][highlight]") {
    game::HighlightMsg clip;
    clip.score = 100;
    clip.duration_ticks = 12;
    clip.tracks = {{0, "A", game::Team::A, {{}, {3}}}, {1, "B", game::Team::B, {{}}}};
    clip.events = {{3, 0}, {6, 0, 1}};
    const auto valid = [&](const auto& message) {
        return decode(encode(message), game::MessageType::Highlight, game::read_highlight)
            .has_value();
    };
    REQUIRE(valid(clip));
    const auto rejects = [&](auto change) {
        auto bad = clip;
        change(bad);
        CHECK_FALSE(valid(bad));
    };
    rejects([](auto& m) { m.score = 0; });
    rejects([](auto& m) { m.hero = 2; });
    rejects([](auto& m) { m.duration_ticks = 0; });
    rejects([](auto& m) { m.duration_ticks = 481; });
    rejects([](auto& m) { m.tracks.clear(); });
    rejects([](auto& m) { m.tracks[1].id = 0; });
    rejects([](auto& m) { m.tracks[1].id = game::kMaxPlayers; });
    rejects([](auto& m) { m.tracks[0].name.clear(); });
    rejects([](auto& m) { m.tracks[0].name.assign(17, 'a'); });
    rejects([](auto& m) { m.tracks[0].team = static_cast<game::Team>(2); });
    rejects([](auto& m) { m.tracks[0].samples.clear(); });
    rejects([](auto& m) { m.tracks[0].samples[1].tick = 0; });
    rejects([](auto& m) { m.tracks[0].samples[1].tick = 13; });
    rejects([](auto& m) {
        m.tracks[0].samples[0].position.x = std::numeric_limits<float>::infinity();
    });
    rejects([](auto& m) { m.tracks[0].samples[0].pitch = 2.0f; });
    rejects([](auto& m) { m.tracks[0].samples[0].yaw = std::numeric_limits<float>::quiet_NaN(); });
    rejects([](auto& m) { m.tracks[0].samples[0].slot = game::kMaxWeapons; });
    rejects([](auto& m) { m.tracks[0].samples[0].flags = 0x80; });
    rejects([](auto& m) { m.events[1].tick = 2; });
    rejects([](auto& m) { m.events[1].tick = 13; });
    rejects([](auto& m) { m.events[0].actor = 2; });
    rejects([](auto& m) { m.events[0].actor = game::kNoPlayer; });
    rejects([](auto& m) { m.events[1].victim = 2; });
    rejects([](auto& m) { m.events[1].victim = 0; });
    rejects([](auto& m) { m.events[1].slot = game::kMaxWeapons; });
    rejects([](auto& m) { m.events[0].to.z = std::numeric_limits<float>::quiet_NaN(); });
}

TEST_CASE("a summary carries final rows and eligible accolades", "[protocol][match]") {
    game::MatchSummaryMsg summary;
    summary.winner = 6;
    summary.rows = {{6, "winner", game::Team::B, 9, 3, 2, 1034, 81, 32, 4, 4017},
                    {1, "ally", game::Team::A, 4, 3, 6, 720, 19, 11, 7, 820}};
    summary.most_damage = 6;
    summary.best_accuracy = 6;
    summary.most_objectives = 1;
    constexpr auto type = game::MessageType::MatchSummary;
    const auto read = [&] { return decode(encode(summary), type, game::read_match_summary); };
    check_framing(summary, type, game::read_match_summary);
    const auto packet = read();
    REQUIRE(packet);
    CHECK(packet->winner == 6);
    REQUIRE(packet->rows.size() == 2);
    const auto& row = packet->rows[0];
    CHECK(row.id == 6);
    CHECK(row.name == "winner");
    CHECK(row.team == game::Team::B);
    CHECK(row.kills == 9);
    CHECK(row.deaths == 3);
    CHECK(row.assists == 2);
    CHECK(row.damage == 1034);
    CHECK(row.shots == 81);
    CHECK(row.hits == 32);
    CHECK(row.objectives == 4);
    CHECK(row.longest_ticks == 4017);
    CHECK(packet->most_damage == 6);
    CHECK(packet->best_accuracy == 6);
    CHECK(packet->most_objectives == 1);

    SECTION("winner must identify a player or a side") {
        summary.winner = 5;
        CHECK_FALSE(read());
        summary.winner = game::kMaxPlayers;
        CHECK_FALSE(read());
        summary.winner = game::kNoPlayer;
        CHECK(read());
    }
    SECTION("duplicate and invalid ids") {
        summary.rows[1].id = 6;
        summary.most_objectives = 6;
        CHECK_FALSE(read());
        summary.rows[1].id = game::kMaxPlayers;
        CHECK_FALSE(read());
    }
    SECTION("unrecognized team") {
        summary.rows[0].team = static_cast<game::Team>(2);
        CHECK_FALSE(read());
    }
    SECTION("oversize name") {
        summary.rows[0].name.assign(game::kMaxNameLength + 1, 'x');
        CHECK_FALSE(read());
    }
    SECTION("impossible accuracy or ineligible player") {
        summary.best_accuracy = 1;
        CHECK_FALSE(read());
        summary.best_accuracy = game::kNoPlayer;
        CHECK(read());
        summary.rows[1].hits = 20;
        CHECK_FALSE(read());
    }
    SECTION("unknown award recipient") {
        summary.most_damage = 7;
        CHECK_FALSE(read());
        summary.most_damage = 1;
        summary.most_objectives = 254;
        CHECK_FALSE(read());
    }
    SECTION("bounded player count") {
        auto bytes = encode(summary);
        bytes[2] = game::kMaxPlayers + 1;
        CHECK_FALSE(decode(bytes, type, game::read_match_summary));
    }
}

TEST_CASE("a vote contains just a zero-based index", "[protocol][vote]") {
    constexpr auto type = game::MessageType::VoteCast;
    check_framing(game::VoteCastMsg{2}, type, game::read_vote_cast);
    for (std::uint8_t index = 0; index < 4; ++index) {
        const auto packet = decode(encode(game::VoteCastMsg{index}), type, game::read_vote_cast);
        if (index == 3) {
            CHECK_FALSE(packet);
        } else {
            REQUIRE(packet);
            CHECK(packet->index == index);
        }
    }
}

TEST_CASE("vote tallies bound the ballot and total votes", "[protocol][vote]") {
    constexpr auto type = game::MessageType::VoteTally;
    game::VoteTallyMsg tally;
    tally.choices = {{"maps/arena03.glb", game::MatchMode::Ctf, 1},
                     {"maps/arena04.glb", game::MatchMode::Search, 2},
                     {"maps/arena03.glb", game::MatchMode::Domination, 5}};
    const auto read = [&] { return decode(encode(tally), type, game::read_vote_tally); };
    check_framing(tally, type, game::read_vote_tally);
    const auto packet = read();
    REQUIRE(packet);
    REQUIRE(packet->choices.size() == 3);
    CHECK(packet->choices[0].map == "maps/arena03.glb");
    CHECK(packet->choices[1].mode == game::MatchMode::Search);
    CHECK(packet->choices[2].votes == 5);
    auto bytes = encode(tally);
    bytes[1] = 4;
    CHECK_FALSE(decode(bytes, type, game::read_vote_tally));
    tally.choices.back().votes = game::kMaxPlayers - 3;
    CHECK(read());
    ++tally.choices.back().votes;
    CHECK_FALSE(read());
    tally.choices.back() = tally.choices.front();
    CHECK_FALSE(read());
    tally.choices.resize(1);
    CHECK(read());
    tally.choices[0].mode = kUnknownMode;
    CHECK_FALSE(read());
    tally.choices[0].mode = game::MatchMode::Tdm;
    tally.choices[0].map = std::string(65, 'x');
    CHECK_FALSE(read());
    tally.choices.clear();
    CHECK_FALSE(read());
}

TEST_CASE("hostile packets are rejected", "[protocol]") {
    // Unknown message type.
    {
        const std::uint8_t bytes[] = {200};
        eng::ByteReader r{{bytes, 1}};
        CHECK(game::read_message_type(r) == std::nullopt);
    }
    // Wrong protocol version in hello.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::ClientHello));
        w.u16(game::kProtocolVersion + 1);
        w.str("x");
        w.u8(0);
        w.u8(0);
        eng::ByteReader r{w.data()};
        game::read_message_type(r);
        CHECK(game::read_client_hello(r) == std::nullopt);
    }
    // Input with too many commands.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::Input));
        w.u32(10);
        w.u32(1);
        w.u32(0);  // view tick
        w.u8(9);   // count 9 > redundancy 3
        eng::ByteReader r{w.data()};
        game::read_message_type(r);
        CHECK(game::read_input_packet(r) == std::nullopt);
    }
    // Input with an insane pitch.
    {
        game::InputPacket packet;
        packet.newest_sequence = 1;
        game::InputCommand c;
        c.pitch = 3.0f;  // ~172 degrees: impossible
        packet.commands.push_back(c);
        const auto bytes = encode(packet);
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        CHECK(game::read_input_packet(r) == std::nullopt);
    }
    // Truncated snapshot.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::Snapshot));
        w.u32(5);
        eng::ByteReader r{w.data()};
        game::read_message_type(r);
        CHECK(game::read_snapshot(r) == std::nullopt);
    }
    // Trailing garbage after a valid message.
    {
        auto bytes = encode(game::PlayerLeft{1});
        bytes.push_back(0xFF);
        eng::ByteReader r{{bytes.data(), bytes.size()}};
        game::read_message_type(r);
        CHECK(game::read_player_left(r) == std::nullopt);
    }
}

TEST_CASE("the leaderboard round-trips and rejects hostile input", "[protocol]") {
    game::LeaderboardMsg sent;
    sent.entries.push_back({"alice", 12, 3, 2, game::kMaxSurvivalWave});
    sent.entries.push_back({"bob", 4, 9, 1});

    const auto bytes = encode(sent);
    eng::ByteReader r{{bytes.data(), bytes.size()}};
    REQUIRE(game::read_message_type(r) == game::MessageType::Leaderboard);
    const auto got = game::read_leaderboard(r);
    REQUIRE(got.has_value());
    REQUIRE(got->entries.size() == 2);
    CHECK(got->entries[0].name == "alice");
    CHECK(got->entries[0].kills == 12);
    CHECK(got->entries[0].deaths == 3);
    CHECK(got->entries[0].matches == 2);
    CHECK(got->entries[0].best_wave == game::kMaxSurvivalWave);
    CHECK(got->entries[1].name == "bob");
    CHECK(got->entries[1].best_wave == 0);
    sent.entries.back().best_wave = game::kMaxSurvivalWave + 1;
    CHECK_FALSE(decode(encode(sent), game::MessageType::Leaderboard, game::read_leaderboard));

    // The writer truncates rather than trusting its caller: the wire count is
    // a u8 and the reader enforces the same cap, so an over-long board must
    // not produce a message the reader will then reject.
    {
        game::LeaderboardMsg huge;
        for (std::size_t i = 0; i < game::kLeaderboardSize * 3; ++i) {
            huge.entries.push_back({"p" + std::to_string(i), 1, 1, 1});
        }
        const auto encoded = encode(huge);
        eng::ByteReader reader{{encoded.data(), encoded.size()}};
        game::read_message_type(reader);
        const auto parsed = game::read_leaderboard(reader);
        REQUIRE(parsed.has_value());
        CHECK(parsed->entries.size() == game::kLeaderboardSize);
    }

    // A declared count beyond the cap is an allocation request, not a message.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::Leaderboard));
        w.u8(255);
        eng::ByteReader reader{w.data()};
        game::read_message_type(reader);
        CHECK(game::read_leaderboard(reader) == std::nullopt);
    }

    // Truncated at every possible point.
    for (std::size_t cut = 1; cut < bytes.size(); ++cut) {
        std::vector<std::uint8_t> partial{bytes.begin(),
                                          bytes.begin() + static_cast<std::ptrdiff_t>(cut)};
        eng::ByteReader reader{{partial.data(), partial.size()}};
        game::read_message_type(reader);
        CHECK(game::read_leaderboard(reader) == std::nullopt);
    }

    // Trailing garbage.
    {
        auto extra = bytes;
        extra.push_back(0xFF);
        eng::ByteReader reader{{extra.data(), extra.size()}};
        game::read_message_type(reader);
        CHECK(game::read_leaderboard(reader) == std::nullopt);
    }
}

TEST_CASE("the rating leaders are a separate top ten with public tiers only",
          "[protocol][profile]") {
    constexpr auto type = game::MessageType::Leaderboard;
    constexpr auto read = game::read_leaderboard;
    game::LeaderboardMsg sent;
    sent.entries.push_back({"alice", 500, 100, 10, 0, game::RankTier::Bronze});
    sent.rated.push_back({"chris", 210, 30, 12, 8, game::RankTier::Diamond});
    sent.rated.push_back(sent.entries.front());
    check_framing(sent, type, read);
    const auto got = decode(encode(sent), type, read);
    REQUIRE(got);
    REQUIRE(got->entries.size() == 1);
    CHECK(got->entries.front().tier == game::RankTier::Bronze);
    REQUIRE(got->rated.size() == 2);
    CHECK(got->rated[0].name == "chris");
    CHECK(got->rated[0].tier == game::RankTier::Diamond);
    CHECK(got->rated[0].best_wave == 8);
    CHECK(got->rated[1].name == "alice");

    sent.entries.clear();
    sent.rated.resize(game::kLeaderboardSize + 1, got->rated.front());
    const auto capped = encode(sent);
    const auto board = decode(capped, type, read);
    REQUIRE(board);
    CHECK(board->rated.size() == game::kLeaderboardSize);
    auto bytes = capped;
    bytes[2] = 11;
    CHECK_FALSE(decode(bytes, type, read));
    bytes = capped;
    // Each row ends with its tier, then the best Zombies round (u16).
    const auto tier = bytes.size() - 4;  // final byte is the escape board count
    bytes[tier] = 0;                     // Unranked profiles cannot appear in the rating order.
    CHECK_FALSE(decode(bytes, type, read));
    bytes[tier] = 6;
    CHECK_FALSE(decode(bytes, type, read));
    bytes = capped;
    bytes[bytes.size() - 2] = 0x04;  // round 1024 is past the last round
    CHECK_FALSE(decode(bytes, type, read));
    sent.entries.push_back(got->entries.front());
    sent.entries.front().tier = static_cast<game::RankTier>(6);
    CHECK_FALSE(decode(encode(sent), type, read));
}

TEST_CASE("the killcam round-trips and rejects hostile input", "[protocol]") {
    game::KillCamMsg sent;
    sent.killer = 3;
    sent.samples.push_back({{1.0f, 2.0f, 3.0f}, 0.5f, -0.25f});
    sent.samples.push_back({{4.0f, 5.0f, 6.0f}, -1.5f, 0.75f});

    const auto bytes = encode(sent);
    eng::ByteReader r{{bytes.data(), bytes.size()}};
    REQUIRE(game::read_message_type(r) == game::MessageType::KillCam);
    const auto got = game::read_kill_cam(r);
    REQUIRE(got.has_value());
    CHECK(got->killer == 3);
    REQUIRE(got->samples.size() == 2);
    CHECK(got->samples[0].position.y == Catch::Approx(2.0f));
    CHECK(got->samples[0].yaw == Catch::Approx(0.5f));
    CHECK(got->samples[1].pitch == Catch::Approx(0.75f));

    // The writer truncates rather than trusting its caller; the count is a u8
    // and the reader enforces the same cap.
    {
        game::KillCamMsg huge;
        huge.killer = 1;
        for (std::size_t i = 0; i < game::kKillCamSamples * 2; ++i) {
            huge.samples.push_back({{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f});
        }
        const auto encoded = encode(huge);
        eng::ByteReader reader{{encoded.data(), encoded.size()}};
        game::read_message_type(reader);
        const auto parsed = game::read_kill_cam(reader);
        REQUIRE(parsed.has_value());
        CHECK(parsed->samples.size() == game::kKillCamSamples);
    }

    // A count past the cap is an allocation request, not a message.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::KillCam));
        w.u8(0);
        w.u8(255);
        eng::ByteReader reader{w.data()};
        game::read_message_type(reader);
        CHECK(game::read_kill_cam(reader) == std::nullopt);
    }

    // A NaN would not crash -- it would drive the camera transform to
    // nowhere and produce a black screen nobody could explain.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::KillCam));
        w.u8(0);
        w.u8(1);
        w.u32(0x7FC00000u);  // quiet NaN
        for (int i = 0; i < 4; ++i) {
            w.f32(0.0f);
        }
        eng::ByteReader reader{w.data()};
        game::read_message_type(reader);
        CHECK(game::read_kill_cam(reader) == std::nullopt);
    }

    // An out-of-range killer id, which would index a player array.
    {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(game::MessageType::KillCam));
        w.u8(200);  // neither a valid slot nor kNoPlayer
        w.u8(0);
        eng::ByteReader reader{w.data()};
        game::read_message_type(reader);
        CHECK(game::read_kill_cam(reader) == std::nullopt);
    }

    // Truncated at every offset, and trailing junk.
    for (std::size_t cut = 1; cut < bytes.size(); ++cut) {
        std::vector<std::uint8_t> partial{bytes.begin(),
                                          bytes.begin() + static_cast<std::ptrdiff_t>(cut)};
        eng::ByteReader reader{{partial.data(), partial.size()}};
        game::read_message_type(reader);
        CHECK(game::read_kill_cam(reader) == std::nullopt);
    }
    {
        auto extra = bytes;
        extra.push_back(0xFF);
        eng::ByteReader reader{{extra.data(), extra.size()}};
        game::read_message_type(reader);
        CHECK(game::read_kill_cam(reader) == std::nullopt);
    }
}

// --- WebRTC signalling (M19b) ----------------------------------------------
// These three are the only messages the game layer never sees; a signalling
// router in front of ServerGame consumes them. That makes their framing the
// only thing standing between a hostile browser and the SDP parser.

TEST_CASE("rtc offer and answer round-trip a realistic SDP", "[protocol]") {
    const std::string sdp =
        "v=0\r\no=- 4611731400430051336 2 IN IP4 127.0.0.1\r\ns=-\r\n" + std::string(3000, 'a');

    eng::ByteWriter w;
    write(w, game::RtcOfferMsg{sdp});
    eng::ByteReader r{w.data()};
    REQUIRE(game::read_message_type(r) == game::MessageType::RtcOffer);
    const auto offer = game::read_rtc_offer(r);
    REQUIRE(offer);
    CHECK(offer->sdp == sdp);

    eng::ByteWriter w2;
    write(w2, game::RtcAnswerMsg{sdp});
    eng::ByteReader r2{w2.data()};
    REQUIRE(game::read_message_type(r2) == game::MessageType::RtcAnswer);
    const auto answer = game::read_rtc_answer(r2);
    REQUIRE(answer);
    CHECK(answer->sdp == sdp);
}

TEST_CASE("rtc candidate round-trips", "[protocol]") {
    eng::ByteWriter w;
    write(w, game::RtcCandidateMsg{"candidate:1 1 UDP 2130706431 192.168.1.2 54321 typ host", "0"});
    eng::ByteReader r{w.data()};
    REQUIRE(game::read_message_type(r) == game::MessageType::RtcCandidate);
    const auto candidate = game::read_rtc_candidate(r);
    REQUIRE(candidate);
    CHECK(candidate->candidate == "candidate:1 1 UDP 2130706431 192.168.1.2 54321 typ host");
    CHECK(candidate->mid == "0");
}

TEST_CASE("an oversized SDP is rejected rather than allocated", "[protocol]") {
    // Hand-framed: the writer would never produce this, but a peer can.
    eng::ByteWriter w;
    w.u8(static_cast<std::uint8_t>(game::MessageType::RtcOffer));
    w.u16(60000);  // claims 60 KB, sends none
    eng::ByteReader r{w.data()};
    REQUIRE(game::read_message_type(r) == game::MessageType::RtcOffer);
    CHECK_FALSE(game::read_rtc_offer(r).has_value());
}

TEST_CASE("signalling messages reject trailing bytes", "[protocol]") {
    eng::ByteWriter w;
    write(w, game::RtcAnswerMsg{"v=0"});
    std::vector<std::uint8_t> raw{w.data().begin(), w.data().end()};
    raw.push_back(0x00);  // one byte too many

    eng::ByteReader r{raw};
    REQUIRE(game::read_message_type(r) == game::MessageType::RtcAnswer);
    CHECK_FALSE(game::read_rtc_answer(r).has_value());
}

TEST_CASE("The standalone decoder covers and frames every message seed", "[protocol][fuzz]") {
    constexpr auto last = static_cast<std::size_t>(game::kLastMessageType);
    std::array<bool, last + 1> seen{};
    CHECK_FALSE(game::decode_message({}));
    CHECK_FALSE(game::decode_message(std::array<std::uint8_t, 1>{0}));
    CHECK_FALSE(game::decode_message(std::array<std::uint8_t, 1>{last + 1}));
    for (auto& bytes : game::message_seeds()) {
        REQUIRE_FALSE(bytes.empty());
        const auto type = bytes.front();
        CAPTURE(type);
        REQUIRE(type > 0);
        REQUIRE(type <= last);
        seen[type] = true;
        REQUIRE(game::decode_message(bytes));
        for (std::size_t cut = 1; cut < bytes.size(); ++cut) {
            CAPTURE(cut);
            CHECK_FALSE(game::decode_message(std::span{bytes}.first(cut)));
        }
        bytes.push_back(0xff);
        CHECK_FALSE(game::decode_message(bytes));
    }
    for (std::size_t type = 1; type <= last; ++type) {
        CAPTURE(type);
        CHECK(seen[type]);
    }
}

TEST_CASE("every message type is inside the accepted type range", "[protocol]") {
    // read_message_type bounds-checks against the LAST enumerator, so adding
    // a message without moving that bound silently makes it unreadable.
    //
    // THIS TEST IS SUPPOSED TO FAIL when a message is added and the bound is
    // not moved with it -- and it did exactly that when M50 added ChatSend
    // past what was then the end. Update kLastMessageType below along with
    // the enum; that is the point of it being written down twice.
    // The bound now lives beside the enum and the reader uses it, so this
    // reads the same constant rather than a second copy that can go stale
    // independently. M55 is why: two new types were added and both copies
    // still said MapChange, so the reader refused every grenade message and
    // THIS TEST PASSED -- it compares the copies, and two stale copies agree.
    constexpr auto kLastMessageType = game::kLastMessageType;

    for (const auto type :
         {game::MessageType::ClientHello, game::MessageType::RtcOffer, game::MessageType::RtcAnswer,
          game::MessageType::RtcCandidate, game::MessageType::ChatSend,
          game::MessageType::MapChange, game::MessageType::GrenadeState, kLastMessageType}) {
        eng::ByteWriter w;
        w.u8(static_cast<std::uint8_t>(type));
        eng::ByteReader r{w.data()};
        CHECK(game::read_message_type(r) == type);
    }
    // ...and one past the end is still refused.
    eng::ByteWriter w;
    w.u8(static_cast<std::uint8_t>(kLastMessageType) + 1);
    eng::ByteReader r{w.data()};
    CHECK_FALSE(game::read_message_type(r).has_value());
}

TEST_CASE("voice frames preserve binary payloads and sequence boundaries in both directions",
          "[protocol][voice]") {
    constexpr auto type = game::MessageType::VoiceFrame;
    game::VoiceFrameMsg frame{game::kNoPlayer, 0, {0x00}};
    const auto upload = decode(encode(frame), type, game::read_voice_frame);
    REQUIRE(upload);
    CHECK(upload->player_id == game::kNoPlayer);
    CHECK(upload->sequence == 0);
    CHECK(upload->opus == frame.opus);

    frame.player_id = game::kMaxPlayers - 1;
    frame.sequence = 65535;
    frame.opus.resize(game::kMaxVoiceBytes, 0xff);
    check_framing(frame, type, game::read_voice_frame);
    const auto bytes = encode(frame);
    CHECK(bytes.size() == 5 + game::kMaxVoiceBytes);
    const auto relay = decode(bytes, type, game::read_voice_frame);
    REQUIRE(relay);
    CHECK(relay->player_id == frame.player_id);
    CHECK(relay->sequence == frame.sequence);
    CHECK(relay->opus == frame.opus);
}

TEST_CASE("voice frames reject invalid speaker IDs and malformed lengths", "[protocol][voice]") {
    constexpr auto type = game::MessageType::VoiceFrame;
    auto bytes = encode(game::VoiceFrameMsg{game::kMaxPlayers, 45, {0x42}});
    CHECK_FALSE(decode(bytes, type, game::read_voice_frame));
    bytes[1] = 0;
    bytes[4] = 0;
    bytes.resize(5);
    CHECK_FALSE(decode(bytes, type, game::read_voice_frame));
    // The declared length matches exactly but is outside the packet cap.
    bytes[4] = game::kMaxVoiceBytes + 1;
    bytes.resize(5 + game::kMaxVoiceBytes + 1);
    CHECK_FALSE(decode(bytes, type, game::read_voice_frame));
    game::VoiceFrameMsg oversized;
    oversized.opus.resize(257);
    CHECK_FALSE(decode(encode(oversized), type, game::read_voice_frame));
}

TEST_CASE("voice mute accepts only player slots and a single boolean", "[protocol][voice]") {
    constexpr auto type = game::MessageType::VoiceMute;
    for (const bool muted : {false, true}) {
        const game::VoiceMuteMsg message{0, muted};
        check_framing(message, type, game::read_voice_mute);
        const auto out = decode(encode(message), type, game::read_voice_mute);
        REQUIRE(out);
        CHECK(out->player_id == message.player_id);
        CHECK(out->muted == muted);
    }
    auto bytes = encode(game::VoiceMuteMsg{game::kNoPlayer, true});
    CHECK_FALSE(decode(bytes, type, game::read_voice_mute));
    bytes[1] = game::kMaxPlayers;
    CHECK_FALSE(decode(bytes, type, game::read_voice_mute));
    bytes[1] = 1;
    bytes[2] = 2;
    CHECK_FALSE(decode(bytes, type, game::read_voice_mute));
}

TEST_CASE("ping requests carry only the chosen callout", "[protocol][ping]") {
    using Callout = game::Callout;
    constexpr auto type = game::MessageType::PingRequest;
    for (const auto callout :
         {Callout::Auto, Callout::Enemy, Callout::Defend, Callout::Help, Callout::OnMyWay}) {
        CAPTURE(callout);
        const game::PingRequestMsg request{callout};
        const auto bytes = encode(request);
        REQUIRE(bytes == std::vector<std::uint8_t>{39, static_cast<std::uint8_t>(callout)});
        const auto decoded = decode(bytes, type, game::read_ping_request);
        REQUIRE(decoded);
        CHECK(decoded->callout == callout);
        check_framing(request, type, game::read_ping_request);
    }
    CHECK_FALSE(decode(encode(game::PingRequestMsg{static_cast<Callout>(5)}), type,
                       game::read_ping_request));
}

TEST_CASE("team pings keep the sender's callout separate from the resolved target",
          "[protocol][ping]") {
    using Callout = game::Callout;
    using Kind = game::PingKind;
    constexpr auto type = game::MessageType::Ping;
    const std::array<game::PingMsg, 5> pings{{
        {0, Callout::Auto, Kind::Enemy, {-2.5f, 0.0f, 9.0f}},
        {1, Callout::Enemy, Kind::Location, {1.0f, 2.0f, 3.0f}},
        {2, Callout::Defend, Kind::Objective, {2.0f, 5.0f, -3.0f}},
        {3, Callout::Help, Kind::Pickup, {9.0f, 7.0f, -1.0f}},
        {game::kMaxPlayers - 1, Callout::OnMyWay, Kind::Location, {0.0f, 0.0f, 0.0f}},
    }};
    for (const auto& ping : pings) {
        CAPTURE(ping.callout, ping.kind);
        const auto bytes = encode(ping);
        REQUIRE(bytes.size() == 16);
        CHECK(bytes[0] == 40);
        CHECK(bytes[1] == ping.player);
        CHECK(bytes[2] == static_cast<std::uint8_t>(ping.callout));
        CHECK(bytes[3] == static_cast<std::uint8_t>(ping.kind));
        const auto decoded = decode(bytes, type, game::read_ping);
        REQUIRE(decoded);
        CHECK(decoded->player == ping.player);
        CHECK(decoded->callout == ping.callout);
        CHECK(decoded->kind == ping.kind);
        CHECK(decoded->position == ping.position);
        check_framing(ping, type, game::read_ping);
    }
}

TEST_CASE("team pings reject invalid senders, enums and non-finite positions", "[protocol][ping]") {
    game::PingMsg ping;
    SECTION("player past the last slot") {
        ping.player = game::kMaxPlayers;
    }
    SECTION("anonymous sender") {
        ping.player = game::kNoPlayer;
    }
    SECTION("unknown callout") {
        ping.callout = static_cast<game::Callout>(5);
    }
    SECTION("unknown target kind") {
        ping.kind = static_cast<game::PingKind>(4);
    }
    SECTION("NaN") {
        ping.position.x = std::numeric_limits<float>::quiet_NaN();
    }
    SECTION("infinity") {
        ping.position.y = std::numeric_limits<float>::infinity();
    }
    SECTION("negative infinity") {
        ping.position.z = -std::numeric_limits<float>::infinity();
    }
    CHECK_FALSE(decode(encode(ping), game::MessageType::Ping, game::read_ping));
}

// --- text chat (M50) --------------------------------------------------------

TEST_CASE("chat messages round-trip", "[protocol][chat]") {
    eng::ByteWriter w;
    write(w, game::ChatMessageMsg{3, "nice shot"});
    eng::ByteReader r{w.data()};
    REQUIRE(game::read_message_type(r) == game::MessageType::ChatMessage);
    const auto message = game::read_chat_message(r);
    REQUIRE(message);
    CHECK(message->sender == 3);
    CHECK(message->text == "nice shot");
}

TEST_CASE("server announcements reserve the no-player id", "[protocol][chat]") {
    const auto message = decode(encode(game::ChatMessageMsg{game::kNoPlayer, "Vote passed"}),
                                game::MessageType::ChatMessage, game::read_chat_message);
    REQUIRE(message);
    CHECK(message->sender == game::kNoPlayer);
    CHECK(message->text == "Vote passed");
    CHECK_FALSE(decode(encode(game::ChatMessageMsg{game::kNoPlayer, ""}),
                       game::MessageType::ChatMessage, game::read_chat_message));
}

TEST_CASE("a chat message claiming an impossible sender is rejected", "[protocol][chat]") {
    eng::ByteWriter w;
    w.u8(static_cast<std::uint8_t>(game::MessageType::ChatMessage));
    w.u8(200);  // no such player
    w.str("hello");
    eng::ByteReader r{w.data()};
    REQUIRE(game::read_message_type(r) == game::MessageType::ChatMessage);
    CHECK_FALSE(game::read_chat_message(r).has_value());
}

TEST_CASE("sanitize_chat strips control characters", "[protocol][chat]") {
    // A newline would let one message forge a second chat line -- and a
    // second line in the server's log, which is where this gets dangerous.
    CHECK(game::sanitize_chat("hello\nadmin: banned") == "helloadmin: banned");
    CHECK(game::sanitize_chat("a\rb") == "ab");
    CHECK(game::sanitize_chat("a\tb") == "ab");
    CHECK(game::sanitize_chat("\x1b[31mred") == "[31mred");  // ESC removed, text kept
    CHECK(game::sanitize_chat(std::string("nul\0here", 8)) == "nulhere");
}

TEST_CASE("sanitize_chat trims and rejects the empty", "[protocol][chat]") {
    CHECK(game::sanitize_chat("  spaced  ") == "spaced");
    CHECK(game::sanitize_chat("").empty());
    CHECK(game::sanitize_chat("      ").empty());
    CHECK(game::sanitize_chat("\n\n\n").empty());
}

TEST_CASE("sanitize_chat caps length without splitting a character", "[protocol][chat]") {
    const std::string plain(300, 'x');
    CHECK(game::sanitize_chat(plain).size() == game::kMaxChatLength);

    // 'é' is two bytes. Filling to exactly one byte past the cap must drop
    // the whole character rather than leave half of it: a lone continuation
    // byte is invalid UTF-8, and the renderer would be handed it purely
    // because of where the cap happened to fall.
    std::string accented;
    while (accented.size() < game::kMaxChatLength + 4) {
        accented += "\xC3\xA9";
    }
    const std::string clean = game::sanitize_chat(accented);
    CHECK(clean.size() <= game::kMaxChatLength);
    CHECK(clean.size() % 2 == 0);  // only whole two-byte characters survived
    // ...and nothing left dangling at either end.
    CHECK((static_cast<unsigned char>(clean.back()) & 0xC0) == 0x80);
}

TEST_CASE("chat keeps text a player would legitimately type", "[protocol][chat]") {
    CHECK(game::sanitize_chat("gg wp :)") == "gg wp :)");
    CHECK(game::sanitize_chat("caf\xC3\xA9") == "caf\xC3\xA9");
    CHECK(game::sanitize_chat("<b>not html</b>") == "<b>not html</b>");
}

// --- Zombies (M126) ---------------------------------------------------------

game::ZombieView zombie_row(std::uint16_t serial, std::int16_t x, std::int16_t z,
                            game::ZombieState state = game::ZombieState::Chasing) {
    game::ZombieView zombie;
    zombie.serial = serial;
    zombie.state = state;
    zombie.position = {x, 0, z};
    zombie.yaw = static_cast<std::uint8_t>(serial & 0xffu);
    return zombie;
}

game::Snapshot zombies_snapshot() {
    game::Snapshot frame;
    frame.server_tick = 60;
    frame.objectives.mode = game::MatchMode::Zombies;
    frame.players.resize(2);
    frame.players[0].player_id = 0;
    frame.players[1].player_id = 5;
    frame.survival = {3, 20, 0, 1u << 5};
    frame.survival.bleed_ticks[5] = 600;
    frame.zombies = {zombie_row(4, 640, -640), zombie_row(9, -32000, 32000),
                     zombie_row(260, 0, 64, game::ZombieState::WindUp)};
    frame.zombies[1].flash = true;
    return frame;
}

TEST_CASE("Zombies is a co-op mode with its own name", "[protocol][zombies]") {
    CHECK(game::match_mode_from_name("zombies") == game::MatchMode::Zombies);
    CHECK(game::match_mode_name(game::MatchMode::Zombies) == "zombies");
    CHECK(game::coop_mode(game::MatchMode::Zombies));
    CHECK(game::coop_mode(game::MatchMode::Survival));
    CHECK_FALSE(game::coop_mode(game::MatchMode::Tdm));
    CHECK_FALSE(game::round_mode(game::MatchMode::Zombies));
    CHECK_FALSE(game::free_for_all(game::MatchMode::Zombies));
    CHECK_FALSE(game::series_mode(game::MatchMode::Zombies));
}

TEST_CASE("the zombie section round-trips in full and as per-serial deltas",
          "[protocol][zombies][snapshot]") {
    const auto base = zombies_snapshot();
    check_framing(base, game::MessageType::Snapshot, game::read_snapshot);
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->zombies == base.zombies);
    CHECK(full->survival == base.survival);
    // Full rows: a head byte, the serial, three coordinates and the heading.
    CHECK(snapshot_bytes(base, 0).size() == snapshot_bytes(
                                                [&] {
                                                    auto empty = base;
                                                    empty.zombies.clear();
                                                    return empty;
                                                }(),
                                                0)
                                                    .size() +
                                                3 * 10);

    auto next = base;
    next.server_tick += 3;
    const auto delta = [&] { return snapshot_bytes(next, 0, &base); };
    CHECK(delta().size() == 20);  // nothing moved: no zombie section at all
    SECTION("a short step moves every row by bytes") {
        next.zombies[0].position[0] += 50;
        next.zombies[2].position[2] -= 127;
        next.zombies[1].flash = false;
        CHECK(delta().size() == 20 + 1 + 3 * 7);
    }
    SECTION("a long step falls back to a full row") {
        next.zombies[0].position[1] += 128;
        CHECK(delta().size() == 20 + 1 + 10 + 2 * 7);
    }
    SECTION("rows come and go by serial") {
        next.zombies.erase(next.zombies.begin());
        next.zombies.insert(next.zombies.begin() + 1, zombie_row(50, 1, 2));
        next.zombies.back().state = game::ZombieState::Dying;
        CHECK(delta().size() == 20 + 1 + 7 + 10 + 7);
    }
    SECTION("the horde can leave the snapshot entirely") {
        next.zombies.clear();
        CHECK(delta().size() == 20 + 1);
    }
    const auto got = receive_snapshot(delta(), 0, {&*full, 1});
    REQUIRE(got);
    CHECK(got->zombies == next.zombies);
    CHECK(got->survival == next.survival);
}

TEST_CASE("Co-op holds follow the recipient and clear on a replacement wave section",
          "[protocol][zombies][survival][snapshot]") {
    auto base = zombies_snapshot();
    base.players[0].flags = game::kFlagAlive;
    base.survival.repair_window = 0;
    base.survival.repair_ticks = game::kRepairTicks - 1;
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->survival == base.survival);
    CHECK_FALSE(receive_snapshot(snapshot_bytes(base, game::kNoPlayer), game::kNoPlayer));

    auto next = base;
    next.server_tick += 3;
    const auto delta = [&] {
        return receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&*full, 1});
    };
    REQUIRE(delta());
    CHECK(delta()->survival == base.survival);
    SECTION("change windows without sending the whole economy") {
        next.survival.repair_window = 15;
        next.survival.repair_ticks = 1;
        CHECK(snapshot_bytes(next, 0, &base).size() == 20 + 15 + 4);
    }
    SECTION("an interrupted hold clears both fields") {
        next.survival.repair_window = game::kNoRepairWindow;
        next.survival.repair_ticks = 0;
    }
    SECTION("the actor can switch to a revive") {
        next.survival.repair_window = game::kNoRepairWindow;
        next.survival.repair_ticks = 0;
        next.survival.reviving = 5;
        next.survival.revive_ticks[5] = 1;
    }
    const auto got = delta();
    REQUIRE(got);
    CHECK(got->survival == next.survival);
}

TEST_CASE("Co-op holds reject impossible actors, targets and progress in full and delta frames",
          "[protocol][zombies][survival][snapshot]") {
    auto base = zombies_snapshot();
    base.players[0].flags = game::kFlagAlive;
    base.survival.repair_window = 0;
    base.survival.repair_ticks = 1;
    auto next = base;
    next.server_tick += 3;
    auto& view = next.survival;
    SECTION("unknown window") {
        view.repair_window = 16;
    }
    SECTION("window with no hold") {
        view.repair_ticks = 0;
    }
    SECTION("hold with no window") {
        view.repair_window = game::kNoRepairWindow;
    }
    SECTION("completed hold") {
        view.repair_ticks = game::kRepairTicks;
    }
    SECTION("a teammate finished the inherited window") {
        next.economy.boards[0] = game::kWindowBoards;
    }
    SECTION("the actor died with inherited progress") {
        next.players[0].flags = 0;
    }
    SECTION("one Use cannot advance both actions") {
        view.reviving = 5;
        view.revive_ticks[5] = 1;
    }
    SECTION("missing revive progress") {
        view.repair_window = game::kNoRepairWindow;
        view.repair_ticks = 0;
        view.reviving = 5;
    }
    SECTION("invalid casualty slot") {
        view.reviving = game::kMaxPlayers;
    }
    CHECK_FALSE(receive_snapshot(snapshot_bytes(next, 0), 0));
    CHECK_FALSE(receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&base, 1}));
}

TEST_CASE("Zombie points, barriers and boards replace one independent snapshot section",
          "[protocol][zombies][snapshot]") {
    auto base = zombies_snapshot();
    base.economy.points[0] = game::kMaxZombiePoints;
    base.economy.opened = 0x8001;
    base.economy.boards.back() = game::kWindowBoards;
    base.zombies[0].state = game::ZombieState::Climb;
    base.zombies[1].state = game::ZombieState::Tear;
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->economy == base.economy);
    CHECK(full->zombies == base.zombies);
    auto next = base;
    next.server_tick += 3;
    const auto read = [&] {
        return receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&*full, 1});
    };
    REQUIRE(read());
    CHECK(read()->economy == base.economy);
    next.economy = {};
    next.economy.points[5] = 70000;
    const auto delta = snapshot_bytes(next, 0, &base);
    REQUIRE(delta.size() == 20 + 93);
    const auto changed = read();
    REQUIRE(changed);
    CHECK(changed->economy == next.economy);
    CHECK(changed->zombies == base.zombies);
    auto wrong_mode = *full;
    wrong_mode.objectives.mode = game::MatchMode::Survival;
    CHECK_FALSE(receive_snapshot(delta, 0, {&wrong_mode, 1}));
    SECTION("invalid board count") {
        next.economy.boards.front() = game::kWindowBoards + 1;
    }
    SECTION("points over the cap") {
        next.economy.points.back() = game::kMaxZombiePoints + 1;
    }
    CHECK_FALSE(read());
    CHECK_FALSE(receive_snapshot(snapshot_bytes(next, 0), 0));
}

TEST_CASE("trap timers and pickup outcomes replace the whole inherited state",
          "[protocol][zombies][escape]") {
    auto base = zombies_snapshot();
    base.survival.wave = game::kZombieExfilRound;
    base.economy.power = true;
    base.economy.traps.front() = {game::kZombieTrapActiveTicks, 0, 5};
    base.economy.traps.back() = {0, game::kZombieTrapCooldownTicks, game::kNoPlayer};
    base.economy.exfil_ticks = game::kZombieExfilTicks;
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->economy == base.economy);
    auto next = base;
    next.server_tick += 3;
    const auto read = [&] {
        return receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&*full, 1});
    };
    auto& economy = next.economy;
    auto& trap = economy.traps.front();
    SECTION("landing clears traps and carries independent winners") {
        economy = {};
        economy.exfil_complete = true;
        economy.escaped_mask = 1u << 5;
        REQUIRE(read());
        CHECK(read()->economy == economy);
        return;
    }
    SECTION("early call inherited from the baseline") {
        next.survival.wave = 3;
    }
    SECTION("unpowered trap") {
        economy.power = false;
    }
    SECTION("both phases") {
        trap.cooldown_ticks = 1;
    }
    SECTION("long trap") {
        ++trap.active_ticks;
    }
    SECTION("long cooldown") {
        ++economy.traps.back().cooldown_ticks;
    }
    SECTION("buyer outside roster") {
        trap.buyer = game::kMaxPlayers;
    }
    SECTION("cooldown with a buyer") {
        economy.traps.back().buyer = 5;
    }
    SECTION("long countdown") {
        ++economy.exfil_ticks;
    }
    SECTION("countdown with a landing") {
        economy.exfil_complete = true;
    }
    SECTION("premature escape") {
        economy.escaped_mask = 1;
    }
    SECTION("more escaped than seats") {
        economy.exfil_ticks = 0;
        economy.exfil_complete = true;
        economy.escaped_mask = 0xffff;
    }
    CHECK_FALSE(read());
    CHECK_FALSE(receive_snapshot(snapshot_bytes(next, 0), 0));
}

TEST_CASE("the reliable landing identifies individual survivors and an empty pad",
          "[protocol][zombies][escape]") {
    game::MatchSummaryMsg summary;
    summary.winner = 0;
    summary.rows = {{0, "west", game::Team::A}, {5, "east", game::Team::A}};
    summary.exfil_complete = true;
    summary.escaped_mask = 1u << 5;
    constexpr auto type = game::MessageType::MatchSummary;
    const auto read = [&] { return decode(encode(summary), type, game::read_match_summary); };
    check_framing(summary, type, game::read_match_summary);
    REQUIRE(read());
    CHECK(read()->escaped_mask == summary.escaped_mask);
    CHECK(read()->exfil_complete);
    summary.exfil_complete = false;
    CHECK_FALSE(read());
    summary.exfil_complete = true;
    summary.escaped_mask = 1u << 4;
    CHECK_FALSE(read());
    summary.escaped_mask = 0;
    CHECK_FALSE(read());
    summary.winner = 1;
    REQUIRE(read());
    CHECK(read()->exfil_complete);
    summary.escaped_mask = 1;
    CHECK_FALSE(read());
}

TEST_CASE("escapes have their own earliest-first leaderboard", "[protocol][zombies][escape]") {
    game::LeaderboardMsg board;
    board.escapes = {{"west", 0, 0, 1, 0, game::RankTier::Unranked, 15},
                     {"east", 0, 0, 1, 0, game::RankTier::Unranked, 18}};
    constexpr auto type = game::MessageType::Leaderboard;
    const auto read = [&] { return decode(encode(board), type, game::read_leaderboard); };
    check_framing(board, type, game::read_leaderboard);
    const auto parsed = read();
    REQUIRE(parsed);
    REQUIRE(parsed->escapes.size() == 2);
    CHECK(parsed->escapes.front().best_round == 15);
    CHECK(parsed->entries.empty());
    board.escapes.front().best_round = 14;
    CHECK_FALSE(read());
    board.escapes.front().best_round = 19;
    CHECK_FALSE(read());
    board.escapes.back().best_round = game::kMaxZombieRound + 1;
    CHECK_FALSE(read());
}

TEST_CASE("Powered machines and the crate round-trip and validate inherited upgrades",
          "[protocol][zombies][snapshot]") {
    auto base = zombies_snapshot();
    base.economy.power = true;
    base.economy.perks[0] = 0x0f;
    base.economy.upgrades[0] = 1u << game::kRifleSlot;
    base.economy.perks[5] = 0x10;
    base.economy.crate = 15;
    base.economy.crate_uses = 3;
    base.players.front().health = 150;
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->economy == base.economy);
    auto next = base;
    next.server_tick += 3;
    const auto read = [&] {
        return receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&*full, 1});
    };
    SECTION("a new run clears perks and upgrades") {
        next.economy = {};
        next.players.front().health = 100;
        REQUIRE(read());
        CHECK(read()->economy == next.economy);
        return;
    }
    SECTION("does not inherit high health without Hull") {
        next.economy.perks[0] = 0x0e;
    }
    SECTION("overhealed") {
        next.players.front().health = 151;
    }
    SECTION("unpowered") {
        next.economy.power = false;
    }
    SECTION("no such pad") {
        next.economy.crate = 16;
    }
    SECTION("crate should have moved") {
        next.economy.crate_uses = 4;
    }
    SECTION("all five perks") {
        next.economy.perks[0] = 0x1f;
    }
    SECTION("reserved perk") {
        next.economy.perks[5] = 0x40;
    }
    SECTION("another player's melee weapon") {
        next.economy.upgrades[5] = 1u << game::kKnifeSlot;
    }
    SECTION("inherited upgrade without ownership") {
        next.owned = game::class_weapons({game::kSmgSlot, game::kPistolSlot});
    }
    CHECK_FALSE(read());
    CHECK_FALSE(receive_snapshot(snapshot_bytes(next, 0), 0));
}

TEST_CASE("Boss telegraphs and acid replace their own bounded section",
          "[protocol][snapshot][zombies]") {
    auto base = zombies_snapshot();
    base.zombies[0].kind = game::ZombieKind::Runner;
    base.zombies[1].kind = game::ZombieKind::Spitter;
    base.zombies[2].kind = game::ZombieKind::Boss;
    base.boss = {260, 1000, game::BossAction::Charge, 60};
    base.acid = {{{1.5f, 0.0f, -2.25f}, game::kAcidTicks, true}, {{-2, 4, 0}, 120, false}};
    check_framing(base, game::MessageType::Snapshot, game::read_snapshot);
    const auto full = receive_snapshot(snapshot_bytes(base, 0), 0);
    REQUIRE(full);
    CHECK(full->boss == base.boss);
    CHECK(full->acid == base.acid);
    CHECK(full->zombies == base.zombies);
    auto next = base;
    next.server_tick += 3;
    const auto read = [&] {
        return receive_snapshot(snapshot_bytes(next, 0, &base), 0, {&*full, 1});
    };
    REQUIRE(read());
    CHECK(read()->acid == base.acid);
    SECTION("only hazard timers changed") {
        next.boss.ticks -= 3;
        next.acid[0].ticks -= 3;
        const auto delta = snapshot_bytes(next, 0, &base);
        CHECK(delta.size() == 20 + 1 + 6 + 2 * 8);
        const auto got = read();
        REQUIRE(got);
        CHECK(got->boss == next.boss);
        CHECK(got->acid == next.acid);
        auto other = *full;
        other.objectives.mode = game::MatchMode::Survival;
        CHECK_FALSE(receive_snapshot(delta, 0, {&other, 1}));
        return;
    }
    SECTION("a charge and then a dead boss") {
        next.zombies[2].state = game::ZombieState::Charging;
        next.boss.ticks = 45;
        next.zombies[0].kind = game::ZombieKind::Bloater;
        next.zombies[1].kind = game::ZombieKind::Brute;
        REQUIRE(read());
        CHECK(read()->zombies == next.zombies);
        next.zombies[2].state = game::ZombieState::Dying;
        next.boss = {};
        next.acid.clear();
        REQUIRE(read());
        CHECK(read()->boss.serial == 0);
        CHECK(read()->acid.empty());
        return;
    }
    SECTION("warning too long") {
        ++next.boss.ticks;
    }
    SECTION("wrong action for the pose") {
        next.boss.action = game::BossAction::Open;
    }
    SECTION("missing boss row") {
        next.zombies.pop_back();
    }
    SECTION("second live boss") {
        next.zombies[0].kind = game::ZombieKind::Boss;
    }
    SECTION("wrong serial") {
        ++next.boss.serial;
    }
    SECTION("missing health") {
        next.boss.health = 0;
    }
    SECTION("overfull health") {
        next.boss.health = 1001;
    }
    SECTION("unknown warning") {
        next.boss.action = static_cast<game::BossAction>(4);
    }
    SECTION("warning with no duration") {
        next.boss.ticks = 0;
    }
    SECTION("timer without a warning") {
        next.boss.action = game::BossAction::None;
    }
    SECTION("expired acid") {
        next.acid[0].ticks = 0;
    }
    SECTION("patch lives too long") {
        ++next.acid[0].ticks;
    }
    SECTION("projectile lives too long") {
        ++next.acid[1].ticks;
    }
    SECTION("too many projectiles") {
        next.acid.clear();
        auto bytes = snapshot_bytes(next, 0, &base);
        REQUIRE(bytes.at(20) == 0x80);
        bytes[20] = 0x91;
        CHECK_FALSE(receive_snapshot(bytes, 0, {&*full, 1}));
        return;
    }
    CHECK_FALSE(read());
    CHECK_FALSE(receive_snapshot(snapshot_bytes(next, 0), 0));
}

TEST_CASE("malformed zombie sections are rejected", "[protocol][zombies][snapshot]") {
    auto frame = zombies_snapshot();
    const auto read = [&] { return receive_snapshot(snapshot_bytes(frame, 0), 0); };
    REQUIRE(read());
    // The section closes the frame, so its rows are found from the end.
    auto bytes = snapshot_bytes(frame, 0);
    const auto last = bytes.size() - 10;
    const auto count = bytes.size() - 3 * 10 - 1;
    REQUIRE(bytes[count] == 3);
    const auto tampered = [&](std::size_t at, std::uint8_t value) {
        auto copy = bytes;
        copy[at] = value;
        return receive_snapshot(copy, 0);
    };
    CHECK_FALSE(tampered(last, 7));        // walker cannot charge
    CHECK_FALSE(tampered(last, 6u << 3));  // no such kind
    CHECK_FALSE(tampered(last, 1u << 7));  // a delta row with no baseline row
    CHECK_FALSE(tampered(last + 2, 0));    // serial 260 becomes 4, out of order
    CHECK_FALSE(tampered(count, static_cast<std::uint8_t>(game::kMaxZombieViews + 1)));
    CHECK(tampered(last, 1u << 6));  // a hit flash is fine

    SECTION("serial zero is reserved") {
        frame.zombies.front().serial = 0;
        CHECK_FALSE(read());
    }
    SECTION("serials out of order") {
        std::swap(frame.zombies[0], frame.zombies[1]);
        CHECK_FALSE(read());
    }
    SECTION("a delta row that would overflow its coordinate") {
        frame.zombies[1].position[0] = 32700;
        const auto base = receive_snapshot(snapshot_bytes(frame, 0), 0);
        REQUIRE(base);
        auto next = frame;
        next.server_tick += 3;
        next.zombies[1].position[0] = 32767;
        auto moved = snapshot_bytes(next, 0, &frame);
        REQUIRE(receive_snapshot(moved, 0, {&*base, 1}));
        // Row 2 of 3 is a delta row: head, serial, dx, dy, dz, yaw.
        const auto dx = moved.size() - 7 - 4;
        REQUIRE(moved[dx] == 67);
        moved[dx] = 128;  // -128 is outside the short-step range.
        CHECK_FALSE(receive_snapshot(moved, 0, {&*base, 1}));
        moved[dx] = 127;
        CHECK_FALSE(receive_snapshot(moved, 0, {&*base, 1}));
    }
    SECTION("a zombie section outside Zombies") {
        const auto base = receive_snapshot(snapshot_bytes(frame, 0), 0);
        REQUIRE(base);
        auto next = frame;
        next.server_tick += 3;
        next.zombies[0].position[0] += 1;
        const auto moved = snapshot_bytes(next, 0, &frame);
        auto survival = *base;
        survival.objectives.mode = game::MatchMode::Survival;
        survival.zombies.clear();
        CHECK_FALSE(receive_snapshot(moved, 0, {&survival, 1}));
        // And a full frame of another mode never carries zombies.
        frame.objectives.mode = game::MatchMode::Tdm;
        frame.survival = {};
        const auto tdm = read();
        REQUIRE(tdm);
        CHECK(tdm->zombies.empty());
    }
}

TEST_CASE("Zombies snapshots bound the round, the horde and the casualties",
          "[protocol][zombies][snapshot]") {
    auto frame = zombies_snapshot();
    auto& view = frame.survival;
    const auto read = [&] { return receive_snapshot(snapshot_bytes(frame, 0), 0); };
    REQUIRE(read());
    SECTION("the last round") {
        view.wave = game::kMaxZombieRound;
        view.remaining = game::zombie_round_total(view.wave, game::kMaxZombiePlayers);
        REQUIRE(read());
        ++view.wave;
        game::MatchStateMsg state;
        state.mode = game::MatchMode::Zombies;
        state.score_a = game::kMaxZombieRound;
        REQUIRE(decode(encode(state), game::MessageType::MatchState, game::read_match_state));
        state.score_a = view.wave;
        CHECK_FALSE(decode(encode(state), game::MessageType::MatchState, game::read_match_state));
    }
    SECTION("more zombies than the round can hold") {
        view.remaining = static_cast<std::uint16_t>(
            std::max<std::uint32_t>(game::zombie_round_total(view.wave, game::kMaxZombiePlayers),
                                    game::kMaxZombieCrowd) +
            1u);
    }
    SECTION("a measurement crowd outnumbers an early round, up to its cap") {
        view.wave = 1;
        REQUIRE(game::zombie_round_total(1, game::kMaxZombiePlayers) < game::kMaxZombieCrowd);
        view.remaining = game::kMaxZombieCrowd;
        REQUIRE(read());
        ++view.remaining;
    }
    SECTION("break") {
        view.break_ticks = game::kZombieBreakTicks + 1u;
    }
    SECTION("a boss") {
        view.boss_mask = 1;
    }
    SECTION("too many players in the co-op team") {
        frame.players.resize(game::kMaxZombiePlayers + 1);
        for (std::uint8_t id = 0; id <= game::kMaxZombiePlayers; ++id)
            frame.players[id].player_id = id;
    }
    SECTION("a player on the horde's side") {
        frame.players[1].flags = game::kFlagTeamB;
    }
    CHECK_FALSE(read());
}

TEST_CASE("a zombie death cannot credit a player slot", "[protocol][zombies]") {
    game::PlayerDiedMsg death{1, game::kNoPlayer, game::KillSource::Zombie};
    check_framing(death, game::MessageType::PlayerDied, game::read_player_died);
    death.killer = 0;
    CHECK_FALSE(decode(encode(death), game::MessageType::PlayerDied, game::read_player_died));
}

TEST_CASE("leaderboards and profile progress carry the best Zombies round",
          "[protocol][zombies][profile]") {
    game::ProfileProgressMsg progress{3,
                                      900,
                                      false,
                                      0,
                                      game::RankTier::Unranked,
                                      0,
                                      {3, 1, 2},
                                      game::kAllCosmetics,
                                      game::kMaxZombieRound};
    check_framing(progress, game::MessageType::ProfileProgress, game::read_profile_progress);
    const auto got =
        decode(encode(progress), game::MessageType::ProfileProgress, game::read_profile_progress);
    REQUIRE(got);
    CHECK(got->best_round == game::kMaxZombieRound);
    CHECK(got->equipped == progress.equipped);
    CHECK(got->owned == progress.owned);
    ++progress.best_round;
    CHECK_FALSE(
        decode(encode(progress), game::MessageType::ProfileProgress, game::read_profile_progress));

    game::LeaderboardMsg board;
    board.entries.push_back({"horde", 40, 3, 2, 0, game::RankTier::Unranked, 27});
    const auto rows = decode(encode(board), game::MessageType::Leaderboard, game::read_leaderboard);
    REQUIRE(rows);
    CHECK(rows->entries.front().best_round == 27);
}

}  // namespace
