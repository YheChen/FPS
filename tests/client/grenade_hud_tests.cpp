#include <catch2/catch_test_macros.hpp>

#include "game/client/grenade_hud.h"

using game::GrenadeHud;
using game::GrenadeKind;

TEST_CASE("Frag and tactical indicators follow the server through a throw", "[hud][grenade]") {
    const auto ready = GrenadeHud::match(true, false, 1, false, GrenadeKind::Smoke);
    REQUIRE(ready.enabled);
    CHECK(ready.frags == 1);
    CHECK_FALSE(ready.cooking);
    CHECK(ready.tactical == GrenadeKind::Smoke);
    const auto held = GrenadeHud::match(true, false, 0, true, GrenadeKind::Smoke);
    CHECK(held.enabled);
    CHECK(held.frags == 0);
    CHECK(held.cooking);
    const auto spent = GrenadeHud::match(true, false, 0, false, GrenadeKind::Frag);
    CHECK(spent.enabled);
    CHECK_FALSE(spent.cooking);
    CHECK(spent.frags == 0);
    CHECK(spent.tactical == GrenadeKind::Frag);
}

TEST_CASE("Grenade hints respect mode restrictions and the training supply", "[hud][grenade]") {
    CHECK_FALSE(GrenadeHud{}.enabled);
    CHECK_FALSE(GrenadeHud::match(false, false, 1, false, GrenadeKind::Flash).enabled);
    CHECK_FALSE(GrenadeHud::match(true, true, 0, false, GrenadeKind::Frag).enabled);
    CHECK(GrenadeHud::match(true, true, 1, false, GrenadeKind::Frag).enabled);
    CHECK(GrenadeHud::match(true, true, 0, true, GrenadeKind::Frag).enabled);
    CHECK(GrenadeHud::lesson(false).frags == 1);
    CHECK_FALSE(GrenadeHud::lesson(false).show_tactical);
    CHECK(GrenadeHud::lesson(true).cooking);
}
