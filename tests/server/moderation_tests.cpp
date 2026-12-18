#include "game/server/moderation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string>

#include "engine/core/sha1.h"
#include "game/shared/protocol.h"
#include "tests/server/temp_dir.h"

TEST_CASE("console commands target peers and validate optional arguments", "[moderation]") {
    using game::AdminAction;
    using game::parse_admin;
    const auto status = parse_admin("  status\t\r");
    REQUIRE(status);
    CHECK(status->action == AdminAction::Status);
    const auto suspects = parse_admin("  suspects\t\r");
    REQUIRE(suspects);
    CHECK(suspects->action == AdminAction::Suspects);
    const auto kick = parse_admin("kick\t4294967295");
    REQUIRE(kick);
    CHECK(kick->action == AdminAction::Kick);
    CHECK(kick->id == std::numeric_limits<std::uint32_t>::max());
    const auto mute = parse_admin("mute 23");
    REQUIRE(mute);
    CHECK(mute->action == AdminAction::Mute);
    CHECK(mute->id == 23);
    const auto ban = parse_admin("ban 7 15");
    REQUIRE(ban);
    CHECK(ban->action == AdminAction::Ban);
    CHECK(ban->id == 7);
    CHECK(ban->seconds == 900);
    const auto permanent = parse_admin("ban 7");
    REQUIRE(permanent);
    CHECK(permanent->seconds == 0);
    const auto unban = parse_admin("unban 2001:0DB8::1");
    REQUIRE(unban);
    CHECK(unban->action == AdminAction::Unban);
    CHECK(unban->text == "2001:db8::1");
}

TEST_CASE("console announcements preserve spaces and maps use command-line modes", "[moderation]") {
    const auto say = game::parse_admin("say  back in  two minutes  ");
    REQUIRE(say);
    CHECK(say->action == game::AdminAction::Say);
    CHECK(say->text == "back in  two minutes");
    const auto map = game::parse_admin("map maps/arena01.glb ctf");
    REQUIRE(map);
    CHECK(map->action == game::AdminAction::Map);
    CHECK(map->text == "maps/arena01.glb");
    CHECK(map->mode == game::MatchMode::Ctf);
    const auto unchanged = game::parse_admin("map arena01");
    REQUIRE(unchanged);
    CHECK_FALSE(unchanged->mode);
    const auto bots = game::parse_admin("bots 0");
    REQUIRE(bots);
    CHECK(bots->action == game::AdminAction::Bots);
    CHECK(bots->bots == 0);
    CHECK(game::parse_admin("bots " + std::to_string(game::kMaxPlayers)));
}

TEST_CASE("console rejects missing, extra, malformed and out-of-range arguments", "[moderation]") {
    for (const auto* line : {"",
                             "  ",
                             "unknown",
                             "status 1",
                             "suspects 1",
                             "kick",
                             "kick -1",
                             "kick 1x",
                             "kick 1 2",
                             "kick 4294967296",
                             "mute",
                             "mute 2.5",
                             "ban",
                             "ban 1 0",
                             "ban 1 -4",
                             "ban 1 4294967296",
                             "ban 1 30 min",
                             "unban",
                             "unban host",
                             "unban 1.2.3.256",
                             "unban 1.2.3.4:5",
                             "unban ::1 more",
                             "map",
                             "map arena unknown",
                             "map arena ffa 1",
                             "bots",
                             "bots -0",
                             "bots -1",
                             "bots 1.5",
                             "bots 0 yes",
                             "say",
                             "say    ",
                             "say hi\nkick 1",
                             "say hi\rkick 1",
                             "say \x1B[2J"}) {
        CAPTURE(line);
        CHECK_FALSE(game::parse_admin(line));
    }
    CHECK_FALSE(game::parse_admin("bots " + std::to_string(game::kMaxPlayers + 1)));
    CHECK_FALSE(game::parse_admin("say " + std::string(game::kMaxChatLength + 1, 'x')));
    CHECK_FALSE(game::parse_admin("map " + std::string(65, 'x')));
    CHECK_FALSE(game::parse_admin("status" + std::string(1000, ' ')));
}

TEST_CASE("address bans and unbans survive restart and expire at the deadline", "[moderation]") {
    test::TempDir dir;
    const auto path = dir.file("bans.txt");
    {
        game::BanStore bans(path);
        CHECK_FALSE(bans.banned("192.0.2.1", 100));
        REQUIRE(bans.ban("192.0.2.1", 600, 100));
        REQUIRE(bans.ban("2001:db8::1", 0, 100));
    }
    {
        game::BanStore bans(path);
        CHECK_FALSE(bans.banned("192.0.2.2", 699));
        CHECK(bans.banned("::ffff:192.0.2.1", 699));
        CHECK_FALSE(bans.banned("192.0.2.1", 700));
        CHECK(bans.banned("2001:db8::1", 700));
        REQUIRE(bans.unban("2001:0DB8::1"));
        CHECK_FALSE(bans.unban("2001:db8::1"));
    }
    const game::BanStore reloaded(path);
    CHECK_FALSE(reloaded.banned("2001:db8::1", 701));
    CHECK_FALSE(reloaded.banned("192.0.2.1", 701));
}

