#include "game/client/touch.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numbers>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "game/client/control_preferences.h"
#include "game/client/hud_layout.h"
#include "game/client/settings.h"
#include "game/client/surf_controls.h"
#include "game/shared/surf_run.h"
#include "game/shared/weapon.h"

namespace {

using Catch::Approx;
using eng::FingerPhase;
using game::Button;
using game::TouchButton;
using game::TouchKit;

struct Screen {
    glm::vec2 display{1800.0f, 1000.0f};
    eng::InputState input;
    game::TouchInput touch;

    game::ControlPreferences controls;
    game::Settings settings;
    Screen() {
        settings.toggle_aim = true;
        frame();
    }

    void finger(std::uint64_t id, FingerPhase phase, glm::vec2 pixels) {
        input.apply_finger({id, phase, pixels.x / display.x, pixels.y / display.y});
    }
    glm::vec2 center(TouchButton button) const {
        return touch.layout.buttons[static_cast<std::size_t>(button)].center;
    }
    void frame() {
        touch.update(input, display, 1.0f);
        input.begin_frame();
    }
    game::InputCommand tick(std::uint8_t slot = game::kRifleSlot) {
        game::InputCommand command;
        command.weapon_slot = slot;
        touch.apply(command);
        game::WeaponConfig gun;
        gun.melee = slot == game::kKnifeSlot;
        gun.ads_fov_scale = 0.75f;
        controls.apply(command, settings, gun);
        touch.aim = controls.aiming();
        return command;
    }
};

TEST_CASE("Surf touch shows movement, retry and menu with no weapon buttons", "[touch][surf]") {
    Screen screen;
    screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::Surf);
    const auto& layout = screen.touch.layout;
    REQUIRE(layout.stick_radius > 0.0f);
    for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
        const auto button = static_cast<TouchButton>(i);
        const bool visible = button == TouchButton::Menu || button == TouchButton::Use ||
                             button == TouchButton::Jump || button == TouchButton::Crouch;
        CHECK((layout.buttons[i].radius > 0.0f) == visible);
    }
    const auto retry = screen.center(TouchButton::Use);
    screen.finger(1, FingerPhase::Down, retry);
    screen.finger(1, FingerPhase::Up, retry);
    screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::Surf);
    CHECK(game::has_button(screen.tick(), Button::Use));
    CHECK_FALSE(game::has_button(screen.tick(), Button::Use));
}

TEST_CASE("timed Surf offers independent one-shot stage and restart taps", "[touch][surf]") {
    using game::SurfAction;
    Screen screen;
    game::SurfControls actions;
    const auto frame = [&] {
        screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::SurfCourse);
        screen.input.begin_frame();
    };
    frame();
    REQUIRE(screen.touch.timed_surf());
    const auto retry = screen.center(TouchButton::Reload);
    const auto restart = screen.center(TouchButton::Use);
    CHECK(glm::distance(retry, restart) > 0.13f * screen.display.y);

    screen.finger(1, FingerPhase::Down, retry);
    frame();
    CHECK(actions.consume(screen.tick(), true) == SurfAction::Retry);
    CHECK(actions.consume(screen.tick(), true) == SurfAction::None);
    screen.finger(1, FingerPhase::Up, retry);
    screen.finger(2, FingerPhase::Down, restart);
    screen.finger(2, FingerPhase::Up, restart);
    frame();
    frame();  // Still waiting for a simulation tick.
    CHECK(actions.consume(screen.tick(), true) == SurfAction::Restart);
    CHECK(actions.consume(screen.tick(), true) == SurfAction::None);

    screen.finger(3, FingerPhase::Down, retry);
    frame();
    screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::Surf);
    CHECK_FALSE(screen.touch.timed_surf());
    CHECK_FALSE(game::has_button(screen.tick(), Button::Reload));
}

