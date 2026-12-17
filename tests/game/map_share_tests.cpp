#include "game/shared/map_share.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>

#include "game/client/map_history.h"

namespace {

TEST_CASE("map codes compress a complete draft and preserve its exact JSON", "[editor]") {
    const auto json = game::write_box_map(game::starter_box_map());
    const auto code = game::encode_map_code(json);
    REQUIRE(code);
    CHECK(code->size() < json.size());
    CHECK(code->size() % 4 == 0);
    CHECK(code->find_first_not_of(
              "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=") ==
          std::string::npos);
    CHECK(game::decode_map_code(*code) == json);
}

TEST_CASE("map codes bound output, handle overlapping runs and literal boundaries", "[editor]") {
    CHECK_FALSE(game::encode_map_code(""));
    CHECK_FALSE(game::encode_map_code(std::string(game::kBoxMapBytes + 1, '0')));
    for (auto content :
         {std::string(game::kBoxMapBytes, 'x'), std::string(game::kBoxMapBytes, '\0')}) {
        if (content.front() == '\0') {
            unsigned seed = 1;
            for (auto& c : content) {
                seed = seed * 1664525u + 1013904223u;
                c = static_cast<char>(seed >> 24);
            }
        }
        const auto code = game::encode_map_code(content);
        REQUIRE(code);
        CHECK(code->size() <= game::kMaxMapCodeBytes);
        CHECK(game::decode_map_code(*code) == content);
    }
}

TEST_CASE("truncated, corrupt, oversized and malformed map codes fail closed", "[editor]") {
    const auto code = game::encode_map_code("abcabcabc");
    REQUIRE(code);
    for (std::size_t n = 0; n < code->size(); ++n)
        CHECK_FALSE(game::decode_map_code(std::string_view(*code).substr(0, n)));
    auto bad = *code;
    bad[4] = bad[4] == 'A' ? 'B' : 'A';
    CHECK_FALSE(game::decode_map_code(bad));
    CHECK_FALSE(game::decode_map_code(std::string(game::kMaxMapCodeBytes + 4, 'A')));
    for (const auto* invalid : {"!!!!", "TTEx====", "TTEAAAAAgAA=", "TTEAAAAAgA==", "TTEAAAAAHA=="})
        CHECK_FALSE(game::decode_map_code(invalid));
}

TEST_CASE("a drag is one undo step and branching drops redo", "[editor]") {
    game::MapHistory edits;
    auto& draft = edits.draft;
    const auto original = draft.map.boxes.front().center;
    for (int i = 0; i < 100; ++i) {
        edits.edit(5);
        draft.map.boxes.front().center.x += 1;
    }
    edits.release();
    edits.edit(5);
    draft.map.boxes.clear();
    CHECK_FALSE(draft.box());
    edits.undo();
    REQUIRE(draft.box());
    CHECK(draft.box()->center.x == original.x + 100.0f);
    edits.undo();
    CHECK_FALSE(edits.can_undo());
    CHECK(draft.box()->center == original);
    edits.redo();
    CHECK(edits.can_redo());
    edits.edit();
    draft.marker = true;
    CHECK_FALSE(edits.can_redo());
    edits.undo();
    CHECK_FALSE(draft.marker);
}

TEST_CASE("marker placement fills numbering gaps within pickups and breakables", "[editor]") {
    game::BoxMap map;
    map.markers = {{"pickup_ammo_2"}, {"pickup_armor_0"}, {"flag_b"}, {"spawn_0"}, {"spawn_2"}};
    CHECK(game::next_marker(map, "pickup_small_health_{}") == "pickup_small_health_1");
    CHECK(game::next_marker(map, "spawn_{}") == "spawn_1");
    CHECK_FALSE(game::next_marker(map, "flag_b"));
    CHECK(game::next_marker(map, "flag_a") == "flag_a");
    map.markers.push_back({"glass_0"});
    map.markers.push_back({"crate_2"});
    CHECK(game::next_marker(map, "crate_{}") == "crate_1");
    map.markers.push_back({"glass_1"});
    CHECK(game::next_marker(map, "glass_{}") == "glass_3");
    for (std::size_t i = 3; i < game::kMaxBreakables; ++i)
        map.markers.push_back({"crate_" + std::to_string(i)});
    CHECK_FALSE(game::next_marker(map, "glass_{}"));
    CHECK_FALSE(game::next_marker(map, "crate_{}"));
}

TEST_CASE("editor picking compares rotated boxes in world metres", "[editor]") {
    const game::MapBox box{"wall", "mat_wall", {0, 0, -7}, {4, 2, 1}, {0, 90, 0}};
    const glm::vec3 forward{0, 0, -1};
    CHECK(std::abs(game::box_hit(box, {}, forward, 100) - 5) < 0.001f);
    CHECK(game::box_hit(box, {1, 0, 0}, forward, 100) == 100.0f);
    CHECK(game::box_hit(box, {}, forward, 4) == 4.0f);
    CHECK(game::box_hit(box, {}, -forward, 100) == 100.0f);
}

}  // namespace
