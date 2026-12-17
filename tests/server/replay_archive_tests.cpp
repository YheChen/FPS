#include "game/server/replay_archive.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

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
