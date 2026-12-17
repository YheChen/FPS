#include "game/shared/breakables.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>

namespace {
using game::BreakKind;

TEST_CASE("glass breaks on the first hit and reports the transition just once", "[breakables]") {
    game::BreakState state;
    CHECK_FALSE(state.damage(0, BreakKind::Glass, 0.0f));
    CHECK_FALSE(state.damage(0, BreakKind::Glass, -1.0f));
    CHECK_FALSE(state.damage(0, BreakKind::Glass, std::numeric_limits<float>::quiet_NaN()));
    CHECK_FALSE(state.damage(game::kMaxBreakables, BreakKind::Glass, 1.0f));
    CHECK(state.broken == 0);
    CHECK(state.damage(63, BreakKind::Glass, 0.01f));
    CHECK_FALSE(state.damage(63, BreakKind::Glass, 99.0f));
    CHECK(state.broken == (std::uint64_t{1} << 63));
}

TEST_CASE("crates take 100 damage each and reset both partial damage and breaks", "[breakables]") {
    game::BreakState state;
    CHECK_FALSE(state.damage(0, BreakKind::Crate, 99.5f));
    CHECK_FALSE(state.damage(1, BreakKind::Crate, 0.5f));
    CHECK(state.damage(0, BreakKind::Crate, 0.5f));
    CHECK_FALSE(state.damage(0, BreakKind::Crate, 100.0f));
    CHECK(state.broken == 1);
    state = {};
    CHECK(state.broken == 0);
    CHECK_FALSE(state.damage(1, BreakKind::Crate, 99.5f));
    CHECK_FALSE(state.damage(0, BreakKind::Crate, 99.5f));
    CHECK(state.damage(1, BreakKind::Crate, 15.0f));
    CHECK(state.broken == 2);
}

TEST_CASE("blasts damage the closest face or corner with linear falloff", "[breakables]") {
    const game::Breakable crate{BreakKind::Crate, {10, 1, 4}, {4, 2, 2}};
    const auto blast = [&](glm::vec3 origin) {
        return game::blast_damage(crate, origin, 5.0f, 100.0f);
    };
    CHECK(blast(crate.center) == 100.0f);
    CHECK(blast({12, 1, 4}) == 100.0f);
    CHECK(blast({15, 2, 9}) == 0.0f);  // 3 m and 4 m beyond the corner
    CHECK(blast({10, 12, 4}) == 0.0f);
    const auto splash = blast({5.5f, 1, 4});
    CHECK(splash == Catch::Approx(50));
    game::BreakState state;
    CHECK_FALSE(state.damage(0, crate.kind, 50.0f));
    CHECK(state.damage(0, crate.kind, splash));
}
}  // namespace
