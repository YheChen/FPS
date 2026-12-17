#include "game/client/ping.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {

using game::Callout;
using game::PingKind;

TEST_CASE("both default ping bindings catch quick taps and rebind independently", "[ping][input]") {
    eng::InputState input;
    game::PingWheel wheel;
    const game::Settings defaults;
    input.apply_mouse_button(eng::MouseButton::Middle, true);
    input.apply_mouse_button(eng::MouseButton::Middle, false);
    CHECK(wheel.update(game::read_ping_input(input, defaults), 0.0, true) == Callout::Auto);
    CHECK(wheel.captures_look());
    input.begin_frame();
    CHECK_FALSE(wheel.update(game::read_ping_input(input, defaults), 0.1, true));
    CHECK_FALSE(wheel.captures_look());

    input.apply_key(eng::Key::Z, true);
    CHECK_FALSE(wheel.update(game::read_ping_input(input, defaults), 1.0, true));
    REQUIRE(wheel.captures_look());
    input.begin_frame();
    input.apply_key(eng::Key::Z, false);
    input.apply_mouse_delta(200, 0);
    CHECK(wheel.update(game::read_ping_input(input, defaults), 1.2, true) == Callout::Auto);

    const auto custom = game::parse_settings("bind.ping=Mouse 5\nbind.ping_alt=P\n");
    CHECK(game::parse_settings(game::serialize_settings(custom)) == custom);
    input.begin_frame();
    input.apply_mouse_button(eng::MouseButton::Middle, true);
    input.apply_key(eng::Key::Z, true);
    CHECK_FALSE(game::read_ping_input(input, custom).pressed);
    input.apply_mouse_button(eng::MouseButton::X2, true);
    CHECK(custom.pressed(input, game::Action::Ping));
    input.apply_key(eng::Key::P, true);
    CHECK(custom.pressed(input, game::Action::PingAlt));
}

TEST_CASE("the ping wheel keeps the initial drag and captures look through release",
          "[ping][input]") {
    const auto check = [](glm::vec2 drag, Callout expected) {
        game::PingWheel wheel;
        CHECK_FALSE(wheel.update({true, true, drag}, 0.0, true));
        CHECK(wheel.captures_look());
        CHECK_FALSE(wheel.open());
        CHECK_FALSE(wheel.update({false, true, {}}, 0.25, true));
        CHECK(wheel.open());
        CHECK(wheel.selection() == expected);
        CHECK(wheel.update({false, false, {}}, 0.5, true) == expected);
        CHECK_FALSE(wheel.open());
        CHECK(wheel.captures_look());
        CHECK_FALSE(wheel.update({}, 0.6, true));
        CHECK_FALSE(wheel.captures_look());
    };
    check({1, -40}, Callout::Enemy);
    check({40, 8}, Callout::Defend);
    check({4, 40}, Callout::Help);
    check({-40, -1}, Callout::OnMyWay);
}

TEST_CASE("centering or losing gameplay control cancels the wheel until a fresh press",
          "[ping][input]") {
    game::PingWheel wheel;
    CHECK_FALSE(wheel.update({true, true, {40, 0}}, 0.0, true));
    CHECK_FALSE(wheel.update({false, true, {-37, 0}}, 0.3, true));
    CHECK(wheel.open());
    CHECK_FALSE(wheel.selection());
    CHECK_FALSE(wheel.update({}, 0.4, true));
    CHECK_FALSE(wheel.update({true, true, {0, -32}}, 1.0, true));
    CHECK_FALSE(wheel.update({false, true, {}}, 1.3, false));
    CHECK_FALSE(wheel.open());
    CHECK_FALSE(wheel.update({false, true, {}}, 1.4, true));
    CHECK_FALSE(wheel.captures_look());
    CHECK_FALSE(wheel.update({}, 1.5, true));
}

TEST_CASE("the server's ping kind sets lifetime independently of the player's words",
          "[ping][hud]") {
    game::PingMarkers markers;
    markers.add({1, Callout::Enemy, PingKind::Location, {1, 2, 3}});
    markers.add({1, Callout::Defend, PingKind::Enemy, {2, 3, 4}});
    CHECK(game::ping_label(Callout::Auto, PingKind::Enemy) == "Enemy here");
    CHECK(game::ping_label(Callout::Auto, PingKind::Pickup) == "Pickup here");
    CHECK(game::ping_label(Callout::Auto, PingKind::Objective) == "Objective here");
    CHECK(game::ping_label(Callout::Defend, PingKind::Enemy) == "Defend here");
    markers.advance(2.5);
    REQUIRE(markers.active().size() == 2);
    CHECK(markers.active().back().ping.position == glm::vec3{2, 3, 4});
    markers.advance(0.5);
    REQUIRE(markers.active().size() == 1);
    CHECK(markers.active().front().ping.callout == Callout::Enemy);
    markers.advance(5.0);
    CHECK(markers.active().empty());
}

TEST_CASE("delayed pings keep the live cap per sender and retire the soonest expiry",
          "[ping][hud]") {
    game::PingMarkers markers;
    markers.add({0, Callout::Auto, PingKind::Enemy, {}});
    markers.add({1, Callout::Auto, PingKind::Location, {}});
    markers.add({1, Callout::Auto, PingKind::Enemy, {}});
    markers.add({1, Callout::Help, PingKind::Location, {}});
    markers.advance(2.9);
    markers.add({1, Callout::OnMyWay, PingKind::Pickup, {}});
    REQUIRE(markers.active().size() == 4);
    CHECK(markers.active().front().ping.player == 0);
    markers.advance(0.2);
    REQUIRE(markers.active().size() == 3);
    CHECK(markers.active().back().ping.callout == Callout::OnMyWay);
}

TEST_CASE("ping arrows stay on the screen edge without mirroring behind the camera",
          "[ping][hud]") {
    const glm::vec2 screen{800, 600};
    CHECK_FALSE(game::ping_arrow({1, 1, 0, 1}, screen, 10));
    const auto right = game::ping_arrow({2, 0, 0, 1}, screen, 10);
    REQUIRE(right);
    CHECK(right->tip.x == Catch::Approx(790.0));
    CHECK(right->tip.y == Catch::Approx(300.0));
    const auto left = game::ping_arrow({-1, 0, 0, -2}, screen, 10);
    REQUIRE(left);
    CHECK(left->tip.x == Catch::Approx(10.0).margin(0.001));
    CHECK(left->tip.y == Catch::Approx(300.0));
    const auto behind = game::ping_arrow({0, 0, 0, -1}, screen, 10);
    REQUIRE(behind);
    CHECK(behind->tip.x == Catch::Approx(400.0));
    CHECK(behind->tip.y == Catch::Approx(590.0));
    const auto above = game::ping_arrow({0.5f, 2, 0, 0}, screen, 10);
    REQUIRE(above);
    CHECK(above->tip.y == Catch::Approx(10.0));
    CHECK(above->tip.x == Catch::Approx(400.0 + 290.0 / 3.0));
    CHECK_FALSE(game::ping_arrow({2, 0, 0, 1}, {}, 10));
}

}  // namespace
