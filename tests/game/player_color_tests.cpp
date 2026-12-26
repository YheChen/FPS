#include "game/shared/player_color.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/rendering/postfx_math.h"
#include "game/client/hud_colours.h"

// Check the HUD chips and the rendered figures separately. The same albedos
// appear directly on the scoreboard and through the tone curve in the arena.
namespace {

// The arena's own surfaces, roughly: mottled grey concrete floor, tan wall
// panels, blue-grey pillars, green centre platform, and the two ends of the
// sky gradient. Approximated from tools/gen_textures.py and sky.h -- exact
// values are not the point, the neighbourhood is.
constexpr std::array<glm::vec3, 6> kArenaColors{{
    {0.46f, 0.47f, 0.49f},  // floor
    {0.60f, 0.56f, 0.50f},  // wall
    {0.33f, 0.38f, 0.48f},  // pillar
    {0.36f, 0.52f, 0.40f},  // platform
    {0.38f, 0.44f, 0.54f},  // sky, horizon
    {0.09f, 0.18f, 0.40f},  // sky, zenith
}};

float srgb_to_linear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// CIE L*a*b* under D65. Perceptual, unlike RGB distance: two colours 0.2 apart
// in blue are far less different than two 0.2 apart in green, and a test that
// used RGB distance would happily accept a palette nobody can read.
glm::vec3 to_lab(const glm::vec3& rgb) {
    const float r = srgb_to_linear(rgb.r);
    const float g = srgb_to_linear(rgb.g);
    const float b = srgb_to_linear(rgb.b);
    const float x = (0.4124564f * r + 0.3575761f * g + 0.1804375f * b) / 0.95047f;
    const float y = 0.2126729f * r + 0.7151522f * g + 0.0721750f * b;
    const float z = (0.0193339f * r + 0.1191920f * g + 0.9503041f * b) / 1.08883f;
    const auto f = [](float t) {
        return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f;
    };
    return {116.0f * f(y) - 16.0f, 500.0f * (f(x) - f(y)), 200.0f * (f(y) - f(z))};
}

float delta_e(const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 d = to_lab(a) - to_lab(b);
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

// Vienot, Brettel & Mollon (1999) dichromat simulation, via the Hunt-Pointer-
// Estevez cone space. Deuteranopia reconstructs the missing M response from L
// and S, which is what makes red and green collapse onto each other.
glm::vec3 simulate_deuteranopia(const glm::vec3& rgb) {
    const float r = srgb_to_linear(rgb.r);
    const float g = srgb_to_linear(rgb.g);
    const float b = srgb_to_linear(rgb.b);
    const float l = 17.8824f * r + 43.5161f * g + 4.11935f * b;
    const float s = 0.0299566f * r + 0.184309f * g + 1.46709f * b;
    const float m = 0.494207f * l + 1.24827f * s;
    const auto encode = [](float v) {
        const float c = std::clamp(v, 0.0f, 1.0f);
        return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    };
    return {encode(0.0809444479f * l - 0.130504409f * m + 0.116721066f * s),
            encode(-0.0102485335f * l + 0.0540193266f * m - 0.113614708f * s),
            encode(-0.000365296938f * l - 0.00412161469f * m + 0.693511405f * s)};
}

}  // namespace

TEST_CASE("a player's colour follows their id, not their arrival", "[player_color]") {
    for (std::uint8_t id = 0; id < game::kMaxPlayers; ++id) {
        CHECK(game::player_color(id) == game::kPlayerColors[id]);
    }
    // The stability that matters: the same id is the same colour on every
    // client and across a rejoin, because nothing else feeds the lookup.
    CHECK(game::player_color(3) == game::player_color(3));

    // The world must never inherit the last slot's colour.
    CHECK(game::player_color(game::kNoPlayer) == game::kNoPlayerColor);
    CHECK(game::player_color(game::kMaxPlayers) == game::kNoPlayerColor);
}

TEST_CASE("every player colour is a usable albedo", "[player_color]") {
    for (const glm::vec3& color : game::kPlayerColors) {
        CHECK(color.r >= 0.0f);
        CHECK(color.g >= 0.0f);
        CHECK(color.b >= 0.0f);
        CHECK(color.r <= 1.0f);
        CHECK(color.g <= 1.0f);
        CHECK(color.b <= 1.0f);
    }
}

TEST_CASE("no two players share a colour anyone could confuse", "[player_color]") {
    float worst = 1e9f;
    for (std::size_t a = 0; a < game::kPlayerColors.size(); ++a) {
        for (std::size_t b = a + 1; b < game::kPlayerColors.size(); ++b) {
            worst = std::min(worst, delta_e(game::kPlayerColors[a], game::kPlayerColors[b]));
        }
    }
    CHECK(worst > 35.0f);
}

// Deuteranopia is ~8% of men, and a palette that separates only along the
// red-green axis is invisible to all of them. Simulating the palette and
// re-measuring is the only way to keep that property through future edits.
TEST_CASE("player colours survive deuteranopia", "[player_color]") {
    float worst = 1e9f;
    for (std::size_t a = 0; a < game::kPlayerColors.size(); ++a) {
        for (std::size_t b = a + 1; b < game::kPlayerColors.size(); ++b) {
            worst = std::min(worst, delta_e(simulate_deuteranopia(game::kPlayerColors[a]),
                                            simulate_deuteranopia(game::kPlayerColors[b])));
        }
    }
    CHECK(worst > 15.0f);
}

TEST_CASE("the player kit separates team cloth from the textured face and hands",
          "[player_color][kit]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    eng::AssetCache assets{*root};
    const auto* model = assets.model("models/character.glb");
    REQUIRE(model);
    bool cloth = false;
    bool equipment = false;
    for (const auto& node : model->nodes) {
        if (node.skin != 0 || node.mesh < 0)
            continue;
        for (const auto& part : model->meshes.at(static_cast<std::size_t>(node.mesh)).primitives) {
            REQUIRE_FALSE(part.mesh.indices.empty());
            const auto& material = model->materials.at(static_cast<std::size_t>(part.material));
            const bool tint = game::team_material(material.name);
            const auto base = glm::vec3{material.base_color};
            if (tint) {
                cloth = true;
                CHECK(material.base_color_image == -1);
                for (const auto& identity : game::kPlayerColors)
                    CHECK(game::player_albedo(base, tint, identity) == identity);
            } else {
                equipment = true;
                REQUIRE(material.base_color_image >= 0);
                CHECK(
                    model->images.at(static_cast<std::size_t>(material.base_color_image)).valid());
            }
            for (std::uint8_t i = 0; i < game::kTeamPalettes.size(); ++i) {
                CAPTURE(i);
                const auto a =
                    game::player_albedo(base, tint, game::palette_tint(game::Team::A, i));
                const auto b =
                    game::player_albedo(base, tint, game::palette_tint(game::Team::B, i));
                if (tint)
                    CHECK(delta_e(simulate_deuteranopia(a), simulate_deuteranopia(b)) > 30.0f);
                else
                    CHECK(a == b);
            }
        }
    }
    CHECK(cloth);
    CHECK(equipment);
}

TEST_CASE("all player tints stay distinct after lighting and tone mapping", "[player_color]") {
    // Sample the same material mask as the renderer for the cloth.
    constexpr glm::vec3 ambient{0.20f, 0.22f, 0.26f};
    constexpr glm::vec3 sunlight{1.0f, 0.97f, 0.90f};
    const auto check_pairs = [](glm::vec3 light, float normal, float deutan) {
        for (std::size_t i = 0; i < game::kPlayerColors.size(); ++i) {
            const auto a =
                eng::aces_tonemap(game::player_albedo(glm::vec3{1}, game::team_material("team"),
                                                      game::kPlayerColors[i]) *
                                  light);
            for (std::size_t j = i + 1; j < game::kPlayerColors.size(); ++j) {
                CAPTURE(i, j);
                const auto b =
                    eng::aces_tonemap(game::player_albedo(glm::vec3{1}, game::team_material("team"),
                                                          game::kPlayerColors[j]) *
                                      light);
                CHECK(delta_e(a, b) > normal);
                CHECK(delta_e(simulate_deuteranopia(a), simulate_deuteranopia(b)) > deutan);
            }
        }
    };
    check_pairs(ambient + sunlight, 20.0f, 10.0f);
    check_pairs(ambient, 10.0f, 4.0f);
}

// A player who matches the wall behind them is worse than a grey one: they are
// camouflaged rather than merely anonymous.
TEST_CASE("no player colour disappears into the arena", "[player_color]") {
    float worst = 1e9f;
    for (const glm::vec3& player : game::kPlayerColors) {
        for (const glm::vec3& arena : kArenaColors) {
            worst = std::min(worst, delta_e(player, arena));
        }
    }
    CHECK(worst > 20.0f);
}
