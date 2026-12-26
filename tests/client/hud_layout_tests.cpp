#include "game/client/hud_layout.h"

#include <algorithm>
#include <array>
#include <cstddef>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "game/client/hud_settings.h"
#include "game/client/settings.h"
#include "game/client/touch.h"

namespace {

bool intersect(game::HudRect a, game::HudRect b) {
    return a.x < b.right() && a.right() > b.x && a.y < b.bottom() && a.bottom() > b.y;
}

bool intersect(game::HudRect rect, game::TouchCircle button) {
    const glm::vec2 nearest{std::clamp(button.center.x, rect.x, rect.right()),
                            std::clamp(button.center.y, rect.y, rect.bottom())};
    return glm::distance(nearest, button.center) < button.radius;
}

TEST_CASE("HUD stays within the safe area with objectives, map, armor and all eight slots",
          "[hud][layout]") {
    game::Settings prefs;
    prefs.minimap = true;
    prefs.minimap_size = 1.5f;
    prefs.hud.performance = true;
    // Exercise portrait/landscape rotations, a tablet and a 32:9 monitor.
    for (const glm::vec2 screen :
         {glm::vec2{360, 640}, glm::vec2{640, 360}, glm::vec2{390, 844}, glm::vec2{844, 390},
          glm::vec2{768, 1024}, glm::vec2{1024, 768}, glm::vec2{1280, 720}, glm::vec2{1920, 1080},
          glm::vec2{5120, 1440}}) {
        const float base = std::clamp(std::min(screen.x / 1280, screen.y / 720), 0.75f, 1.75f);
        const auto controls = game::touch_layout(screen);
        for (bool touch : {true, false}) {
            for (float scale : {0.75f, 1.0f, 1.5f}) {
                for (float delta : {-100.0f, 0.0f, 100.0f}) {
                    CAPTURE(screen.x, screen.y, touch, scale, delta);
                    prefs.hud.scale = scale;
                    prefs.hud.positions.fill({delta, delta});
                    prefs.hud.positions[static_cast<std::size_t>(game::HudElement::Equipment)] = {
                        -delta, -delta};
                    const auto hud = game::hud_layout(screen, base, prefs, touch);
                    const std::array rects{hud.vitals, hud.armor,  hud.equipment,  hud.streak,
                                           hud.reward, hud.hotbar, hud.objectives, hud.performance,
                                           hud.map,    hud.feed};
                    const float inset = std::max(0.0f, (screen.x - 2.2f * screen.y) / 2);
                    for (std::size_t i = 0; i < rects.size(); ++i) {
                        const auto& box = rects[i];
                        CAPTURE(i, box.x, box.y, box.w, box.h);
                        REQUIRE(box.w > 0.0f);
                        REQUIRE(box.h > 0.0f);
                        REQUIRE(box.x >= inset);
                        REQUIRE(box.right() <= screen.x - inset);
                        REQUIRE(box.y >= 0.0f);
                        REQUIRE(box.bottom() <= screen.y);
                        for (std::size_t other = 0; other < i; ++other) {
                            CAPTURE(other);
                            REQUIRE_FALSE(intersect(box, rects[other]));
                        }
                        if (touch) {
                            for (const auto& control : controls.buttons) {
                                CAPTURE(control.center.x, control.center.y, control.radius);
                                REQUIRE_FALSE(intersect(box, control));
                            }
                            REQUIRE_FALSE(intersect(box, game::TouchCircle{controls.stick_center,
                                                                           controls.stick_radius}));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("HUD offsets survive reload and resolve in the new display's coordinates",
          "[hud][layout]") {
    game::Settings prefs;
    prefs.hud.scale = 1.25f;
    prefs.hud.opacity = 0.6f;
    prefs.hud.performance = true;
    prefs.hud.positions.fill({55, -45});
    const auto saved = game::parse_settings(game::serialize_settings(prefs));
    CHECK(saved.hud == prefs.hud);
    const auto wide = game::hud_layout({1920, 1080}, 1.5f, saved, false, 3);
    const auto phone = game::hud_layout({390, 844}, 0.75f, saved, true, 3);
    const auto rotated = game::hud_layout({844, 390}, 0.75f, saved, true, 3);
    CHECK(wide.vitals.y > phone.vitals.y);
    CHECK(phone.vitals.y > rotated.vitals.y);
    CHECK(phone.stacked);
    CHECK_FALSE(rotated.stacked);
    CHECK(phone.map.y > phone.objectives.bottom());
    CHECK(rotated.map.right() < rotated.objectives.x);
    prefs.hud.minimal = true;
    const auto minimal = game::hud_layout({1280, 720}, 1.0f, prefs, false);
    CHECK(minimal.map.w == 0.0f);
    CHECK(minimal.hotbar.w == 0.0f);
    CHECK(minimal.vitals.w > 0.0f);
    CHECK(minimal.equipment.w > 0.0f);
    CHECK(minimal.objectives.w > 0.0f);
    prefs.hud.minimal = false;
    prefs.minimap = false;
    CHECK(game::hud_layout({1280, 720}, 1.0f, prefs, false).map.w == 0.0f);
    CHECK(game::hud_layout({0, 0}, 1.0f, prefs, false).score_scale == 0.0f);
}

}  // namespace
