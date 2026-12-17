#include "game/client/atmosphere.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Larger arenas keep long sightlines clear and use their own skies", "[atmosphere]") {
    const auto a = game::atmosphere_for("maps/arena01.glb");
    const auto b = game::atmosphere_for("arena02.glb");
    const auto c = game::atmosphere_for("maps/arena03.glb");
    const auto d = game::atmosphere_for("maps/arena04.glb");
    CHECK(a.density > b.density);
    CHECK(b.density > c.density);
    CHECK(c.density > d.density);
    CHECK(d.density > 0.0f);
    CHECK(d.start > a.start);
    CHECK(a.horizon != b.horizon);
    CHECK(c.horizon != d.horizon);
    CHECK(game::atmosphere_for("maps/other-arena04.glb").density == a.density);
}
