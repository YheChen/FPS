#include <catch2/catch_test_macros.hpp>

#include <cstddef>

#include "engine/platform/input.h"
#include "game/client/hud_bindings.h"
#include "game/client/settings.h"

TEST_CASE("HUD hints follow live keyboard, mouse and controller remaps", "[hud][settings]") {
    game::Settings preferences;
    const game::HudBindings keys{preferences, false, false};
    const game::HudBindings pad{preferences, false, true};
    const game::HudBindings touch{preferences, true, false};
    CHECK(keys.use() == "E");
    CHECK(keys.skip() == "Space");
    CHECK(keys.menu() == "Esc");
    CHECK(keys.vote(0) == "1");

    preferences.bindings[static_cast<std::size_t>(game::Action::Use)] = eng::MouseButton::X2;
    preferences.bindings[static_cast<std::size_t>(game::Action::Jump)] = eng::Key::J;
    preferences.bindings[static_cast<std::size_t>(game::Action::Weapon1)] = eng::Key::Backspace;
    preferences.pad_bindings[static_cast<std::size_t>(game::PadAction::Interact)] =
        eng::PadButton::LB;
    preferences.pad_bindings[static_cast<std::size_t>(game::PadAction::Jump)] = eng::PadButton::X;
    preferences.pad_bindings[static_cast<std::size_t>(game::PadAction::Menu)] =
        eng::PadButton::Down;

    CHECK(keys.use() == "Mouse 5");
    CHECK(keys.skip() == "J");
    CHECK(keys.vote(0) == "Backspace");
    CHECK(keys.vote(1) == "2");
    CHECK(keys.vote(game::kWeaponActions.size()).empty());
    CHECK(pad.use() == "LB");
    CHECK(pad.skip() == "X");
    CHECK(pad.menu() == "D-pad Down");
    CHECK(touch.use() == "USE");
    CHECK(touch.skip() == "Tap");
    CHECK(touch.menu() == "Menu");
}
