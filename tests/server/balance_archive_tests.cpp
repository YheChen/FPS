#include "game/server/balance_archive.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "tests/server/temp_dir.h"

namespace {

namespace fs = std::filesystem;
using Archive = game::BalanceArchive;

std::vector<fs::path> files(const fs::path& directory) {
    std::vector<fs::path> paths;
    for (const auto& entry : fs::directory_iterator(directory))
        paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::string read_text(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

}  // namespace

TEST_CASE("Balance logs survive simultaneous finishes, interrupted writes and restarts",
          "[server][balance]") {
    test::TempDir dir;
    const auto path = dir.file("balance");
    Archive archive(path);
    constexpr std::string_view first = "{\"type\":\"header\"}\n{\"type\":\"kill\"}\n";
    REQUIRE(archive.save(first));
    REQUIRE(archive.save("{}\n"));
    auto before = files(path);
    REQUIRE(before.size() == 2);
    CHECK(before[0].filename().string().starts_with("balance-"));
    CHECK(before[0].extension() == ".jsonl");
    // Force an ID ahead of the wall clock without sleeping between saves.
    const auto future = path / "balance-8000000000000.jsonl";
    fs::rename(before[1], future);
    before[1] = future;
    auto pending = before[1];
    pending += ".tmp";
    std::ofstream(pending) << "{";

    Archive restarted(path);
    CHECK(files(path) == before);
    REQUIRE(restarted.save("[]\n"));
    const auto after = files(path);
    REQUIRE(after.size() == 3);
    CHECK(after[2].filename() == "balance-8000000000001.jsonl");
    CHECK(read_text(after[0]) == first);
    CHECK(read_text(after[1]) == "{}\n");
    CHECK(read_text(after[2]) == "[]\n");
}

TEST_CASE("Balance logs expire after thirty days on startup, on save and while idle",
          "[server][balance]") {
    test::TempDir dir;
    Archive archive(dir.path());
    const auto now = fs::file_time_type::clock::now();
    REQUIRE(archive.save("{}\n"));
    const auto first = files(dir.path()).at(0);
    fs::last_write_time(first, now - std::chrono::days{29});
    archive.prune();
    CHECK(fs::exists(first));
    fs::last_write_time(first, now - std::chrono::days{30});
    SECTION("periodic maintenance") {
        archive.prune();
    }
    SECTION("restart") {
        Archive restarted(dir.path());
    }
    SECTION("another match") {
        REQUIRE(archive.save("[]\n"));
        REQUIRE(files(dir.path()).size() == 1);
    }
    CHECK_FALSE(fs::exists(first));
}

TEST_CASE("The balance size cap keeps whole matches and evicts by modification time",
          "[server][balance]") {
    test::TempDir dir;
    Archive archive(dir.path());
    REQUIRE(archive.save("1\n"));
    REQUIRE(archive.save("2\n"));
    REQUIRE(archive.save("3\n"));
    const auto before = files(dir.path());
    REQUIRE(before.size() == 3);
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(before[1], now - std::chrono::hours{2});
    fs::last_write_time(before[0], now - std::chrono::hours{1});

    Archive smaller(dir.path(), 4);
    CHECK_FALSE(fs::exists(before[1]));
    CHECK_FALSE(smaller.save(""));
    CHECK_FALSE(smaller.save("1234\n"));
    CHECK(read_text(before[0]) == "1\n");
    CHECK(read_text(before[2]) == "3\n");
    REQUIRE(smaller.save("4\n"));
    CHECK_FALSE(fs::exists(before[0]));
    CHECK(read_text(before[2]) == "3\n");
    REQUIRE(smaller.save("123\n"));
    const auto after = files(dir.path());
    REQUIRE(after.size() == 1);
    CHECK(read_text(after[0]) == "123\n");
}

TEST_CASE("Balance retention owns only its own regular files", "[server][balance]") {
    test::TempDir dir;
    std::ofstream(dir.file("operator.jsonl")) << "keep";
    std::ofstream(dir.file("balance-171000000000x.jsonl")) << "keep";
    std::ofstream(dir.file("balance-1710000000000.jsonl.bak")) << "keep";
    std::ofstream(dir.file("balance-operator.jsonl.tmp")) << "keep";
    fs::create_directory(dir.file("balance-1710000000002.jsonl"));
#if !defined(_WIN32)
    fs::create_symlink(dir.file("operator.jsonl"), dir.file("balance-9999999999999.jsonl"));
    fs::create_symlink(dir.file("operator.jsonl"), dir.file("balance-1710000000004.jsonl.tmp"));
#endif
    const auto before = files(dir.path());
    std::ofstream(dir.file("balance-1710000000000.jsonl")) << "old";
    std::ofstream(dir.file("balance-1710000000001.jsonl.tmp")) << "interrupted";
    Archive archive(dir.path(), 0);
    CHECK_FALSE(archive.save("{}\n"));
    CHECK(files(dir.path()) == before);
    CHECK(read_text(dir.file("operator.jsonl")) == "keep");
    CHECK(Archive(dir.path()).save("{}\n"));
}

TEST_CASE("A blocked balance directory fails safely and can recover", "[server][balance]") {
    test::TempDir dir;
    const auto path = dir.file("balance");
    std::ofstream(path) << "keep";
    Archive archive(path);
    CHECK_FALSE(archive.save("{}\n"));
    CHECK(read_text(path) == "keep");
    fs::remove(path);
    REQUIRE(archive.save("{}\n"));
#if !defined(_WIN32)
    const auto other = dir.file("other");
    fs::rename(path, other);
    fs::create_directory_symlink(other, path);
    CHECK_FALSE(archive.save("[]\n"));
    Archive redirected(path / "", 0);
    CHECK_FALSE(redirected.save("[]\n"));
    const auto untouched = files(other);
    REQUIRE(untouched.size() == 1);
    CHECK(read_text(untouched[0]) == "{}\n");
#endif
}
