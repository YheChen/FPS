#include "game/shared/profile.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>

#include "engine/assets/paths.h"

TEST_CASE("profile XP counts each action and match bonus once", "[profile]") {
    CHECK(game::profile_xp(0, 0, 0, false, false) == 0);
    CHECK(game::profile_xp(1, 0, 0, false, false) == 100);
    CHECK(game::profile_xp(0, 1, 0, false, false) == 50);
    CHECK(game::profile_xp(0, 0, 1, false, false) == 150);
    CHECK(game::profile_xp(0, 0, 0, false, true) == 100);
    CHECK(game::profile_xp(0, 0, 0, true, true) == 300);
    CHECK(game::profile_xp(4, 3, 2, true, true) == 1'150);
}

TEST_CASE("profiles gain a level every thousand XP up to level 50", "[profile]") {
    CHECK(game::profile_level(0) == 1);
    for (std::uint32_t level = 2; level <= 50; ++level) {
        const auto threshold = (level - 1) * 1'000;
        CHECK(game::profile_level(threshold - 1) == level - 1);
        CHECK(game::profile_level(threshold) == level);
    }
    CHECK(game::profile_level(50'000) == 50);
    CHECK(game::profile_level(std::numeric_limits<std::uint32_t>::max()) == 50);
}

TEST_CASE("name cards use the highest unlocked colour and ignore invalid rows", "[profile]") {
    const auto colors = game::parse_name_card_colors(
        "# Level R G B\n10 60 80 100 # blue\r\n2 0 255 1\n"
        "0 1 2 3\n51 1 2 3\n3 1 -1 3\n4 256 2 3\n5 4 5\n6 1 2 3 junk\n");
    const game::NameCardColor green{0, 255, 1};
    const game::NameCardColor blue{60, 80, 100};
    CHECK(game::parse_name_card_colors("").for_level(50) == game::NameCardColor{});
    CHECK(colors.for_level(0) == game::NameCardColor{});
    CHECK(colors.for_level(1) == game::NameCardColor{});
    CHECK(colors.for_level(2) == green);
    CHECK(colors.for_level(9) == green);
    CHECK(colors.for_level(10) == blue);
    CHECK(colors.for_level(50) == blue);
}

TEST_CASE("shipped name cards reward the first level up and the level cap", "[profile]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto text = eng::read_text_file(*root / "name_cards.txt");
    REQUIRE(text);
    const auto colors = game::parse_name_card_colors(*text);
    CHECK(colors.for_level(1) != colors.for_level(2));
    CHECK(colors.for_level(49) != colors.for_level(50));
}
