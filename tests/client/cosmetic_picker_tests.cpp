#include "game/client/cosmetic_picker.h"

#include <catch2/catch_test_macros.hpp>

#include "game/shared/cosmetics.h"

TEST_CASE("Locked cosmetics have previews but cannot be equipped", "[client][cosmetics]") {
    game::CosmeticPicker picker;
    const game::Cosmetics equipped{1, 0, 1};
    const auto owned = game::earned_cosmetics(1000);
    CHECK(picker.selected(equipped) == 1);
    CHECK_FALSE(picker.proposal(equipped, owned));
    picker.preview(2);
    CHECK(picker.selected(equipped) == 2);
    CHECK_FALSE(picker.unlocked(owned, 2));
    CHECK_FALSE(picker.proposal(equipped, owned));
    CHECK(picker.proposal(equipped, game::earned_cosmetics(4000)) == game::Cosmetics{2, 0, 1});
    picker.preview(0);
    CHECK(picker.unlocked(owned, 0));
    CHECK(picker.proposal(equipped, owned) == game::Cosmetics{0, 0, 1});
}

TEST_CASE("Changing categories preserves the last confirmed equipment", "[client][cosmetics]") {
    game::CosmeticPicker picker;
    picker.preview(1);
    picker.select(game::CosmeticKind::Emblem);
    const game::Cosmetics first{1, 2, 3};
    CHECK(picker.selected(first) == 2);
    picker.preview(3);
    const game::Cosmetics updated{2, 2, 1};
    CHECK(picker.proposal(updated, game::kAllCosmetics) == game::Cosmetics{2, 3, 1});
    picker.select(game::CosmeticKind::Spray);
    CHECK(picker.selected(updated) == 1);
    picker.preview(4);
    CHECK_FALSE(picker.proposal(updated, game::kAllCosmetics));
    picker.preview(2);
    CHECK(picker.proposal(updated, game::kAllCosmetics) == game::Cosmetics{2, 2, 2});
}