TEST_CASE("Surf ghost toggles once per tap without requesting a restart", "[input][touch][surf]") {
    Screen screen;
    game::SurfControls actions;
    const auto frame = [&] {
        screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::SurfCourse);
        actions.update(screen.settings, screen.input, true, false);
        screen.input.begin_frame();
    };
    frame();
    const auto ghost = screen.center(TouchButton::Grenade);
    screen.finger(1, FingerPhase::Down, ghost);
    frame();
    const auto command = screen.tick();
    CHECK(actions.toggle_ghost(command));
    CHECK(actions.consume(command, true) == game::SurfAction::None);
    CHECK_FALSE(actions.toggle_ghost(screen.tick()));
    screen.finger(1, FingerPhase::Up, ghost);
    frame();
    CHECK_FALSE(actions.toggle_ghost(screen.tick()));

    screen.input.apply_key(eng::Key::G, true);
    screen.input.apply_key(eng::Key::G, false);
    frame();
    frame();
    CHECK(actions.toggle_ghost(screen.tick()));
    CHECK_FALSE(actions.toggle_ghost(screen.tick()));
}

TEST_CASE("Surf keyboard taps survive between ticks and clear on pause", "[input][surf]") {
    using game::SurfAction;
    game::SurfControls actions;
    auto settings = game::parse_settings("bind.reload=P");
    eng::InputState input;
    const auto tap = [&](eng::Key key) {
        input.apply_key(key, true);
        input.apply_key(key, false);
        actions.update(settings, input, true, false);
        input.begin_frame();
    };
    tap(eng::Key::P);
    actions.update(settings, input, true, false);
    CHECK(actions.consume({}, true) == SurfAction::Retry);
    CHECK(actions.consume({}, true) == SurfAction::None);
    tap(eng::Key::P);
    CHECK(actions.consume({}, false) == SurfAction::None);
    tap(eng::Key::P);
    tap(eng::Key::E);
    CHECK(actions.consume({}, true) == SurfAction::Restart);
    tap(eng::Key::E);
    actions.update(settings, input, false, false);
    CHECK(actions.consume({}, true) == SurfAction::None);

    settings.bindings[static_cast<std::size_t>(game::Action::Use)] = eng::MouseButton::Left;
    input.apply_mouse_button(eng::MouseButton::Left, true);
    actions.update(settings, input, true, false);
    CHECK(actions.consume({}, true) == SurfAction::None);
    actions.update(settings, input, true, true);
    CHECK(actions.consume({}, true) == SurfAction::Restart);
}

TEST_CASE("touch targets stay inside the display and never overlap", "[touch]") {
    for (const glm::vec2 size :
         {glm::vec2{640, 360}, glm::vec2{844, 390}, glm::vec2{1024, 768}, glm::vec2{360, 640}}) {
        const auto layout = game::touch_layout(size);
        for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
            const auto& circle = layout.buttons[i];
            CHECK(circle.radius > 0.0f);
            CHECK(circle.center.x >= circle.radius);
            CHECK(circle.center.y >= circle.radius);
            CHECK(circle.center.x + circle.radius <= size.x);
            CHECK(circle.center.y + circle.radius <= size.y);
            for (std::size_t j = 0; j < i; ++j) {
                const auto& other = layout.buttons[j];
                CHECK(glm::distance(circle.center, other.center) > circle.radius + other.radius);
            }
        }
    }
}

