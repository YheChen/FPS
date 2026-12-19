#include "game/client/user_data.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "game/client/settings.h"
#include "game/shared/box_map.h"
#include "tests/server/temp_dir.h"

namespace {
namespace fs = std::filesystem;

void fixture(const fs::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary);
    file << bytes;
    file.close();
    REQUIRE(file.good());
}

TEST_CASE("User data paths are independent of the launch directory", "[client][settings]") {
    const game::UserData normal{"profile", "working"};
    CHECK(normal.settings_path() == fs::path("profile") / "fps_settings.cfg");
    CHECK(normal.map_path(1) == fs::path("profile") / "fps_map_1.json");
    CHECK(normal.map_path(8) == fs::path("profile") / "fps_map_8.json");
    CHECK(normal.map_path(0).empty());
    CHECK(normal.map_path(9).empty());
    const game::UserData redirected{"profile", "working", "sandbox"};
    CHECK(redirected.settings_path() == fs::path("sandbox") / "fps_settings.cfg");
    CHECK(redirected.map_path(3) == fs::path("sandbox") / "fps_map_3.json");
    const game::UserData unavailable{{}, "working"};
    CHECK(unavailable.settings_path().empty());
    CHECK(unavailable.map_path(1).empty());
}

TEST_CASE("First launch moves the old settings intact and retains the profile",
          "[client][settings]") {
    test::TempDir dir;
    const auto old = dir.file("fps_settings.cfg");
    const auto preferences = dir.file("new profile");
    const std::string code(32, 'a');
    const auto original = "name=old player\r\nprofile_secret=" + code + "\r\n";
    fixture(old, original);
    game::UserData first{preferences, dir.path()};
    REQUIRE(first.read_settings() == original);
    CHECK_FALSE(fs::exists(old));
    REQUIRE(fs::is_regular_file(first.settings_path()));
    game::UserData next{preferences, dir.path()};
    const auto bytes = next.read_settings();
    REQUIRE(bytes == original);
    auto settings = game::parse_settings(*bytes);
    CHECK(settings.profile_secret == code);
    settings.name = "renamed";
    REQUIRE(next.write_settings(game::serialize_settings(settings)));
    const auto updated = next.read_settings();
    REQUIRE(updated);
    CHECK(game::parse_settings(*updated).name == "renamed");
    CHECK(game::parse_settings(*updated).profile_secret == code);
#if !defined(_WIN32)
    const auto permissions = fs::status(next.settings_path()).permissions();
    CHECK((permissions & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
}

TEST_CASE("A redirected client never imports the working directory's settings or maps",
          "[client][settings]") {
    test::TempDir dir;
    fixture(dir.file("fps_settings.cfg"), "name=normal");
    fixture(dir.file("fps_map_3.json"), "draft");
    const auto preferences = dir.file("profile");
    game::UserData isolated{preferences, dir.path(), dir.file("test data")};
    CHECK_FALSE(isolated.read_settings());
    CHECK_FALSE(isolated.read_map(3));
    REQUIRE(isolated.write_settings("name=isolated"));
    CHECK(isolated.read_settings() == "name=isolated");
    REQUIRE(isolated.write_map(3, "new draft"));
    CHECK(isolated.read_map(3) == "new draft");
    CHECK_FALSE(fs::exists(preferences));
    game::UserData normal{dir.path(), {}};
    CHECK(normal.read_settings() == "name=normal");
    CHECK(normal.read_map(3) == "draft");
}

TEST_CASE("An existing profile wins and a failed move leaves old data readable",
          "[client][settings]") {
    test::TempDir dir;
    const auto old = dir.file("fps_settings.cfg");
    fixture(old, "name=old");
    const auto preferences = dir.file("profile");
    fs::create_directory(preferences);
    game::UserData existing{preferences, dir.path()};
    fixture(existing.settings_path(), "name=new");
    CHECK(existing.read_settings() == "name=new");
    REQUIRE(fs::exists(old));

    const auto blocked = dir.file("blocked");
    fixture(blocked, "occupied");
    game::UserData failure{blocked, dir.path()};
    CHECK(failure.read_settings() == "name=old");
    CHECK_FALSE(failure.write_settings("name=replacement"));
    game::UserData unavailable{{}, dir.path()};
    CHECK(unavailable.read_settings() == "name=old");
    CHECK_FALSE(unavailable.write_settings("name=replacement"));
    CHECK(fs::is_regular_file(blocked));
    CHECK(fs::is_regular_file(old));
}

TEST_CASE("Automatic saves preserve an unreadable or concurrently created settings file",
          "[client][settings]") {
    test::TempDir dir;
    game::UserData first{dir.path(), {}};
    REQUIRE_FALSE(first.read_settings());
    fixture(first.settings_path(), "name=other");
    CHECK_FALSE(first.write_settings("name=mine"));
    CHECK(first.read_settings() == "name=other");
    const std::string oversized(1024 * 1024, 'x');
    fixture(first.settings_path(), oversized);
    CHECK_FALSE(first.read_settings());
    CHECK_FALSE(first.write_settings("name=replacement"));
    CHECK(fs::file_size(first.settings_path()) == oversized.size());

#if !defined(_WIN32)
    // An indirect file must never be imported or modified by auto-save.
    const auto indirect = dir.file("indirect");
    fs::create_directory(indirect);
    game::UserData linked{indirect, {}};
    fs::create_symlink(first.settings_path(), linked.settings_path());
    CHECK_FALSE(linked.read_settings());
    CHECK_FALSE(linked.write_settings("name=replacement"));
    CHECK(fs::is_symlink(linked.settings_path()));
    CHECK(fs::file_size(first.settings_path()) == oversized.size());
#endif
}

TEST_CASE("Closing a stale client preserves a profile restored by another session",
          "[client][settings]") {
    test::TempDir dir;
    game::UserData first{dir.path(), {}};
    game::UserData second{dir.path(), {}};
    fixture(first.settings_path(), "name=original");
    REQUIRE(first.read_settings() == "name=original");
    REQUIRE(second.read_settings() == "name=original");
    REQUIRE(first.write_settings("name=restored"));
    REQUIRE(first.write_settings("name=restored and edited"));
    CHECK_FALSE(second.write_settings("name=old session"));
    CHECK(second.read_settings() == "name=restored and edited");
    REQUIRE(second.write_settings("name=reloaded"));
    CHECK(first.read_settings() == "name=reloaded");
}

TEST_CASE("Old editor slots are copied on demand, bounded and never overwritten by a read",
          "[client][maps]") {
    test::TempDir dir;
    game::UserData data{dir.file("profile"), dir.path()};
    const auto old = dir.file("fps_map_1.json");
    const auto json = game::write_box_map(game::starter_box_map());
    fixture(old, json);
    REQUIRE(data.read_map(1) == json);
    REQUIRE(fs::is_regular_file(data.map_path(1)));
    REQUIRE(data.write_map(1, "edited"));
    CHECK(data.read_map(1) == "edited");
    CHECK(fs::file_size(old) == json.size());
    CHECK_FALSE(data.write_map(0, "ignored"));
    fixture(dir.file("fps_map_2.json"), std::string(game::kBoxMapBytes + 1, 'x'));
    CHECK_FALSE(data.read_map(2));
    CHECK_FALSE(fs::exists(data.map_path(2)));
}

}  // namespace
