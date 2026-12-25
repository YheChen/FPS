#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <optional>

#include <glm/glm.hpp>

#include "game/client/damage_cues.h"

TEST_CASE("Incoming bearings survive crossfire without following hidden targets", "[damage][hud]") {
    game::DamageCues cues;
    glm::vec3 source{2, 0, 0};
    cues.hit(source);
    source = {0, 0, -1};
    cues.advance(0.5f);
    cues.hit(source);
    cues.hit(std::nullopt);
    CHECK(std::sin(cues.arcs[0].bearing) > 0.99f);
    CHECK(cues.arcs[1].bearing == 0.0f);
    cues.advance(0.4f);
    CHECK(cues.arcs[0].remaining == 0.0f);
    CHECK(cues.arcs[1].remaining > 0.0f);
    CHECK(cues.unknown > 0.0f);
    cues.advance(0.5f);
    CHECK(cues.unknown == 0.0f);
    CHECK(cues.arcs[1].remaining == 0.0f);
}

TEST_CASE("Frag warning filters harmless throws at the damage boundary", "[damage][hud]") {
    using game::dangerous_frag;
    using enum game::GrenadeKind;
    CHECK(dangerous_frag(Frag, false, false, false, 5.49f));
    CHECK_FALSE(dangerous_frag(Frag, false, false, false, game::kGrenadeBlastRadius));
    CHECK_FALSE(dangerous_frag(Frag, true, false, false, 1));
    CHECK(dangerous_frag(Frag, true, true, false, 1));
    CHECK_FALSE(dangerous_frag(Frag, false, false, true, 1));
    CHECK_FALSE(dangerous_frag(Flash, false, false, false, 1));
    CHECK_FALSE(dangerous_frag(Smoke, false, false, false, 1));
}