TEST_CASE("the minimap clears touch targets, objective strips and a full kill feed",
          "[touch][minimap]") {
    for (const glm::vec2 display :
         {glm::vec2{320, 568}, glm::vec2{360, 640}, glm::vec2{390, 844}, glm::vec2{480, 320},
          glm::vec2{640, 360}, glm::vec2{844, 390}, glm::vec2{768, 1024}, glm::vec2{1024, 768},
          glm::vec2{1280, 720}, glm::vec2{1920, 1080}, glm::vec2{3840, 2160}}) {
        const float scale = std::clamp(std::min(display.x / 1280, display.y / 720), 0.75f, 1.75f);
        for (const bool touch : {false, true}) {
            for (const float size : {0.75f, 1.0f, 1.5f}) {
                CAPTURE(display.x, display.y, touch, size);
                game::Settings settings;
                settings.minimap_size = size;
                const auto hud = game::hud_layout(display, scale, settings, touch);
                REQUIRE(hud.map.w > 0.0f);
                const glm::vec2 lo{hud.map.x, hud.map.y};
                const glm::vec2 hi{hud.map.right(), hud.map.bottom()};
                CHECK(lo.x >= 0.0f);
                CHECK(lo.y >= 0.0f);
                CHECK(hi.x < display.x * 0.5f);
                CHECK(hi.y < hud.armor.y);
                CHECK((hi.x < hud.objectives.x || lo.y > hud.objectives.bottom()));
                CHECK(hi.x < hud.feed.x);
                if (!touch)
                    continue;
                const auto separate = [&](glm::vec2 center, float radius) {
                    return glm::distance(center, glm::clamp(center, lo, hi)) > radius;
                };
                for (const auto kit : {TouchKit::Standard, TouchKit::Chamber, TouchKit::Shop,
                                       TouchKit::GunGame, TouchKit::Survivor, TouchKit::Infected}) {
                    const auto controls = game::touch_layout(display, kit);
                    for (const auto& button : controls.buttons) {
                        if (button.radius > 0.0f)
                            CHECK(separate(button.center, button.radius));
                    }
                    if (controls.stick_radius > 0.0f)
                        CHECK(separate(controls.stick_center, controls.stick_radius));
                }
            }
        }
    }
}

TEST_CASE("map size scales independently of the touch layout and skips empty windows",
          "[touch][minimap]") {
    const glm::vec2 screen{1280.0f, 720.0f};
    for (const bool touch : {false, true}) {
        game::Settings settings;
        const auto diameter = [&](float size) {
            settings.minimap_size = size;
            return game::hud_layout(screen, 1.0f, settings, touch).map.w;
        };
        const float normal = diameter(1.0f);
        CHECK(diameter(0.75f) < normal);
        CHECK(normal < diameter(1.5f));
        CHECK(game::hud_layout({0, 720}, 1.0f, settings, touch).map.w == 0.0f);
        CHECK(game::hud_layout({1280, 0}, 1.0f, settings, touch).map.w == 0.0f);
        // On tiny displays the compact score leaves a corner for the map.
        CHECK(game::hud_layout({320, 240}, 0.75f, settings, touch).map.w > 0.0f);
    }
}

TEST_CASE("the Survival shop keeps menu access and drops combat fingers", "[touch][survival]") {
    Screen screen;
    screen.finger(1, FingerPhase::Down, screen.center(TouchButton::Fire));
    screen.frame();
    CHECK(has_button(screen.tick(), Button::Fire));
    screen.finger(2, FingerPhase::Down, screen.center(TouchButton::Aim));
    screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::Shop);
    CHECK(screen.tick().buttons == 0);
    screen.input.begin_frame();
    screen.finger(3, FingerPhase::Down, screen.center(TouchButton::Menu));
    screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::Shop);
    CHECK(screen.touch.menu);
    screen.input.begin_frame();
    screen.frame();
    CHECK_FALSE(screen.touch.menu);
    CHECK(screen.tick().buttons == 0);
}

TEST_CASE("touch stick rejects jitter and clamps diagonals radially", "[touch]") {
    CHECK(game::touch_stick({4, 6}, 100) == glm::vec2{});
    CHECK(game::touch_stick({10, 0}, 0) == glm::vec2{});
    CHECK(game::touch_stick({0, -50}, 100).y == Approx(-0.5f));
    const auto far = game::touch_stick({120, 160}, 100);
    CHECK(far.x == Approx(0.6f));
    CHECK(far.y == Approx(0.8f));
}

TEST_CASE("touch drag turns by displacement at the selected sensitivity", "[touch]") {
    constexpr float pi = std::numbers::pi_v<float>;
    const auto turn = game::touch_drag({200, -100}, 400, 1.0f);
    CHECK(turn.x == Approx(pi / 2.0f));
    CHECK(turn.y == Approx(pi / 4.0f));
    CHECK(game::touch_drag({400, -200}, 800, 1.0f) == turn);
    CHECK(game::touch_drag({100, -50}, 400, 2.0f) == turn);
    CHECK(game::touch_drag({100, -50}, 0, 2.0f) == glm::vec2{});
}

