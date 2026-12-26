#include "game/client/control_preferences.h"

#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "engine/platform/input.h"
#include "game/client/gamepad.h"
#include "game/client/hotbar.h"
#include "game/client/settings.h"
#include "game/client/weapon_controls.h"
#include "game/shared/attachments.h"
#include "game/shared/input_command.h"
#include "game/shared/weapon.h"

namespace {

using game::Button;
using game::InputCommand;

struct Controls {
    eng::InputState input;
    game::Settings settings;
    game::WeaponButtons keyboard;
    game::GamepadInput pad;
    game::ControlPreferences controls;
    game::WeaponConfig rifle;

    Controls() { rifle.ads_fov_scale = 0.75f; }

    void frame() {
        keyboard.update(settings, input, true);
        pad.update(input, settings, 0.01f);
        input.begin_frame();
    }

    InputCommand tick(bool knife = false) {
        InputCommand command;
        keyboard.apply(command);
        pad.apply(command);
        game::WeaponConfig weapon = rifle;
        weapon.melee = knife;
        command.weapon_slot = knife ? game::kKnifeSlot : game::kRifleSlot;
        controls.apply(command, settings, weapon);
        return command;
    }
};

TEST_CASE("Remapped aim and crouch latch independently on short presses", "[controls]") {
    for (bool toggle_aim : {true, false}) {
        for (bool toggle_crouch : {true, false}) {
            Controls c;
            c.settings.toggle_aim = toggle_aim;
            c.settings.toggle_crouch = toggle_crouch;
            c.settings.bindings[static_cast<std::size_t>(game::Action::Aim)] = eng::Key::P;
            c.settings.bindings[static_cast<std::size_t>(game::Action::Crouch)] =
                eng::MouseButton::X1;
            c.input.apply_key(eng::Key::P, true);
            c.input.apply_key(eng::Key::P, false);
            c.input.apply_mouse_button(eng::MouseButton::X1, true);
            c.input.apply_mouse_button(eng::MouseButton::X1, false);
            c.frame();
            c.frame();  // No fixed tick in either frame.
            const auto pressed = c.tick();
            CHECK(has_button(pressed, Button::Aim));
            CHECK(has_button(pressed, Button::Crouch));
            const auto released = c.tick();
            CHECK(has_button(released, Button::Aim) == toggle_aim);
            CHECK(has_button(released, Button::Crouch) == toggle_crouch);
            c.input.apply_key(eng::Key::P, true);
            c.frame();
            CHECK(has_button(c.tick(), Button::Aim) == !toggle_aim);
            CHECK(has_button(c.tick(), Button::Aim) == !toggle_aim);
            CHECK(has_button(c.tick(), Button::Crouch) == toggle_crouch);
        }
    }
}

TEST_CASE("Resetting on death, menu capture or focus loss requires a fresh press", "[controls]") {
    Controls c;
    c.settings.toggle_aim = c.settings.toggle_crouch = true;
    c.settings.pad_bindings[static_cast<std::size_t>(game::PadAction::Aim)] = eng::PadButton::RB;
    c.input.apply_gamepad(true);
    c.input.apply_button(eng::PadButton::RB, true);
    c.input.apply_key(eng::Key::LeftControl, true);
    c.frame();
    const auto held = c.tick();
    REQUIRE(has_button(held, Button::Aim));
    REQUIRE(has_button(held, Button::Crouch));

    SECTION("new life") {
        c.controls.reset();
    }
    SECTION("remapping in the menu") {
        c.controls.reset(c.settings, c.input);
        c.frame();
    }
    SECTION("lost focus") {
        c.input.apply_focus(false);
        c.controls.reset(c.settings, c.input);
        c.input.apply_focus(true);
        c.frame();
    }
    const auto resumed = c.tick();
    CHECK_FALSE(has_button(resumed, Button::Aim));
    CHECK_FALSE(has_button(resumed, Button::Crouch));
    c.input.apply_button(eng::PadButton::RB, false);
    c.input.apply_key(eng::Key::LeftControl, false);
    c.frame();
    c.tick();
    c.input.apply_key(eng::Key::LeftControl, true);
    c.input.apply_gamepad(true);
    c.input.apply_button(eng::PadButton::RB, true);
    c.frame();
    const auto fresh = c.tick();
    CHECK(has_button(fresh, Button::Aim));
    CHECK(has_button(fresh, Button::Crouch));
}

TEST_CASE("A knife has a held heavy stab and never inherits a gun's toggled aim", "[controls]") {
    Controls c;
    c.settings.toggle_aim = true;
    c.input.apply_mouse_button(eng::MouseButton::Right, true);
    c.frame();
    REQUIRE(has_button(c.tick(), Button::Aim));
    CHECK_FALSE(has_button(c.tick(true), Button::Aim));
    CHECK_FALSE(c.controls.aiming());
    c.input.apply_mouse_button(eng::MouseButton::Right, false);
    c.frame();
    CHECK_FALSE(has_button(c.tick(true), Button::Aim));
    c.input.apply_mouse_button(eng::MouseButton::Right, true);
    c.frame();
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons);
    auto& knife = arsenal.weapons[game::kKnifeSlot];
    knife.melee = true;
    game::Loadout loadout;
    loadout.slot = game::kKnifeSlot;
    const auto command = c.tick(true);
    const auto stab =
        game::update_loadout(loadout, arsenal, command.weapon_slot, false, false, 1.0f / 60.0f,
                             game::wants_secondary(command, knife, true));
    CHECK(stab.fired);
    CHECK(stab.stab);
    CHECK_FALSE(c.controls.aiming());
    c.input.apply_mouse_button(eng::MouseButton::Right, false);
    c.frame();
    CHECK_FALSE(has_button(c.tick(true), Button::Aim));
    CHECK_FALSE(has_button(c.tick(), Button::Aim));
}

