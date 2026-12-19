#include "game/shared/cosmetics.h"

#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("cosmetics are earned by profile level and stock is always available", "[cosmetics]") {
    using namespace game;
    CHECK(earned_cosmetics(999) == 0);
    CHECK(owns_cosmetics(0, {}));
    CHECK_FALSE(owns_cosmetics(0, {1, 0, 0}));
    CHECK(earned_cosmetics(1000) == 0x49);
    CHECK(owns_cosmetics(earned_cosmetics(3999), {1, 1, 1}));
    CHECK_FALSE(owns_cosmetics(earned_cosmetics(3999), {1, 2, 0}));
    CHECK(owns_cosmetics(earned_cosmetics(4000), {0, 2, 2}));
    CHECK_FALSE(owns_cosmetics(earned_cosmetics(8999), {3, 1, 2}));
    CHECK(earned_cosmetics(9000) == kAllCosmetics);
    CHECK(earned_cosmetics(std::numeric_limits<std::uint32_t>::max()) == kAllCosmetics);
    CHECK_FALSE(owns_cosmetics(kAllCosmetics, {4, 1, 1}));
    CHECK_FALSE(owns_cosmetics(cosmetic_bit(CosmeticKind::Skin, 2), {0, 2, 0}));
    CHECK_FALSE(owns_cosmetics(0xffff, {}));
}
