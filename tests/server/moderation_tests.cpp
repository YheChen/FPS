#include "game/server/moderation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string>

#include <cstddef>
#include <string_view>
#include "engine/core/sha1.h"
#include "game/server/report_store.h"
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

TEST_CASE("display names catch disguised slurs even without the word list", "[moderation]") {
    test::TempDir dir;
    const game::WordFilter missing(dir.file("missing.txt"));
    for (const auto name : {"SAGGIN", "NIGGA", "xN.1g-g4x", "S A G G I N", "xxNiiGGGa", "N!GG3R",
                            "ReGgIn", "5@99|n", "n!i!g!g!a"}) {
        CAPTURE(name);
        CHECK(game::WordFilter{}.blocked_name(name));
        CHECK(missing.blocked_name(name));
        CHECK_FALSE(missing.rankable_name(name));
    }
    for (const auto name : {"Scunthorpe", "Knight", "Nigeria", "Niger", "Onigami"}) {
        CAPTURE(name);
        CHECK_FALSE(missing.blocked_name(name));
        CHECK(missing.rankable_name(name));
    }
}

TEST_CASE("custom words apply to disguised names without changing chat boundaries",
          "[moderation]") {
    test::TempDir dir;
    const auto path = dir.file("words.txt");
    std::ofstream(path) << "sailor\nbad\n";
    const game::WordFilter words(path);
    CHECK(words.blocked_name("xxS.A.I.L.O.Rxx"));
    CHECK(words.blocked_name("R0L-1@5"));
    CHECK(words.blocked_name("Bad Wolf"));
    CHECK(words.blocked_name("b.a.d"));
    CHECK_FALSE(words.blocked_name("badge"));
    CHECK_FALSE(words.rankable_name("saiiilor42"));
    CHECK(words.mask("bad badge sailor sailors") == "*** badge ****** sailors");
}

TEST_CASE("leaderboards skip guest names and invalid records", "[moderation]") {
    const game::WordFilter words;
    CHECK_FALSE(words.blocked_name("player"));
    CHECK_FALSE(words.blocked_name("smoketest"));
    CHECK_FALSE(words.rankable_name(" SmokeTest "));
    CHECK(words.rankable_name("Smoke"));
    CHECK(words.rankable_name("SmokeTester"));
    CHECK(words.rankable_name("Contest"));
    for (const auto name :
         {"", "   ", "a\nb", "12345678901234567", "player", " PLAYER ", "Player 0", "player  7",
          "player 10", "Player 15", "Spectator", " sPeCtAtOr "}) {
        CAPTURE(name);
        CHECK_FALSE(words.rankable_name(name));
    }
    CHECK_FALSE(words.rankable_name("pla\xE2\x80\x8Byer"));
    CHECK_FALSE(words.rankable_name("player\xC2\xA0"));
    CHECK_FALSE(
        words.rankable_name("Player\xC2\xA0"
                            "1"));
    for (const auto name : {"PlayerOne", "Player 16", "Player 007", "player42", "pl@yer",
                            "SpectatorX", "1234567890123456", "Caf\xc3\xa9"}) {
        CAPTURE(name);
        CHECK(words.rankable_name(name));
    }
}

TEST_CASE("the console alone edits admin roles and accepts profile-only bans",
          "[moderation][admin]") {
    using game::AdminAction;
    using game::parse_admin;
    REQUIRE(parse_admin("reports"));
    CHECK(parse_admin("reports")->action == AdminAction::Reports);
    REQUIRE(parse_admin("admin add 17"));
    CHECK(parse_admin("admin add 17")->action == AdminAction::AdminAdd);
    REQUIRE(parse_admin("admin remove 0"));
    CHECK(parse_admin("admin remove 0")->action == AdminAction::AdminRemove);
    REQUIRE(parse_admin("banprofile 7 10"));
    CHECK(parse_admin("banprofile 7 10")->seconds == 600);
    const std::string hash(40, 'a');
    REQUIRE(parse_admin("unban " + hash));
    CHECK(parse_admin("unban " + hash)->text == hash);
    for (const auto line : {"admin", "admin add", "admin remove -1", "admin add 1 2",
                            "admin kick 1", "banprofile 1 0", "reports 1"})
        CHECK_FALSE(parse_admin(line));
}