TEST_CASE("Automatic sprint yields to sights and crouch; scoped sensitivity follows the optic",
          "[controls]") {
    Controls c;
    c.settings.auto_sprint = true;
    c.settings.scoped_multiplier = 0.6f;
    c.settings.ads_multiplier = 0.9f;
    game::Attachments parts;
    parts.optic = game::Attachment::Scope2x;
    const auto fitted = game::fitted_weapon(c.rifle, game::kRifleSlot, parts);
    CHECK(game::aim_multiplier(c.settings, c.rifle) == 0.9f);
    CHECK(game::aim_multiplier(c.settings, fitted) == 0.6f);
    const auto sprinting = [&](Button button) {
        InputCommand command;
        set_button(command, Button::Forward, true);
        set_button(command, button, true);
        c.controls.apply(command, c.settings, c.rifle);
        return has_button(command, Button::Sprint);
    };
    CHECK(sprinting(Button::Forward));
    CHECK_FALSE(sprinting(Button::Aim));
    CHECK_FALSE(sprinting(Button::Back));
    CHECK_FALSE(sprinting(Button::Crouch));
    c.settings.auto_sprint = false;
    CHECK_FALSE(sprinting(Button::Forward));
    CHECK(sprinting(Button::Sprint));
}

TEST_CASE("Empty magazines respect ownership, pending switches and reloads", "[controls]") {
    game::Arsenal arsenal;
    arsenal.weapons.resize(game::kMaxWeapons);
    arsenal.weapons[game::kKnifeSlot].melee = true;
    game::Loadout loadout;
    game::reset_loadout(loadout, arsenal);
    const game::Hotbar old_bar(loadout.owned);
    const auto next = [&] {
        return game::next_loaded_weapon(loadout, arsenal, old_bar, loadout.slot);
    };
    CHECK(next() == game::kRifleSlot);
    loadout.weapons[game::kRifleSlot].ammo = 0;
    CHECK(next() == game::kPistolSlot);
    CHECK(game::next_loaded_weapon(loadout, arsenal, old_bar, game::kShotgunSlot) ==
          game::kShotgunSlot);
    loadout.weapons[game::kPistolSlot].ammo = 0;
    CHECK(next() == game::kSmgSlot);
    loadout.owned = static_cast<std::uint8_t>((1u << game::kRifleSlot) | (1u << game::kKnifeSlot));
    CHECK(next() == game::kKnifeSlot);
    loadout.weapons[game::kRifleSlot].reload_remaining_seconds = 0.2f;
    CHECK(next() == game::kRifleSlot);
    loadout.weapons[game::kRifleSlot].reload_remaining_seconds = 0;
    loadout.owned = 1u << game::kRifleSlot;
    CHECK(next() == game::kRifleSlot);
    for (unsigned mask = 1; mask < 256; mask += 2) {
        loadout.owned = static_cast<std::uint8_t>(mask);
        CHECK(game::owns_weapon(loadout.owned, next()));
    }
}

}  // namespace
