#include "game/client/hud_colours.h"

#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/client/hud_settings.h"
#include "game/shared/player_color.h"

TEST_CASE("HUD palettes preserve original team tints and distinguish teams by brightness",
          "[hud][colours]") {
    for (const auto team : {game::Team::A, game::Team::B}) {
        CHECK(game::palette_tint(team, 0) == game::team_color(team));
        CHECK(game::palette_tint(team, 1) == game::team_color(team, true));
        CHECK(game::palette_tint(team, 255) == game::team_color(team));
    }
    for (std::uint8_t i = 0; i < game::kTeamPalettes.size(); ++i) {
        CAPTURE(i);
        const auto a = game::palette_tint(game::Team::A, i);
        const auto b = game::palette_tint(game::Team::B, i);
        const glm::vec3 weights{0.2126f, 0.7152f, 0.0722f};
        CHECK(glm::abs(glm::dot(a - b, weights)) > 0.25f);
    }
}

TEST_CASE("Hitmarker choices retain the original X, chevron and ring colours", "[hud][colours]") {
    const game::HudSettings saved;
    CHECK(game::hitmarker_colour(saved.hit_colour) == glm::vec3(1));
    CHECK(game::hitmarker_colour(saved.head_colour) == glm::vec3(255, 196, 64) / 255.0f);
    CHECK(game::hitmarker_colour(saved.kill_colour) == glm::vec3(255, 70, 70) / 255.0f);
    CHECK(game::hitmarker_colour(255) == glm::vec3(1));
    for (std::uint8_t i = 0; i < game::kHitColours.size(); ++i) {
        const auto rgb = game::hitmarker_colour(i);
        CHECK(glm::all(glm::greaterThanEqual(rgb, glm::vec3(0))));
        CHECK(glm::all(glm::lessThanEqual(rgb, glm::vec3(1))));
        for (std::uint8_t j = 0; j < i; ++j)
            CHECK(rgb != game::hitmarker_colour(j));
    }
}
