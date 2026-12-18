#include "game/server/map_library.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "game/server/moderation.h"
#include "game/shared/box_map.h"
#include "game/shared/protocol.h"
#include "tests/server/temp_dir.h"

namespace {
std::string draft(std::size_t id) {
    auto map = game::starter_box_map();
    map.name = "Court " + std::to_string(id);
    return game::write_box_map(map);
}
}  // namespace

TEST_CASE("library ingestion enforces the author, title, geometry and byte limits",
          "[server][library]") {
    test::TempDir dir;
    const auto words = dir.file("words");
    std::ofstream(words) << "sailor\n";
    const game::WordFilter filter(words);
    game::MapLibrary library;
    using enum game::LibraryStatus;
    const std::string profile(40, 'a');
    CHECK(library.publish("", draft(0), filter) == Denied);
    CHECK(library.publish(profile, "{}", filter) == Invalid);
    CHECK(library.publish(profile, std::string(game::kBoxMapBytes + 1, 'x'), filter) == Invalid);
    auto map = game::starter_box_map();
    map.name = "Sailor Yard";
    CHECK(library.publish(profile, game::write_box_map(map), filter) == Filtered);
    map.name = "Bridge";
    map.author = "Sailor";
    CHECK(library.publish(profile, game::write_box_map(map), filter) == Filtered);
    map.author = "Builder";
    map.boxes.erase(map.boxes.begin());
    CHECK(library.publish(profile, game::write_box_map(map), filter) == Invalid);
    CHECK(library.list(game::LibraryAction::Newest, 0, profile).items.empty());
}

TEST_CASE("the library has a global cap and separate quotas for each publisher",
          "[server][library]") {
    game::MapLibrary library;
    const game::WordFilter filter;
    using enum game::LibraryStatus;
    for (std::size_t n = 0; n < game::MapLibrary::kCapacity; ++n) {
        const auto profile = std::format("{:040x}", n / game::MapLibrary::kPerProfile);
        REQUIRE(library.publish(profile, draft(n), filter) == Ok);
        if (n == 7)
            CHECK(library.publish(profile, draft(8), filter) == Limit);
    }
    CHECK(library.publish(std::string(40, 'f'), draft(130), filter) == Full);
    const auto page = library.list(game::LibraryAction::Newest, 31, {});
    REQUIRE(page.items.size() == 4);
    CHECK_FALSE(page.more);
    CHECK(page.items.back().name == "Court 0");
}

TEST_CASE("votes, play counts and featured maps survive restart without exposing profile hashes",
          "[server][library]") {
    test::TempDir dir;
    const auto folder = dir.file("shared");
    const std::string a(40, 'a'), b(40, 'b');
    const auto path = game::custom_map_path(draft(0));
    using enum game::LibraryStatus;
    {
        game::MapLibrary library(folder);
        for (std::size_t n = 0; n < 5; ++n)
            REQUIRE(library.publish(a, draft(n), {}) == Ok);
        CHECK(library.publish(b, draft(0), {}) == Duplicate);
        const auto page = library.list(game::LibraryAction::Newest, 0, b);
        REQUIRE(page.items.size() == 4);
        CHECK(page.items.front().name == "Court 4");
        CHECK(page.more);
        REQUIRE(library.played(path));
        CHECK(library.vote(path, {}) == Denied);
        REQUIRE(library.vote(path, b) == Ok);
        for (std::size_t n = 0; n < 3; ++n)
            REQUIRE(library.feature(game::custom_map_path(draft(n)), true) == Ok);
        CHECK(library.feature(game::custom_map_path(draft(3)), true) == Limit);
    }
    game::MapLibrary loaded(folder);
    CHECK(loaded.owner(path) == a);
    CHECK(loaded.json(path) == draft(0));
    CHECK(loaded.featured().size() == 3);
    CHECK(loaded.vote(path, b) == Duplicate);
    const auto page = loaded.list(game::LibraryAction::Popular, 0, b);
    REQUIRE_FALSE(page.items.empty());
    const auto& info = page.items.front();
    CHECK(info.map == path);
    CHECK(info.plays == 1);
    CHECK(info.votes == 1);
    CHECK(info.voted);
    CHECK(info.featured);
    CHECK(loaded.remove("../outside") == Missing);
    REQUIRE(loaded.remove(path) == Ok);
    CHECK(loaded.json(path).empty());
    CHECK(game::MapLibrary(folder).find(path) == nullptr);
}

TEST_CASE("an edited on-disk layout cannot claim the original digest", "[server][library]") {
    test::TempDir dir;
    const auto folder = dir.file("shared");
    game::MapLibrary library(folder);
    REQUIRE(library.publish(std::string(40, 'a'), draft(1), {}) == game::LibraryStatus::Ok);
    const auto path = game::custom_map_path(draft(1));
    const auto record = folder / (path.substr(game::kCustomMapPrefix.size(), 40) + ".fpsmap");
    std::ofstream(record, std::ios::binary | std::ios::app) << "garbage";
    CHECK(game::MapLibrary(folder).find(path) == nullptr);
}