TEST_CASE("a second ban may extend an existing ban but cannot shorten it", "[moderation]") {
    game::BanStore bans;
    REQUIRE(bans.ban("192.0.2.1", 1200, 0));
    REQUIRE(bans.ban("192.0.2.1", 600, 1));
    CHECK(bans.banned("192.0.2.1", 1199));
    REQUIRE(bans.ban("192.0.2.1", 600, 1100));
    CHECK(bans.banned("192.0.2.1", 1699));
    CHECK_FALSE(bans.banned("192.0.2.1", 1700));
    REQUIRE(bans.ban("192.0.2.1", 0, 1701));
    REQUIRE(bans.ban("192.0.2.1", 600, 1702));
    CHECK(bans.banned("192.0.2.1", 5000));
    CHECK_FALSE(bans.ban("", 600, 1));
    CHECK_FALSE(bans.ban("192.0.2.1\n192.0.2.2", 600, 1));
    CHECK_FALSE(bans.ban("192.0.2.2", -1, 10));
    CHECK_FALSE(bans.ban("192.0.2.2", std::numeric_limits<std::int64_t>::max(), 1));
    CHECK_FALSE(bans.banned("192.0.2.2", 10));
}

TEST_CASE("A shared address ban retains its profile hashes and expires them together",
          "[moderation][profile]") {
    test::TempDir dir;
    const auto path = dir.file("bans.txt");
    const std::string secret(32, 'a');
    const auto first = eng::sha1_hex(secret);
    const auto second = eng::sha1_hex(std::string(32, 'b'));
    {
        game::BanStore bans(path);
        CHECK_FALSE(bans.ban("192.0.2.1", 600, 100, secret));
        CHECK_FALSE(bans.ban("192.0.2.1", 600, 100, std::string(40, 'g')));
        CHECK_FALSE(bans.banned("192.0.2.1", 100));
        REQUIRE(bans.ban("192.0.2.1", 600, 100, first));
        REQUIRE(bans.ban("::ffff:192.0.2.1", 300, 101, second));
    }
    game::BanStore bans(path);
    CHECK_FALSE(bans.banned("192.0.2.2", 699));
    for (const auto& profile : {first, second}) {
        CHECK(bans.banned("192.0.2.2", 699, profile));
        CHECK_FALSE(bans.banned("192.0.2.2", 700, profile));
    }
    // Reassigning an expired address must not revive the old players' bans.
    REQUIRE(bans.ban("192.0.2.1", 0, 700));
    CHECK_FALSE(bans.banned("192.0.2.2", 700, first));
    CHECK_FALSE(bans.banned("192.0.2.2", 700, second));
}

TEST_CASE("bad ban rows do not disable valid bans or get overwritten", "[moderation]") {
    test::TempDir dir;
    const auto path = dir.file("bans.txt");
    std::ofstream(path) << "invalid\n192.0.2.1 999\n192.0.2.2 -1\n";
    game::BanStore bans(path);
    CHECK(bans.banned("192.0.2.1", 100));
    CHECK_FALSE(bans.banned("192.0.2.2", 100));
    CHECK(bans.ban("192.0.2.3", 600, 100));
    CHECK(bans.banned("192.0.2.3", 100));
    std::ifstream file(path);
    std::string line;
    REQUIRE(std::getline(file, line));
    CHECK(line == "invalid");
}

TEST_CASE("moderation folds ordinary substitutions and masks only whole words", "[moderation]") {
    test::TempDir dir;
    const auto path = dir.file("words.txt");
    std::ofstream(path, std::ios::binary) << "# notes\r\n\r\n  Sailor  \r\nB33\r\n";
    const game::WordFilter words(path);
    CHECK(words.matches("$@1L0R"));
    CHECK(words.matches("bee"));
    CHECK_FALSE(words.matches("notes"));
    CHECK_FALSE(words.matches("sailors BEET honeybee bee42"));
    CHECK(words.mask("Hi, $@1L0R! bEE, beekeeper + B33") == "Hi, ******! ***, beekeeper + ***");
    CHECK(words.mask("Good game") == "Good game");
    CHECK_FALSE(game::WordFilter{}.matches("sailor"));
}