TEST_CASE("a floating stick sprints past 90 percent and permits a crouch slide", "[touch]") {
    Screen screen;
    const glm::vec2 origin{320, 750};
    screen.finger(0, FingerPhase::Down, origin);
    screen.frame();
    REQUIRE(screen.touch.moving);
    CHECK(screen.touch.stick_origin == origin);
    CHECK(screen.tick().buttons == 0);
    const float radius = screen.touch.layout.stick_radius;
    screen.finger(0, FingerPhase::Motion, origin - glm::vec2{0, radius * 0.9f});
    screen.frame();
    const auto walk = screen.tick();
    CHECK(has_button(walk, Button::Forward));
    CHECK_FALSE(has_button(walk, Button::Sprint));
    screen.finger(0, FingerPhase::Motion, origin + glm::vec2{110, -110});
    screen.frame();
    const auto run = screen.tick();
    CHECK(has_button(run, Button::Forward));
    CHECK(has_button(run, Button::Right));
    CHECK(has_button(run, Button::Sprint));
    screen.finger(1, FingerPhase::Down, screen.center(TouchButton::Crouch));
    screen.frame();
    CHECK(has_button(screen.tick(), Button::Crouch));
    screen.finger(0, FingerPhase::Up, origin);
    screen.frame();
    CHECK_FALSE(screen.touch.moving);
    CHECK_FALSE(screen.touch.sprint);
    CHECK_FALSE(has_button(screen.tick(), Button::Forward));
}

TEST_CASE("moving, firing and dragging keep independent finger ownership", "[touch]") {
    Screen screen;
    const auto fire = screen.center(TouchButton::Fire);
    screen.finger(5, FingerPhase::Down, {220, 650});
    screen.finger(6, FingerPhase::Down, fire);
    screen.finger(7, FingerPhase::Down, {950, 400});
    screen.finger(5, FingerPhase::Motion, {120, 650});
    screen.finger(6, FingerPhase::Motion, fire + glm::vec2{-100, -50});
    screen.finger(7, FingerPhase::Motion, {850, 400});
    screen.frame();
    const auto command = screen.tick();
    CHECK(has_button(command, Button::Fire));
    CHECK(has_button(command, Button::Left));
    CHECK(screen.touch.look.x == Approx(glm::radians(-36.0f)));
    CHECK(screen.touch.look.y == Approx(glm::radians(9.0f)));
    screen.frame();
    CHECK(screen.touch.look == glm::vec2{});
    CHECK(has_button(screen.tick(), Button::Fire));
    screen.finger(6, FingerPhase::Up, screen.center(TouchButton::Reload));
    screen.finger(7, FingerPhase::Up, {850, 400});
    screen.frame();
    const auto released = screen.tick();
    CHECK_FALSE(has_button(released, Button::Fire));
    CHECK_FALSE(has_button(released, Button::Reload));
    CHECK(has_button(released, Button::Left));
}

TEST_CASE("touch taps survive frames without ticks and merge with existing buttons", "[touch]") {
    Screen screen;
    for (auto control :
         {TouchButton::Jump, TouchButton::Reload, TouchButton::Streak, TouchButton::Fire}) {
        screen.finger(1, FingerPhase::Down, screen.center(control));
        screen.finger(1, FingerPhase::Up, screen.center(control));
    }
    screen.frame();
    screen.frame();
    game::InputCommand command;
    set_button(command, Button::Back, true);
    screen.touch.apply(command);
    CHECK(has_button(command, Button::Back));
    CHECK(has_button(command, Button::Fire));
    CHECK(has_button(command, Button::Jump));
    CHECK(has_button(command, Button::Reload));
    CHECK(has_button(command, Button::Streak));
    CHECK(screen.tick().buttons == 0);
}

