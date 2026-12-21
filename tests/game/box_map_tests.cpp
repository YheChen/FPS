#include "game/shared/box_map.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

#include "game/shared/protocol.h"

TEST_CASE("editor maps round-trip names, modes, non-grid boxes and markers", "[editor][boxmap]") {
    auto map = game::starter_box_map();
    map.name = "Café \"Yard\"";
    map.author = "A\\B";
    map.boxes.back().rotation = {-13.246f, 60, -11};
    map.markers.front().yaw = 117.875f;
    const auto json = game::write_box_map(map);
    REQUIRE_FALSE(json.empty());
    std::string error;
    auto copy = game::read_box_map(json, error);
    INFO(error);
    REQUIRE(copy);
    CHECK(copy->name == map.name);
    CHECK(copy->author == map.author);
    CHECK(copy->modes == map.modes);
    CHECK(copy->boxes.back().rotation == map.boxes.back().rotation);
    CHECK(copy->markers.front().yaw == map.markers.front().yaw);
    CHECK(game::write_box_map(*copy) == json);
}

TEST_CASE("M126 starter maps retain their playable modes when read from the library",
          "[editor][boxmap]") {
    auto map = game::starter_box_map();
    const auto current = map.modes;
    map.modes.push_back(game::MatchMode::Zombies);
    std::string error;
    const auto loaded = game::read_box_map(game::write_box_map(map), error);
    REQUIRE(loaded);
    CHECK(loaded->modes == current);
    map.modes = {game::MatchMode::Zombies};
    const auto draft = game::read_box_map(game::write_box_map(map), error);
    REQUIRE(draft);
    CHECK(draft->modes == map.modes);
}

TEST_CASE("bounded map reader rejects malformed JSON without touching physics",
          "[editor][boxmap]") {
    const auto good = game::write_box_map(game::starter_box_map());
    const auto invalid = [](const std::string& json) {
        std::string error;
        REQUIRE_FALSE(game::read_box_map(json, error));
        REQUIRE_FALSE(error.empty());
    };
    invalid("");
    invalid("{}");
    invalid(good + "[]");
    invalid(good.substr(0, good.size() - 1));
    invalid(good + std::string(game::kBoxMapBytes, ' '));
    invalid(std::string(1, static_cast<char>(0xff)));
    const auto replace = [&](const std::string& from, const std::string& to) {
        auto malformed = good;
        const auto at = malformed.find(from);
        REQUIRE(at != std::string::npos);
        malformed.replace(at, from.size(), to);
        invalid(malformed);
    };
    replace("Courtyard", "bad\\u0000name");
    replace("Courtyard", std::string(49, 'a'));
    replace("\"author\"", "\"name\"");
    replace("mat_wall", "../../wall.png");
    replace("\"tdm\"", "\"other\"");
    replace("\"tdm\"", "\"ffa\"");
    replace("\"yaw\":", "\"yaw\":1e100, \"x\":");
    replace("\"size\":[", "\"size\":[0,");
    replace("\"size\":[", "\"size\":[true,");
    replace("\"boxes\":[", "\"boxes\":[null,");
    auto map = game::starter_box_map();
    map.boxes.resize(game::kMaxBoxes + 1, map.boxes.front());
    invalid(game::write_box_map(map));
}
