#include "game/server/replay_archive.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <string>
#include <vector>

#include "game/shared/box_map.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"
#include "tests/server/temp_dir.h"

namespace {

game::Replay match(std::uint32_t ticks) {
    game::Replay replay;
    replay.map_path = "maps/arena01.glb";
    replay.arsenal.weapons.emplace_back();
    replay.start_tick = 100;
    replay.end_tick = ticks + replay.start_tick;
    return replay;
}

std::vector<std::string> ids(const std::filesystem::path& directory) {
    std::vector<std::string> result;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        if (entry.path().extension() == ".replay")
            result.push_back(entry.path().stem().string());
    std::sort(result.begin(), result.end(), std::greater<>{});
    return result;
}

using Archive = game::ReplayArchive;

std::string read_text(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST_CASE("The public archive keeps the last twenty matches across server restarts",
          "[server][replay]") {
    test::TempDir dir;
    const auto path = dir.file("replays");
    CHECK(Archive(path).list_json() == "[]");
    CHECK_FALSE(std::filesystem::exists(path));
    Archive archive(path, Archive::Access::ReadWrite);
    for (std::uint32_t tick = 1; tick <= 22; ++tick)
        REQUIRE(archive.save(match(tick)));
    const auto first = ids(path);
    REQUIRE(first.size() == 20);

    Archive restarted(path, Archive::Access::ReadWrite);
    CHECK(restarted.list_json() == archive.list_json());
    REQUIRE(restarted.save(match(23)));
    CHECK_FALSE(restarted.save(game::Replay{}));
    const auto retained = ids(path);
    REQUIRE(retained.size() == 20);
    CHECK_FALSE(restarted.download(first.back()));
    std::string expected = "[";
    for (std::size_t i = 0; i < retained.size(); ++i) {
        if (i != 0)
            expected += ',';
        expected += std::format(
            R"({{"id":"{}","map":"maps/arena01.glb","mode":"tdm","ticks":{},"playable":true}})",
            retained[i], 23 - i);
        const auto bytes = restarted.download(retained[i]);
        REQUIRE(bytes);
        const auto reference = game::encode_replay(match(23 - static_cast<std::uint32_t>(i)));
        CHECK(*bytes ==
              std::string(reinterpret_cast<const char*>(reference.data()), reference.size()));
    }
    expected += ']';
    CHECK(restarted.list_json() == expected);
}

TEST_CASE("Only supported, intact, size-bounded files in the public index are downloadable",
          "[server][replay]") {
    test::TempDir dir;
    const auto old = dir.file("1710000000001.replay");
    const auto short_file = dir.file("1710000000002.replay");
    const auto huge = dir.file("1710000000003.replay");
    const auto good = dir.file("1710000000004.replay");
    REQUIRE(game::write_replay_file(old, match(1)));
    std::fstream(old, std::ios::binary | std::ios::in | std::ios::out).seekp(4).put(4);
    REQUIRE(game::write_replay_file(short_file, match(2)));
    std::filesystem::resize_file(short_file, 15);
    REQUIRE(game::write_replay_file(huge, match(3)));
    std::filesystem::resize_file(huge, game::kMaxReplayBytes + 1);
    REQUIRE(game::write_replay_file(good, match(4)));
    REQUIRE(game::write_replay_file(dir.file("manual.replay"), match(5)));
    Archive archive(dir.path());
    CHECK(
        archive.list_json() ==
        R"([{"id":"1710000000004","map":"maps/arena01.glb","mode":"tdm","ticks":4,"playable":true},)"
        R"({"id":"1710000000003","map":"","mode":"","ticks":0,"playable":false},)"
        R"({"id":"1710000000002","map":"","mode":"","ticks":0,"playable":false},)"
        R"({"id":"1710000000001","map":"","mode":"","ticks":0,"playable":false}])");
    CHECK(archive.download("1710000000004"));
    for (const auto* id : {"1710000000001", "1710000000002", "1710000000003", "manual",
                           "1710000000004.replay", "../manual", "x/../1710000000004", ""})
        CHECK_FALSE(archive.download(id));

    // A replacement file must not bypass the size check or redirect the GET.
    std::filesystem::resize_file(good, game::kMaxReplayBytes + 1);
    CHECK_FALSE(archive.download("1710000000004"));
#if !defined(_WIN32)
    std::filesystem::remove(good);
    std::filesystem::create_symlink(dir.file("manual.replay"), good);
    CHECK_FALSE(archive.download("1710000000004"));
    CHECK_FALSE(Archive(dir.path()).list_json().contains("1710000000004"));
#endif
}

TEST_CASE("Aim evidence and the matching custom map stay local with a playable replay",
          "[server][replay][moderation]") {
    namespace fs = std::filesystem;
    test::TempDir dir;
    const auto reviews = dir.file("reviews");
    const auto json = game::write_box_map(game::starter_box_map());
    auto replay = match(90);
    replay.map_path = game::custom_map_path(json);
    const std::string report = "player 3 trigger ticks 102-130\nplayer 4 snaps ticks 150-160";
    CHECK_FALSE(Archive(dir.path()).save_review(replay, report, json));
    CHECK_FALSE(fs::exists(reviews));

    Archive archive(dir.path(), Archive::Access::ReadWrite);
    CHECK_FALSE(archive.save_review(replay, "", json));
    CHECK_FALSE(archive.save_review(replay, report));
    CHECK_FALSE(archive.save_review(replay, report, json + " "));
    CHECK_FALSE(archive.save_review(game::Replay{}, report));
    CHECK(fs::is_empty(reviews));
    REQUIRE(archive.save_review(replay, report, json));
    fs::directory_iterator it(reviews);
    REQUIRE(it != fs::directory_iterator{});
    const auto path = it->path();
    CHECK(++it == fs::directory_iterator{});
#if !defined(_WIN32)
    const auto other_users = fs::perms::group_all | fs::perms::others_all;
    CHECK((fs::status(path).permissions() & other_users) == fs::perms::none);
#endif
    CHECK(read_text(path / "evidence.txt") == report);
    CHECK(read_text(path / "map.json") == json);
    const auto saved = game::read_replay_file(path / "match.replay");
    REQUIRE(saved);
    CHECK(game::encode_replay(*saved) == game::encode_replay(replay));

    const auto id = path.filename().string();
    CHECK(archive.list_json() == "[]");
    CHECK_FALSE(archive.open(id));
    const Archive restarted(dir.path());
    CHECK(restarted.list_json() == "[]");
    CHECK_FALSE(restarted.open(id));
    CHECK_FALSE(restarted.download("reviews/" + id + "/match.replay"));
    CHECK_FALSE(restarted.download("reviews/" + id + "/evidence.txt"));
    CHECK_FALSE(restarted.download("reviews/" + id + "/map.json"));
}

TEST_CASE("Review retention outlasts public rotation and keeps the latest hundred after restart",
          "[server][replay][moderation]") {
    namespace fs = std::filesystem;
    test::TempDir dir;
    const auto reviews = dir.file("reviews");
    Archive archive(dir.path(), Archive::Access::ReadWrite);
    REQUIRE(archive.save_review(match(1), "first"));
    const auto first = fs::directory_iterator(reviews)->path();
    for (std::uint32_t i = 1; i <= 21; ++i)
        REQUIRE(archive.save(match(i)));
    CHECK(read_text(first / "evidence.txt") == "first");
    CHECK_FALSE(fs::exists(first / "map.json"));
    for (std::uint32_t i = 2; i <= 100; ++i)
        REQUIRE(archive.save_review(match(i), std::to_string(i)));
    CHECK(fs::exists(first));

    Archive restarted(dir.path(), Archive::Access::ReadWrite);
    REQUIRE(restarted.save_review(match(101), "101"));
    CHECK_FALSE(fs::exists(first));
    CHECK(restarted.list_json() == archive.list_json());
    std::vector<std::string> retained;
    for (const auto& entry : fs::directory_iterator(reviews))
        retained.push_back(entry.path().filename().string());
    std::sort(retained.begin(), retained.end());
    REQUIRE(retained.size() == 100);
    for (std::size_t i = 0; i < retained.size(); ++i) {
        const auto path = reviews / retained[i];
        CHECK(read_text(path / "evidence.txt") == std::to_string(i + 2));
        const auto saved = game::read_replay_file(path / "match.replay");
        REQUIRE(saved);
        CHECK(saved->end_tick - saved->start_tick == i + 2);
    }
    const auto oldest = reviews / retained.front();
    std::ofstream(oldest / "notes.txt") << "keep me";
    REQUIRE(restarted.save_review(match(102), "102"));
    CHECK_FALSE(fs::exists(oldest / "match.replay"));
    CHECK_FALSE(fs::exists(oldest / "evidence.txt"));
    CHECK(read_text(oldest / "notes.txt") == "keep me");
}

TEST_CASE("A blocked review directory leaves the public archive writable",
          "[server][replay][moderation]") {
    test::TempDir dir;
    test::TempDir other;
    SECTION("an existing file") {
        std::ofstream(dir.file("reviews")) << "keep me";
    }
#if !defined(_WIN32)
    SECTION("a symlink to an unrelated directory") {
        std::filesystem::create_directory_symlink(other.path(), dir.file("reviews"));
    }
#endif
    Archive archive(dir.path(), Archive::Access::ReadWrite);
    CHECK_FALSE(archive.save_review(match(1), "flag"));
    CHECK(std::filesystem::is_empty(other.path()));
    CHECK(archive.save(match(1)));
}
