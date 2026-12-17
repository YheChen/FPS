#include "game/client/settings.h"

#include <cstddef>
#include <string>

#include <catch2/catch_test_macros.hpp>

namespace {

using game::Action;
using game::Settings;

TEST_CASE("settings preserve every preference and binding across a save", "[settings]") {
    Settings s;
    s.sensitivity = 0.00346f;
    s.ads_multiplier = 0.81f;
    s.invert_y = true;
    s.fov_degrees = 83.0f;
    s.volume = 0.27f;
    s.effects_volume = 0.5f;
    s.name = "P = Q";
    s.last_ip = "wss://host:8080/game?room=1";
    s.crosshair_style = game::CrosshairStyle::Circle;
    s.crosshair_colour = game::CrosshairColour::Yellow;
    s.crosshair_size = 2.0f;
    s.colourblind = true;
    s.shadows = game::ShadowQuality::Low;
    s.bloom = false;
    s.fxaa = false;
    s.render_scale = 0.75f;
    s.bindings[static_cast<std::size_t>(Action::Fire)] = eng::Key::V;
    s.bindings[static_cast<std::size_t>(Action::Sprint)] = eng::MouseButton::X1;
    CHECK(game::parse_settings(game::serialize_settings(s)) == s);
}

TEST_CASE("settings clamp sliders and ignore unknown fields", "[settings]") {
    const Settings s = game::parse_settings(
        "sensitivity=-2\nads_multiplier=8\nunknown=4\nfov=300\nvolume=-0.2\n"
        "effects_volume=5\ncrosshair_size=0\nbind.unknown=P\nrender_scale=0.2");
    CHECK(s.sensitivity == 0.0002f);
    CHECK(s.ads_multiplier == 2.0f);
    CHECK(s.fov_degrees == 120.0f);
    CHECK(s.volume == 0.0f);
    CHECK(s.effects_volume == 1.0f);
    CHECK(s.crosshair_size == 0.5f);
    CHECK(s.render_scale == 0.5f);
    CHECK(s.bindings == Settings{}.bindings);
}

TEST_CASE("invalid values and reserved keys leave safe defaults", "[settings]") {
    CHECK(game::parse_settings("sensitivity=nan\nads_multiplier=inf\nfov=102abc\nvolume=\n"
                               "crosshair_style=16\ncrosshair_colour=-1\nshadows=3\nbloom=2\n"
                               "invert_y=yes\nbind.jump=Escape\nbind.forward=F1\n"
                               "last_ip=\nname=0123456789abcdefg\nno equals sign") == Settings{});
    Settings s;
    s.name = "x\nfov=50";
    s.last_ip = std::string(game::kAddressCapacity, 'x');
    CHECK(game::parse_settings(game::serialize_settings(s)) == Settings{});
}

TEST_CASE("the original five-line fps_settings.cfg still loads", "[settings]") {
    const auto s = game::parse_settings(
        "sensitivity=0.004\r\nfov=99\r\nvolume=0.4\r\nname=player one\r\nlast_ip=10.0.0.5\r\n");
    CHECK(s.sensitivity == 0.004f);
    CHECK(s.fov_degrees == 99.0f);
    CHECK(s.volume == 0.4f);
    CHECK(s.name == "player one");
    CHECK(s.last_ip == "10.0.0.5");
    CHECK(s.shadows == Settings{}.shadows);
    CHECK(s.bindings == Settings{}.bindings);
}

TEST_CASE("binding capture distinguishes presses from holds and reports conflicts", "[settings]") {
    Settings settings;
    for (std::size_t i = 0; i < game::kActionCount; ++i) {
        const auto action = static_cast<Action>(i);
        CHECK_FALSE(game::action_name(action).empty());
        CHECK_FALSE(game::binding_name(settings.bindings[i]).empty());
        CHECK_FALSE(settings.conflict(action));
    }
    eng::InputState input;
    input.apply_key(eng::Key::Escape, true);
    CHECK_FALSE(game::pressed_binding(input));
    input.begin_frame();
    input.apply_mouse_button(eng::MouseButton::Right, true);
    const auto binding = game::pressed_binding(input);
    REQUIRE(binding);
    settings.bindings[static_cast<std::size_t>(Action::Fire)] = *binding;
    CHECK(settings.conflict(Action::Fire) == Action::Aim);
    CHECK(settings.conflict(Action::Aim) == Action::Fire);
    CHECK(settings.pressed(input, Action::Fire));
    input.begin_frame();
    CHECK_FALSE(settings.pressed(input, Action::Fire));
    CHECK(settings.held(input, Action::Fire));
    input.apply_key(eng::Key::P, true);
    const auto key = game::pressed_binding(input);
    REQUIRE(key);
    settings.bindings[static_cast<std::size_t>(Action::Fire)] = *key;
    CHECK_FALSE(settings.conflict(Action::Aim));
    CHECK(settings.pressed(input, Action::Fire));
    input.apply_key(eng::Key::P, false);
    CHECK_FALSE(settings.held(input, Action::Fire));
}

}  // namespace