TEST_CASE("touch aim toggles, menu and cycle pulse, scores and use stay held", "[touch]") {
    Screen screen;
    const auto aim = screen.center(TouchButton::Aim);
    screen.finger(1, FingerPhase::Down, aim);
    screen.finger(1, FingerPhase::Up, aim);
    screen.finger(2, FingerPhase::Down, screen.center(TouchButton::Menu));
    screen.finger(3, FingerPhase::Down, screen.center(TouchButton::Cycle));
    screen.finger(4, FingerPhase::Down, screen.center(TouchButton::Scoreboard));
    screen.finger(5, FingerPhase::Down, screen.center(TouchButton::Use));
    screen.finger(6, FingerPhase::Down, screen.center(TouchButton::Grenade));
    screen.frame();
    CHECK(screen.touch.cycle);
    CHECK(screen.touch.menu);
    CHECK(screen.touch.scoreboard);
    CHECK(has_button(screen.tick(), Button::Aim));
    CHECK(screen.touch.aim);
    screen.frame();
    CHECK_FALSE(screen.touch.cycle);
    CHECK_FALSE(screen.touch.menu);
    CHECK(screen.touch.scoreboard);
    const auto held = screen.tick();
    CHECK(has_button(held, Button::Use));
    CHECK(has_button(held, Button::Grenade));
    CHECK(has_button(held, Button::Aim));
    screen.finger(1, FingerPhase::Down, aim);
    screen.finger(4, FingerPhase::Up, screen.center(TouchButton::Scoreboard));
    screen.finger(5, FingerPhase::Up, screen.center(TouchButton::Use));
    screen.finger(6, FingerPhase::Up, screen.center(TouchButton::Grenade));
    screen.frame();
    CHECK_FALSE(screen.touch.scoreboard);
    CHECK(screen.tick().buttons == 0);
    CHECK_FALSE(screen.touch.aim);
}

TEST_CASE("touch can hold aim and latch crouch independently", "[touch][controls]") {
    Screen screen;
    screen.settings.toggle_aim = false;
    screen.settings.toggle_crouch = true;
    const auto aim = screen.center(TouchButton::Aim);
    const auto crouch = screen.center(TouchButton::Crouch);
    screen.finger(1, FingerPhase::Down, aim);
    screen.finger(2, FingerPhase::Down, crouch);
    screen.frame();
    const auto both = screen.tick();
    CHECK(has_button(both, Button::Aim));
    CHECK(has_button(both, Button::Crouch));
    screen.finger(1, FingerPhase::Up, aim);
    screen.finger(2, FingerPhase::Up, crouch);
    screen.frame();
    const auto released = screen.tick();
    CHECK_FALSE(has_button(released, Button::Aim));
    CHECK(has_button(released, Button::Crouch));
}

TEST_CASE("a knife replaces touch aim with a tap or hold to stab", "[touch]") {
    Screen screen;
    const auto aim = screen.center(TouchButton::Aim);
    screen.finger(1, FingerPhase::Down, aim);
    screen.frame();
    REQUIRE(has_button(screen.tick(), Button::Aim));
    CHECK_FALSE(has_button(screen.tick(game::kKnifeSlot), Button::Aim));
    CHECK_FALSE(screen.touch.aim);
    screen.finger(1, FingerPhase::Up, aim);
    screen.finger(2, FingerPhase::Down, aim);
    screen.finger(2, FingerPhase::Up, aim);
    screen.frame();
    screen.frame();
    CHECK(has_button(screen.tick(game::kKnifeSlot), Button::Aim));
    CHECK_FALSE(has_button(screen.tick(game::kKnifeSlot), Button::Aim));

    screen.finger(3, FingerPhase::Down, aim);
    screen.frame();
    CHECK(has_button(screen.tick(game::kKnifeSlot), Button::Aim));
    screen.finger(3, FingerPhase::Motion, aim + glm::vec2{100, 0});
    screen.frame();
    CHECK(screen.touch.look.x > 0.0f);
    CHECK(has_button(screen.tick(game::kKnifeSlot), Button::Aim));
    screen.finger(3, FingerPhase::Up, aim);
    screen.frame();
    CHECK_FALSE(has_button(screen.tick(game::kKnifeSlot), Button::Aim));
    CHECK_FALSE(has_button(screen.tick(), Button::Aim));
}