TEST_CASE("ban pages count active entries and stop at the final visible row",
          "[moderation][admin]") {
    game::BanStore bans;
    for (int i = 11; i <= 20; ++i)
        REQUIRE(bans.ban("192.0.2." + std::to_string(i), i == 13 ? 1 : 60, 100));
    const auto first = bans.list(102, 0);
    CHECK(first.page == game::RemoteAction::Bans);
    CHECK(first.index == 0);
    REQUIRE(first.items.size() == game::kAdminPageSize);
    CHECK(first.items[2].id == 4);
    CHECK(first.more);
    const auto second = bans.list(102, 1);
    REQUIRE(second.items.size() == game::kAdminPageSize);
    CHECK(second.items.front().id == 6);
    CHECK(second.more);
    const auto last = bans.list(102, 2);
    REQUIRE(last.items.size() == 1);
    CHECK(last.items.front().id == 10);
    CHECK_FALSE(last.more);
    CHECK(bans.list(102, game::kLastAdminPage).items.empty());
    REQUIRE(bans.unban_id(last.items.front().id));
    CHECK_FALSE(bans.list(102, 1).more);
    CHECK(bans.list(102, 2).items.empty());
}

TEST_CASE("an address-independent ban retains reason and an opaque admin ID",
          "[moderation][admin]") {
    test::TempDir dir;
    const auto path = dir.file("bans.txt");
    const std::string hash(40, 'a');
    std::ofstream(path) << "192.0.2.9 0\n";
    {
        game::BanStore bans(path);
        REQUIRE(bans.ban_profile(hash, 90, 10, game::ReportReason::Abuse));
        CHECK_FALSE(bans.ban_profile("bad", 1, 1));
    }
    game::BanStore bans(path);
    CHECK(bans.ban_reason("192.0.2.9", 20) == game::ReportReason::Other);
    CHECK(bans.ban_reason("192.0.2.8", 99, hash) == game::ReportReason::Abuse);
    CHECK_FALSE(bans.banned("192.0.2.8", 100, hash));
    const auto entries = bans.list(10, 0).items;
    REQUIRE(entries.size() == 2);
    for (const auto& row : entries) {
        CHECK_FALSE(row.title.contains("192.0."));
        CHECK_FALSE(row.detail.contains(hash));
        if (row.title.starts_with("Profile")) {
            REQUIRE(bans.unban_id(row.id));
            CHECK_FALSE(bans.unban_id(row.id));
        }
    }
    CHECK_FALSE(game::BanStore(path).banned("192.0.2.8", 20, hash));
    REQUIRE(bans.ban("192.0.2.8", 100, 20, hash));
    CHECK(bans.unban(hash));
    CHECK(bans.banned("192.0.2.8", 20));
    CHECK_FALSE(bans.banned("192.0.2.10", 20, hash));
}

TEST_CASE("the evidence queue caps, links and resolves reports across restarts",
          "[moderation][reports]") {
    test::TempDir dir;
    const auto root = dir.file("dummy").parent_path();
    const std::string reporter(40, 'a'), target(40, 'b');
    game::PlayerReport row{
        0,        1000,   1,        game::ReportReason::Abuse, "maps/arena01.glb",
        reporter, target, "Player", R"(said "hi" \ ok)",       "pending-123"};
    {
        game::ReportStore store(root);
        REQUIRE(store.set_admin(reporter, true));
        CHECK_FALSE(store.set_admin("bad", true));
        for (std::size_t i = 0; i <= game::ReportStore::kCap; ++i)
            REQUIRE(store.add(row) == i + 1);
        store.link_replay(row.replay, "123.replay");
    }
    game::ReportStore restored(root);
    CHECK(restored.admin(reporter));
    REQUIRE(restored.reports().size() == 128);
    CHECK(restored.reports().back().id == 2);
    const auto& newest = restored.reports().front();
    CHECK(newest.id == 129);
    CHECK(newest.replay == "123.replay");
    CHECK(newest.chat == row.chat);
    CHECK(newest.target == row.target);
    CHECK(newest.reporter == row.reporter);
    CHECK_FALSE(game::report_item(newest).detail.contains(target));
    REQUIRE(restored.set_admin(reporter, false));
    REQUIRE(restored.resolve(129));
    CHECK_FALSE(restored.resolve(129));
    game::ReportStore again(root);
    CHECK_FALSE(again.admin(reporter));
    CHECK(again.add(row) == 130);
    row.chat = std::string(361, 'a');
    CHECK(again.add(row) == 0);
    row.chat = "bad\nrow";
    CHECK(again.add(row) == 0);
}

TEST_CASE("malformed role and evidence files fail closed without losing the originals",
          "[moderation][reports]") {
    test::TempDir dir;
    const std::string key(40, 'a');
    std::ofstream(dir.file("fps_admins.txt")) << key << "\nbad\n";
    std::ofstream(dir.file("fps_reports.txt")) << "FPSREPORT1 4\n3 123 1 0";
    game::ReportStore store(dir.file("dummy").parent_path());
    CHECK_FALSE(store.admin(key));
    CHECK_FALSE(store.set_admin(key, true));
    CHECK(store.reports().empty());
    CHECK(store.add({0, 1, 1, game::ReportReason::Abuse, "map", {}, {}, "target", {}, {}}) == 0);
}