TEST_CASE("touch cancellation and rotation cannot strand a held action", "[touch]") {
    Screen screen;
    screen.finger(1, FingerPhase::Down, screen.center(TouchButton::Fire));
    screen.finger(2, FingerPhase::Down, screen.center(TouchButton::Jump));
    screen.finger(2, FingerPhase::Cancel, {});
    screen.frame();
    const auto command = screen.tick();
    CHECK_FALSE(has_button(command, Button::Jump));
    CHECK(has_button(command, Button::Fire));
    screen.finger(3, FingerPhase::Down, screen.center(TouchButton::Grenade));
    screen.frame();
    SECTION("focus loss") {
        screen.finger(0, FingerPhase::CancelAll, {});
    }
    SECTION("rotation") {
        screen.display = {1000, 1800};
    }
    screen.finger(1, FingerPhase::Motion, {400, 200});
    screen.frame();
    CHECK(screen.touch.look == glm::vec2{});
    CHECK(screen.tick().buttons == 0);
}

TEST_CASE("choosing a class by touch cannot activate a streak at spawn", "[touch][class]") {
    Screen screen;
    const auto button = screen.center(TouchButton::Streak);
    screen.finger(1, FingerPhase::Down, button);
    screen.touch.update(screen.input, screen.display, 1.0f, true);
    CHECK(screen.touch.next_class);
    screen.input.begin_frame();
    screen.frame();
    CHECK_FALSE(screen.touch.next_class);
    CHECK_FALSE(has_button(screen.tick(), Button::Streak));
}

TEST_CASE("Gun Game frees unused touch buttons and restores them on rotation", "[touch][modes]") {
    Screen screen;
    const auto grenade = screen.center(TouchButton::Grenade);
    screen.finger(1, FingerPhase::Down, grenade);
    screen.touch.update(screen.input, screen.display, 1.0f, false, TouchKit::GunGame);
    for (const auto button : {TouchButton::Streak, TouchButton::Cycle, TouchButton::Grenade})
        CHECK(screen.touch.layout.buttons[static_cast<std::size_t>(button)].radius == 0.0f);
    CHECK_FALSE(has_button(screen.tick(), Button::Grenade));
    screen.input.begin_frame();
    screen.finger(2, FingerPhase::Down, grenade);
    screen.frame();
    CHECK(has_button(screen.tick(), Button::Grenade));
}

TEST_CASE("party touch controls follow the role and preserve the Chamber weapon switch",
          "[touch][modes]") {
    Screen screen;
    const auto has = [&](TouchButton button) {
        return screen.touch.layout.buttons[static_cast<std::size_t>(button)].radius > 0;
    };
    const auto survivor = game::touch_kit(game::MatchMode::Infected, game::Team::A, false);
    const auto infected = game::touch_kit(game::MatchMode::Infected, game::Team::B, false);
    const auto chamber = game::touch_kit(game::MatchMode::Oitc, game::Team::B, false);
    screen.touch.update(screen.input, screen.display, 1.0f, true, survivor);
    CHECK(has(TouchButton::Streak));  // Warmup class change.
    screen.finger(1, FingerPhase::Down, screen.center(TouchButton::Grenade));
    screen.touch.update(screen.input, screen.display, 1.0f, false, survivor);
    CHECK(has_button(screen.tick(), Button::Grenade));
    CHECK_FALSE(has(TouchButton::Streak));
    screen.input.begin_frame();
    screen.touch.update(screen.input, screen.display, 1.0f, false, infected);
    for (const auto button :
         {TouchButton::Reload, TouchButton::Cycle, TouchButton::Grenade, TouchButton::Streak})
        CHECK_FALSE(has(button));
    CHECK(has(TouchButton::Aim));  // Stab.
    CHECK(has(TouchButton::Fire));
    CHECK_FALSE(has_button(screen.tick(), Button::Grenade));
    screen.touch.update(screen.input, screen.display, 1.0f, false, chamber);
    CHECK(has(TouchButton::Aim));
    CHECK(has(TouchButton::Cycle));
    CHECK_FALSE(has(TouchButton::Reload));
    CHECK_FALSE(has(TouchButton::Grenade));
    CHECK_FALSE(has(TouchButton::Streak));
    screen.finger(2, FingerPhase::Down, screen.center(TouchButton::Cycle));
    screen.touch.update(screen.input, screen.display, 1.0f, false, chamber);
    CHECK(screen.touch.cycle);
}

}  // namespace
