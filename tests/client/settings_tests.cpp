#include "game/client/settings.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "game/client/class_ui.h"
#include "game/client/hotbar.h"
#include "game/client/weapon_controls.h"
#include "game/shared/attachments.h"
#include "game/shared/protocol.h"

namespace {

using game::Action;
using game::PadAction;
using game::Quality;
using game::Settings;

TEST_CASE("all eight weapons and the Search shop have distinct usable controls", "[settings]") {
    using game::BuyItem;
    const auto defaults = game::parse_settings("bind.smoke=6\nbind.flash=7");
    CHECK(defaults == Settings{});
    eng::InputState input;
    constexpr std::array purchases{BuyItem::Rifle,  BuyItem::Smg,   BuyItem::Shotgun,
                                   BuyItem::Sniper, BuyItem::Armor, BuyItem::Pistol,
                                   BuyItem::Lmg,    BuyItem::None};
    for (std::size_t i = 0; i < game::kWeaponActions.size(); ++i) {
        input.begin_frame();
        input.apply_key(static_cast<eng::Key>(static_cast<std::size_t>(eng::Key::Num1) + i), true);
        CHECK(defaults.pressed(input, game::kWeaponActions[i]));
        CHECK(game::requested_purchase(defaults, input) == purchases[i]);
    }
    input.begin_frame();
    input.apply_key(eng::Key::Num9, true);
    CHECK(game::requested_purchase(defaults, input) == BuyItem::Smoke);
    input.begin_frame();
    input.apply_key(eng::Key::Num0, true);
    CHECK(game::requested_purchase(defaults, input) == BuyItem::Flash);
    const auto custom = game::parse_settings("bind.smoke=P\nbind.flash=7");
    input.begin_frame();
    input.apply_key(eng::Key::P, true);
    CHECK(game::requested_purchase(custom, input) == BuyItem::Smoke);
    const auto remapped = game::parse_settings("bind.weapon6=9\nbind.smoke=6");
    CHECK(game::parse_settings(game::serialize_settings(remapped)) == remapped);
    CHECK_FALSE(remapped.conflict(Action::Weapon6));
}

TEST_CASE("a quick click on both mouse buttons survives until one gameplay tick",
          "[settings][weapon]") {
    const Settings settings;
    eng::InputState input;
    game::WeaponButtons buttons;
    input.apply_mouse_button(eng::MouseButton::Right, true);
    buttons.update(settings, input, true);
    input.begin_frame();
    input.apply_mouse_button(eng::MouseButton::Left, true);
    input.apply_mouse_button(eng::MouseButton::Left, false);
    input.apply_mouse_button(eng::MouseButton::Right, false);
    buttons.update(settings, input, true);
    input.begin_frame();
    buttons.update(settings, input, true);
    game::InputCommand tapped;
    buttons.apply(tapped);
    CHECK(game::has_button(tapped, game::Button::Aim));
    CHECK(game::has_button(tapped, game::Button::Fire));
    game::InputCommand released;
    buttons.apply(released);
    CHECK(released.buttons == 0);
    // Losing pointer lock discards both queued and held clicks.
    input.apply_mouse_button(eng::MouseButton::Right, true);
    buttons.update(settings, input, true);
    buttons.update(settings, input, false);
    buttons.apply(released);
    CHECK(released.buttons == 0);
}

TEST_CASE("a wall purchase keeps a short Use press for exactly one tick", "[zombies][client]") {
    const Settings settings;
    eng::InputState input;
    game::WeaponButtons buttons;
    input.apply_key(eng::Key::E, true);
    input.apply_key(eng::Key::E, false);
    buttons.update(settings, input, true);
    input.begin_frame();
    buttons.update(settings, input, true);
    game::InputCommand command;
    buttons.apply(command);
    CHECK(game::has_button(command, game::Button::Use));
    command = {};
    buttons.apply(command);
    CHECK_FALSE(game::has_button(command, game::Button::Use));
}

TEST_CASE("hotbar preserves the primary, secondary and knife positions when a role is missing",
          "[settings][hotbar]") {
    const game::PlayerClass custom{game::kSniperSlot, game::kRocketSlot};
    const game::Hotbar bar{0xff, custom};
    constexpr std::array expected{game::kSniperSlot, game::kRocketSlot, game::kKnifeSlot,
                                  game::kRifleSlot,  game::kSmgSlot,    game::kShotgunSlot,
                                  game::kLmgSlot,    game::kPistolSlot};
    for (std::size_t i = 0; i < expected.size(); ++i)
        CHECK(bar.weapon(i) == expected[i]);
    CHECK_FALSE(bar.weapon(game::kMaxWeapons));

    const game::Hotbar chamber{(1u << game::kPistolSlot) | (1u << game::kKnifeSlot), custom};
    CHECK_FALSE(chamber.weapon(0));
    CHECK(chamber.weapon(1) == game::kPistolSlot);
    CHECK(chamber.weapon(2) == game::kKnifeSlot);
    CHECK_FALSE(chamber.weapon(3));
    const game::Hotbar infected{1u << game::kKnifeSlot};
    CHECK_FALSE(infected.weapon(0));
    CHECK_FALSE(infected.weapon(1));
    CHECK(infected.weapon(2) == game::kKnifeSlot);
    CHECK(infected.cycle(game::kKnifeSlot, 1) == game::kKnifeSlot);
}

TEST_CASE("every ownership mask shows each owned weapon exactly once in cycle order",
          "[settings][hotbar]") {
    for (unsigned mask = 0; mask <= 0xff; ++mask) {
        CAPTURE(mask);
        const game::Hotbar bar{static_cast<std::uint8_t>(mask), game::kDefaultClasses[2]};
        std::uint8_t seen = 0;
        std::optional<std::uint8_t> previous;
        for (std::size_t i = 0; i < game::kMaxWeapons; ++i) {
            const auto slot = bar.weapon(i);
            if (!slot)
                continue;
            REQUIRE(*slot < game::kMaxWeapons);
            CHECK_FALSE(game::owns_weapon(seen, *slot));
            CHECK(bar.index(*slot) == i);
            seen |= static_cast<std::uint8_t>(1u << *slot);
            if (previous) {
                CHECK(bar.cycle(*previous, 1) == *slot);
                CHECK(bar.cycle(*slot, -1) == *previous);
            }
            previous = slot;
        }
        CHECK(seen == mask);
    }
}

TEST_CASE("weapon cycling wraps in both directions and skips unowned slots", "[settings][hotbar]") {
    const game::Hotbar practice{0xff};
    CHECK(practice.cycle(game::kRifleSlot, -1) == game::kRocketSlot);
    CHECK(practice.cycle(game::kRocketSlot, 3) == game::kKnifeSlot);
    const game::Hotbar bar{(1u << game::kKnifeSlot) | (1u << game::kLmgSlot)};
    CHECK(bar.cycle(game::kKnifeSlot, 1) == game::kLmgSlot);
    CHECK(bar.cycle(game::kLmgSlot, -2) == game::kLmgSlot);
    CHECK(bar.cycle(game::kRifleSlot, -1) == game::kKnifeSlot);
    CHECK(bar.cycle(game::kRifleSlot, 1) == game::kLmgSlot);
    CHECK(bar.cycle(game::kRifleSlot, 0) == game::kRifleSlot);
    CHECK(game::Hotbar{0}.cycle(game::kPistolSlot, 1) == game::kPistolSlot);
    const game::Hotbar basic{game::class_weapons({})};
    CHECK(basic.cycle(game::kRifleSlot, std::numeric_limits<std::int64_t>::min()) ==
          game::kPistolSlot);
}

TEST_CASE("last weapon alternates between raised guns and forgets a lost weapon",
          "[settings][hotbar]") {
    game::PreviousWeapon previous;
    previous.observe(game::kRifleSlot, 0xff);
    CHECK_FALSE(previous.slot());
    previous.observe(game::kPistolSlot, 0xff);
    previous.observe(game::kPistolSlot, 0xff);
    REQUIRE(previous.slot() == game::kRifleSlot);
    previous.observe(*previous.slot(), 0xff);
    CHECK(previous.slot() == game::kPistolSlot);
    previous.observe(game::kRifleSlot, 1u << game::kRifleSlot);
    previous.observe(game::kRifleSlot, 0xff);
    CHECK_FALSE(previous.slot());
    previous.observe(game::kKnifeSlot, 0xff);
    previous.observe(game::kKnifeSlot, 0);
    previous.observe(game::kPistolSlot, 0xff);
    CHECK_FALSE(previous.slot());
}

TEST_CASE("weapon roles and quick swap keep custom bindings across upgrades",
          "[settings][hotbar]") {
    eng::InputState input;
    input.apply_key(eng::Key::F, true);
    CHECK(Settings{}.pressed(input, Action::LastWeapon));
    const auto older = game::parse_settings("bind.use=F\nbind.weapon1=Mouse 5");
    CHECK(older.pressed(input, Action::Use));
    CHECK_FALSE(older.conflict(Action::LastWeapon));
    input.begin_frame();
    input.apply_mouse_button(eng::MouseButton::X2, true);
    CHECK(older.pressed(input, Action::Weapon1));
    const auto custom = game::parse_settings("bind.last_weapon=Mouse 5\nbind.weapon3=H");
    CHECK(custom.pressed(input, Action::LastWeapon));
    CHECK(game::parse_settings(game::serialize_settings(custom)) == custom);
    CHECK(game::parse_settings("bind.last_weapon=Q").conflict(Action::LastWeapon) ==
          Action::Tactical);
}

TEST_CASE("the intermission shop accepts a single tap or controller purchase",
          "[settings][survival]") {
    using game::BuyItem;
    const Settings settings;
    eng::InputState input;
    game::ShopControls shop;
    input.apply_gamepad(true);
    input.apply_button(eng::PadButton::Up, true);
    CHECK(shop.update(settings, input, 1280, 720) == BuyItem::None);
    input.begin_frame();
    input.apply_button(eng::PadButton::A, true);
    CHECK(shop.update(settings, input, 1280, 720) == BuyItem::Grenade);
    input.begin_frame();
    CHECK(shop.update(settings, input, 1280, 720) == BuyItem::None);
    input.apply_button(eng::PadButton::Down, true);
    CHECK(shop.update(settings, input, 1280, 720) == BuyItem::None);
    CHECK(shop.selected == 0);
    input.apply_gamepad(false);
    for (const float width : {360.0f, 1280.0f, 2560.0f}) {
        constexpr float height = 720;
        const float s = game::ShopControls::scale(width, height);
        float y = game::ShopControls::kFirstRow - game::ShopControls::kHalfHeight;
        for (const auto& row : game::kShopOptions) {
            input.begin_frame();
            input.apply_finger({7, eng::FingerPhase::Down, 0.5f, 0.5f + y * s / height});
            CHECK(shop.update(settings, input, width, height) == row.item);
            input.begin_frame();
            input.apply_finger({7, eng::FingerPhase::Up, 0.5f, 0.5f + y * s / height});
            CHECK(shop.update(settings, input, width, height) == BuyItem::None);
            y += game::ShopControls::kRowHeight;
        }
        input.begin_frame();
        input.apply_finger({7, eng::FingerPhase::Down, 0.02f, 0.5f});
        input.apply_finger({8, eng::FingerPhase::Down, 0.5f, 0.98f});
        CHECK(shop.update(settings, input, width, height) == BuyItem::None);
    }
}

TEST_CASE("three edited classes and the next spawn selection survive a save and reset",
          "[settings][class]") {
    Settings s;
    s.classes[0] = {game::kSniperSlot, game::kRocketSlot, game::GrenadeKind::Flash,
                    game::Perk::Hardline};
    s.classes[1].perk = game::Perk::FlakJacket;
    s.classes[2].primary = game::kShotgunSlot;
    REQUIRE(s.rename_class(2, "Breach = CQC"));
    s.selected_class = 2;
    auto loaded = game::parse_settings(game::serialize_settings(s));
    CHECK(loaded == s);
    game::reset_preferences(loaded, true);
    CHECK(loaded.classes == s.classes);
    CHECK(loaded.class_names == s.class_names);
    CHECK(loaded.spawn_class() == s.classes[2]);
    CHECK(game::parse_settings("name=Old save").classes == game::kDefaultClasses);
}

TEST_CASE("copying, editing and resetting a class never changes the original after reload",
          "[settings][class][attachments]") {
    using enum game::Attachment;
    Settings prefs;
    REQUIRE(prefs.rename_class(0, "Recon"));
    prefs.classes[0].primary_parts = {Scope4x, Suppressor, Foregrip, Extended};
    prefs.classes[0].secondary_parts = {RedDot, Compensator, None, Extended};
    prefs.classes[0].perk = game::Perk::Hardline;
    const auto original = prefs;
    REQUIRE(prefs.duplicate_class(0, 2));
    CHECK(prefs.selected_class == 2);
    CHECK(prefs.class_names[2] == "Recon copy");
    CHECK(prefs.spawn_class() == original.spawn_class());
    prefs.classes[2].primary_parts.optic = RedDot;
    REQUIRE(prefs.rename_class(2, "Scout"));
    auto loaded = game::parse_settings(game::serialize_settings(prefs));
    CHECK(loaded == prefs);
    CHECK(loaded.classes[0] == original.classes[0]);
    REQUIRE(loaded.reset_class(2));
    const auto restarted = game::parse_settings(game::serialize_settings(loaded));
    CHECK(restarted.classes == original.classes);
    CHECK(restarted.class_names == original.class_names);
    CHECK(restarted.selected_class == 2);
    CHECK(restarted.spawn_class() == game::kDefaultClasses[2]);
}

TEST_CASE("class names migrate independently and malformed entries cannot change settings",
          "[settings][class]") {
    auto legacy = game::parse_settings("selected_class=1\nclass.1=1,7,2,1");
    CHECK(legacy.class_names == Settings{}.class_names);
    CHECK(legacy.spawn_class().secondary == game::kRocketSlot);
    const auto before = legacy;
    CHECK_FALSE(legacy.duplicate_class(0, 0));
    CHECK_FALSE(legacy.duplicate_class(3, 0));
    CHECK_FALSE(legacy.duplicate_class(0, 3));
    CHECK_FALSE(legacy.reset_class(3));
    CHECK_FALSE(legacy.rename_class(3, "Outside"));
    for (const auto* label : {"", "  ", "Bad\tname", "Bad\x7f", "X\nselected_class=2"})
        CHECK_FALSE(legacy.rename_class(1, label));
    CHECK_FALSE(legacy.rename_class(1, std::string(game::kMaxClassNameLength + 1, 'a')));
    CHECK(legacy == before);
    const auto parsed = game::parse_settings(
        "class_name.1=Scout\nclass_name.1= \n"
        "class_name.1=bad\tname\nclass_name.3=Invalid");
    CHECK(parsed.class_names[1] == "Scout");
    legacy.class_names[1] = "X\nselected_class=2";
    CHECK(game::parse_settings(game::serialize_settings(legacy)) == before);
}

TEST_CASE("a duplicate label fits the limit without splitting a UTF-8 character",
          "[settings][class]") {
    Settings prefs;
    const std::string prefix(game::kMaxClassNameLength - 6, 'a');
    REQUIRE(prefs.rename_class(1, prefix + "\xc3\xa9"
                                           "lite"));
    REQUIRE(prefs.duplicate_class(1, 0));
    CHECK(prefs.class_names[0] == prefix + " copy");
    CHECK(game::parse_settings(game::serialize_settings(prefs)) == prefs);
}

TEST_CASE("class editor only cycles compatible attachments and retains the fitted selection",
          "[settings][class][attachments]") {
    using enum game::Attachment;
    const game::AttachmentOptions optic{game::kRifleSlot, game::Socket::Optic, Scope4x};
    REQUIRE(optic.count == 4);
    CHECK(optic.values[0] == None);
    CHECK(optic.values[optic.index] == Scope4x);
    const game::AttachmentOptions pistol{game::kPistolSlot, game::Socket::Optic, RedDot};
    REQUIRE(pistol.count == 2);
    CHECK(pistol.values[1] == RedDot);
    const game::AttachmentOptions launcher{game::kRocketSlot, game::Socket::Muzzle, None};
    REQUIRE(launcher.count == 1);
    CHECK(launcher.values[0] == None);
}

TEST_CASE("attachments persist per weapon and CLI overrides leave the preset intact",
          "[settings][class][attachments]") {
    using enum game::Attachment;
    Settings prefs;
    auto& preset = prefs.classes[0];
    preset.primary_parts = {Scope4x, Suppressor, Foregrip, Extended};
    preset.secondary_parts = {RedDot, Compensator, None, Extended};
    REQUIRE(game::valid_class(preset));
    auto saved = game::parse_settings(game::serialize_settings(prefs));
    CHECK(saved == prefs);
    CHECK(saved.spawn_class(game::kRifleSlot) == preset);
    CHECK(saved.spawn_class(game::kSniperSlot).primary_parts == game::Attachments{});
    CHECK(saved.spawn_class(game::kSniperSlot).secondary_parts == preset.secondary_parts);
    CHECK(saved.spawn_class(game::kRocketSlot).secondary_parts == game::Attachments{});
    CHECK(saved.spawn_class(game::kRocketSlot).primary_parts == preset.primary_parts);
    game::reset_preferences(saved, false);
    CHECK(saved.classes == prefs.classes);

    // A legacy save resets both sets of parts. A broken new row is ignored.
    const auto text = game::serialize_settings(prefs) + "\nclass.0=";
    CHECK(game::parse_settings(text + "1,7,2,1").spawn_class().primary_parts ==
          game::Attachments{});
    for (const auto& row :
         {"1,7,2,1,0,0,0,0", "1,7,2,1,0,0,0,0,0,0,0", "1,7,2,1,0,0,0,0,1,0,0,0",
          "1,7,2,1,255,0,0,0,0,0,0,0", "1,7,2,1,0,1,0,0,0,0,0,0", "1,7,2,1,0,0,0,0,0,0,0,0,0"}) {
        CAPTURE(row);
        CHECK(game::parse_settings(text + row).spawn_class() == preset);
    }
}

TEST_CASE("bad class fields cannot replace any part of a preset", "[settings][class]") {
    for (const auto* value : {"1,7,2", "1,7,2,1,", "1,7,,1", "1,7,0,1", "1,7,2,-1", "1,7,2,4",
                              "1,7,2,1x", "257,7,2,1", "4,7,2,1", "1,0,2,1"}) {
        const auto text = std::string("selected_class=3\nclass.3=1,7,2,1\nclass.0=") + value;
        CHECK(game::parse_settings(text) == Settings{});
    }
    // The last valid entry wins, while a launcher in the primary slot
    // cannot overwrite a previously accepted class. Slot 6 is a valid LMG.
    CHECK(game::parse_settings("class.0=1,7,2,1\nclass.0=6,7,2,1").spawn_class().primary ==
          game::kLmgSlot);
    const auto valid = game::parse_settings("class.0=1,7,2,1\nclass.0=7,7,2,1");
    CHECK(valid.spawn_class() == game::PlayerClass{game::kSmgSlot, game::kRocketSlot,
                                                   game::GrenadeKind::Flash,
                                                   game::Perk::LightStep});
}

TEST_CASE("a CLI weapon override uses a legal class without changing the save",
          "[settings][class]") {
    Settings s;
    for (std::size_t i = 0; i < game::kMaxWeapons; ++i) {
        const auto slot = static_cast<std::uint8_t>(i);
        const auto choice = s.spawn_class(slot);
        CHECK(game::valid_class(choice));
        CHECK(game::owns_weapon(game::class_weapons(choice), slot));
    }
    CHECK(s.spawn_class(255) == s.spawn_class());
    CHECK(s == Settings{});
}

TEST_CASE("Spray accepts a distinct key press and a saved alternative", "[settings][cosmetics]") {
    eng::InputState input;
    const Settings defaults;
    CHECK_FALSE(defaults.conflict(Action::Spray));
    input.apply_key(eng::Key::X, true);
    CHECK(defaults.pressed(input, Action::Spray));
    input.begin_frame();
    CHECK_FALSE(defaults.pressed(input, Action::Spray));
    const auto custom = game::parse_settings("bind.spray=P");
    input.apply_key(eng::Key::P, true);
    CHECK(custom.pressed(input, Action::Spray));
    CHECK(game::parse_settings(game::serialize_settings(custom)) == custom);
    CHECK(game::parse_settings("bind.jump=X").conflict(Action::Spray) == Action::Jump);
}

TEST_CASE("settings preserve every preference and binding across a save", "[settings]") {
    Settings s;
    s.sensitivity = 0.00346f;
    s.touch_sensitivity = 1.47f;
    s.ads_multiplier = 0.81f;
    s.scoped_multiplier = 0.63f;
    s.toggle_crouch = true;
    s.auto_sprint = true;
    s.auto_switch = true;
    s.invert_y = true;
    s.fov_degrees = 83.0f;
    s.volume = 0.27f;
    s.effects_volume = 0.5f;
    s.voice_volume = 0.69f;
    s.music_volume = 0.17f;
    s.announcer_volume = 0.84f;
    s.bindings[static_cast<std::size_t>(Action::PushToTalk)] = eng::Key::P;
    s.name = "P = Q";
    s.profile_secret = "abcdef0123456789abcdef0123456789";
    s.last_ip = "wss://host:8080/game?room=1";
    s.crosshair_style = game::CrosshairStyle::Circle;
    s.crosshair_colour = game::CrosshairColour::Yellow;
    s.crosshair_size = 2.0f;
    s.hud.team_palette = 1;
    s.sound_cues = true;
    s.minimap = false;
    s.minimap_rotate = false;
    s.minimap_size = 1.3f;
    s.minimap_zoom = 0.65f;
    game::apply_touch_defaults(s);
    CHECK(s.touch_configured);
    CHECK(s.toggle_aim);
    CHECK(s.ao == Quality::Low);
    CHECK(s.shadows == Quality::Low);
    CHECK(s.fog == Quality::Low);
    CHECK(s.render_scale == 0.7f);
    CHECK_FALSE(s.bloom);
    CHECK_FALSE(s.fxaa);
    s.ao = Quality::High;
    s.shadows = Quality::Off;
    s.render_scale = 0.75f;
    s.pad_sensitivity = 267.0f;
    s.pad_curve = 2.1f;
    s.pad_inner = 0.23f;
    s.pad_outer = 0.09f;
    s.pad_swap_sticks = true;
    s.pad_bindings[static_cast<std::size_t>(PadAction::Menu)] = eng::PadButton::Down;
    s.bindings[static_cast<std::size_t>(Action::Fire)] = eng::Key::V;
    s.bindings[static_cast<std::size_t>(Action::Sprint)] = eng::MouseButton::X1;
    CHECK(game::parse_settings(game::serialize_settings(s)) == s);
}

TEST_CASE("HUD positions, visibility and independent markers survive a restart",
          "[settings][hud]") {
    Settings settings;
    auto& hud = settings.hud;
    hud.scale = 1.5f;
    hud.opacity = 0.4f;
    hud.minimal = true;
    hud.performance = true;
    hud.team_palette = 3;
    hud.hit_colour = 4;
    hud.head_colour = 5;
    hud.kill_colour = 6;
    for (std::size_t i = 0; i < hud.positions.size(); ++i)
        hud.positions[i] = {10.5f * static_cast<float>(i), -7.5f * static_cast<float>(i)};
    auto restored = game::parse_settings(game::serialize_settings(settings));
    CHECK(restored.hud == hud);
    CHECK(restored.hud.position(game::HudElement::Map).x == 42.0f);
    game::reset_preferences(restored, false);
    CHECK(restored.hud == game::HudSettings{});
}

TEST_CASE("HUD ignores missing axes, clamps travel and upgrades prior palettes",
          "[settings][hud]") {
    CHECK(game::parse_settings("colourblind=1").hud.team_palette == 1);
    CHECK(game::parse_settings("hud_team_palette=2\ncolourblind=0").hud.team_palette == 2);
    CHECK(game::parse_settings("colourblind=1\nhud_team_palette=0").hud.team_palette == 0);
    const auto invalid = game::parse_settings(
        "hud_scale=inf\nhud_opacity=nan\nhud_minimal=2\nhud_performance=on\n"
        "hud_team_palette=4\nhud_hit_colour=7\nhud_head_colour=-1\nhud_kill_colour=2x\n"
        "hud_position.0=25,\nhud_position.1=1,nan\nhud_position.2=1,2,3\n"
        "hud_position.3=-1\nhud_position.5=32,14\nhud_position.-1=1,2");
    CHECK(invalid.hud == game::HudSettings{});
    const auto bounded = game::parse_settings(
        "hud_scale=17\nhud_opacity=-3\nhud_position.0=-241,169\nhud_position.0=12,nan");
    CHECK(bounded.hud.scale == 1.5f);
    CHECK(bounded.hud.opacity == 0.3f);
    CHECK(bounded.hud.positions[0].x == -100.0f);
    CHECK(bounded.hud.positions[0].y == 100.0f);
}

TEST_CASE("older control saves keep their aim behavior and zoom sensitivity",
          "[settings][controls]") {
    const auto desktop = game::parse_settings("ads_multiplier=0.6\nbind.aim=H\nbind.crouch=Z");
    CHECK_FALSE(desktop.toggle_aim);
    CHECK_FALSE(desktop.toggle_crouch);
    CHECK_FALSE(desktop.auto_sprint);
    CHECK_FALSE(desktop.auto_switch);
    CHECK(desktop.scoped_multiplier == 0.6f);
    CHECK(desktop.bindings[static_cast<std::size_t>(Action::Aim)] == game::Binding{eng::Key::H});
    CHECK(desktop.bindings[static_cast<std::size_t>(Action::Crouch)] == game::Binding{eng::Key::Z});
    const auto legacy = game::parse_settings("ads_multiplier=0.85\ntouch_configured=1");
    CHECK(legacy.toggle_aim);
    CHECK_FALSE(legacy.toggle_crouch);
    CHECK(legacy.scoped_multiplier == legacy.ads_multiplier);
    auto custom = game::parse_settings(
        "scoped_multiplier=0.4\ntoggle_aim=0\ntoggle_crouch=1\ntouch_configured=1\nads_multiplier="
        "1.3");
    CHECK_FALSE(custom.toggle_aim);
    CHECK(custom.toggle_crouch);
    CHECK(custom.scoped_multiplier == 0.4f);
    CHECK(custom.ads_multiplier == 1.3f);
    CHECK(game::parse_settings(game::serialize_settings(custom)) == custom);
    game::reset_preferences(custom, true);
    CHECK(custom.toggle_aim);
    CHECK_FALSE(custom.toggle_crouch);
    CHECK(custom.scoped_multiplier == 1.0f);
    game::reset_preferences(custom, false);
    CHECK_FALSE(custom.toggle_aim);
}

TEST_CASE("control preferences ignore invalid fields and bound scope speed",
          "[settings][controls]") {
    auto prefs = game::parse_settings(
        "auto_sprint=1\nauto_sprint=2\ntoggle_crouch=-1\n"
        "auto_switch=on\nscoped_multiplier=nan\nads_multiplier=1.25\ntouch_configured=1\ntoggle_"
        "aim=9");
    CHECK(prefs.auto_sprint);
    CHECK_FALSE(prefs.auto_switch);
    CHECK_FALSE(prefs.toggle_crouch);
    CHECK(prefs.toggle_aim);
    CHECK(prefs.scoped_multiplier == 1.25f);
    CHECK(game::parse_settings("scoped_multiplier=9").scoped_multiplier == 2.0f);
    CHECK(game::parse_settings("scoped_multiplier=-2").scoped_multiplier == 0.1f);
}

TEST_CASE("restoring one binding preserves remaps and the other device", "[settings][controls]") {
    auto prefs =
        game::parse_settings("bind.aim=P\nbind.crouch=Z\npad.aim=A\npad.crouch=X\nauto_sprint=1");
    auto expected = game::parse_settings("bind.crouch=Z\npad.aim=A\npad.crouch=X\nauto_sprint=1");
    REQUIRE(prefs != expected);
    prefs.reset_binding(Action::Aim);
    CHECK(prefs == expected);
    expected = game::parse_settings("bind.crouch=Z\npad.aim=A\nauto_sprint=1");
    REQUIRE(prefs != expected);
    prefs.reset_binding(PadAction::Crouch);
    CHECK(prefs == expected);
    prefs.reset_binding(Action::Count);
    prefs.reset_binding(PadAction::Count);
    CHECK(game::parse_settings(game::serialize_settings(prefs)) == expected);
}

TEST_CASE("older audio preferences keep their levels when Music and Announcer are added",
          "[settings][audio]") {
    auto saved =
        game::parse_settings("volume=0\neffects_volume=0.4\nvoice_volume=0.7\ntouch_configured=1");
    CHECK(saved.volume == 0.0f);
    CHECK(saved.effects_volume == 0.4f);
    CHECK(saved.voice_volume == 0.7f);
    CHECK(saved.music_volume == Settings{}.music_volume);
    CHECK(saved.announcer_volume == Settings{}.announcer_volume);
    saved.music_volume = 0.0f;
    saved.announcer_volume = 1.0f;
    CHECK(game::parse_settings(game::serialize_settings(saved)) == saved);
    game::reset_preferences(saved, true);
    CHECK(saved.music_volume == Settings{}.music_volume);
    CHECK(saved.announcer_volume == Settings{}.announcer_volume);
}

TEST_CASE("music and announcer volumes reject malformed fields and clamp independently",
          "[settings][audio]") {
    const auto bounded =
        game::parse_settings("music_volume=3\nannouncer_volume=-0.4\nvoice_volume=0.2");
    CHECK(bounded.music_volume == 1.0f);
    CHECK(bounded.announcer_volume == 0.0f);
    CHECK(bounded.voice_volume == 0.2f);
    CHECK(game::parse_settings("music_volume=nan\nannouncer_volume=inf") == Settings{});
    CHECK(game::parse_settings("music_volume=0.5abc\nannouncer_volume=") == Settings{});
}

TEST_CASE("the first tutorial offer persists even when skipped or preferences reset",
          "[settings][tutorial]") {
    Settings fresh;
    CHECK(game::offer_tutorial(fresh));
    CHECK_FALSE(game::offer_tutorial(fresh));
    auto saved = game::parse_settings(game::serialize_settings(fresh));
    CHECK_FALSE(game::offer_tutorial(saved));
    game::reset_preferences(saved, true);
    CHECK_FALSE(game::offer_tutorial(saved));
    game::reset_preferences(saved, false);
    CHECK_FALSE(game::offer_tutorial(saved));
}

TEST_CASE("old saves and invalid flags still get the tutorial offer", "[settings][tutorial]") {
    for (const auto* value :
         {"name=Echo", "tutorial_offered=0", "tutorial_offered=2", "tutorial_offered=1x"}) {
        auto saved = game::parse_settings(value);
        CHECK(game::offer_tutorial(saved));
    }
}

TEST_CASE("visual sound cues are opt-in and reset with display preferences", "[settings]") {
    CHECK_FALSE(game::parse_settings("colourblind=1").sound_cues);
    CHECK_FALSE(game::parse_settings("sound_cues=2").sound_cues);
    auto s = game::parse_settings("sound_cues=1");
    REQUIRE(s.sound_cues);
    game::reset_preferences(s, true);
    CHECK_FALSE(s.sound_cues);
}

TEST_CASE("the minimap defaults on, rotates with the player and bounds saved preferences",
          "[settings][minimap]") {
    const auto defaults = game::parse_settings("name=Echo");
    CHECK(defaults.minimap);
    CHECK(defaults.minimap_rotate);
    CHECK(defaults.minimap_size == 1.0f);
    CHECK(defaults.minimap_zoom == 1.0f);
    const auto invalid =
        game::parse_settings("minimap=-1\nminimap_rotate=2\nminimap_size=nan\nminimap_zoom=inf");
    CHECK(invalid == Settings{});
    auto prefs =
        game::parse_settings("minimap=0\nminimap_rotate=0\nminimap_size=3\nminimap_zoom=0");
    CHECK_FALSE(prefs.minimap);
    CHECK_FALSE(prefs.minimap_rotate);
    CHECK(prefs.minimap_size == 1.5f);
    CHECK(prefs.minimap_zoom == 0.5f);
    CHECK(game::parse_settings(game::serialize_settings(prefs)) == prefs);
    game::reset_preferences(prefs, true);
    CHECK(prefs.minimap);
    CHECK(prefs.minimap_rotate);
    CHECK(prefs.minimap_size == 1.0f);
    CHECK(prefs.minimap_zoom == 1.0f);
    const auto opposite = game::parse_settings("minimap_size=-2\nminimap_zoom=6");
    CHECK(opposite.minimap_size == 0.75f);
    CHECK(opposite.minimap_zoom == 2.0f);
}

TEST_CASE("graphics quality is independent per effect and resets for the device", "[settings]") {
    auto s = game::parse_settings("ao=0\nshadows=1\nfog=2");
    CHECK(s.ao == Quality::Off);
    CHECK(s.shadows == Quality::Low);
    CHECK(s.fog == Quality::High);
    CHECK(game::parse_settings(game::serialize_settings(s)) == s);
    game::reset_preferences(s, true);
    CHECK(s.ao == Quality::Low);
    CHECK(s.shadows == Quality::Low);
    CHECK(s.fog == Quality::Low);
    game::reset_preferences(s, false);
    CHECK(s.ao == Quality::High);
    CHECK(s.shadows == Quality::High);
    CHECK(s.fog == Quality::High);
}

TEST_CASE("old saves keep shadows and use device defaults for missing effects", "[settings]") {
    const auto desktop = game::parse_settings("shadows=0");
    CHECK(desktop.ao == Quality::High);
    CHECK(desktop.shadows == Quality::Off);
    CHECK(desktop.fog == Quality::High);
    const auto phone = game::parse_settings("shadows=0\ntouch_configured=1");
    CHECK(phone.ao == Quality::Low);
    CHECK(phone.shadows == Quality::Off);
    CHECK(phone.fog == Quality::Low);
    const auto custom = game::parse_settings("ao=2\nao=3\nfog=0\nfog=-1\ntouch_configured=1");
    CHECK(custom.ao == Quality::High);
    CHECK(custom.shadows == Quality::Low);
    CHECK(custom.fog == Quality::Off);
    CHECK(game::parse_settings(game::serialize_settings(custom)) == custom);
}

TEST_CASE("graphics overrides accept only the three named presets", "[settings]") {
    CHECK(game::parse_quality("off") == Quality::Off);
    CHECK(game::parse_quality("low") == Quality::Low);
    CHECK(game::parse_quality("high") == Quality::High);
    CHECK_FALSE(game::parse_quality(""));
    CHECK_FALSE(game::parse_quality("highx"));
    CHECK_FALSE(game::parse_quality("1"));
}

TEST_CASE("first run creates one profile and preference resets preserve it",
          "[settings][profile]") {
    auto original = game::parse_settings("name=Echo\nfov=90");
    REQUIRE(game::ensure_profile(original));
    REQUIRE(game::valid_profile_secret(original.profile_secret));
    auto saved = game::parse_settings(game::serialize_settings(original));
    CHECK_FALSE(game::ensure_profile(saved));
    game::reset_preferences(saved, true);
    CHECK(saved.fov_degrees == Settings{}.fov_degrees);
    CHECK(saved.touch_configured);
    CHECK(saved.name == "Echo");
    CHECK(saved.profile_secret == original.profile_secret);
}

TEST_CASE("invalid recovery codes cannot be loaded or saved", "[settings][profile]") {
    for (const auto* code :
         {"short", "abcdef0123456789abcdef01234567890", "abcdef0123456789abcdef012345678z"}) {
        CHECK(game::parse_settings(std::string("profile_secret=") + code).profile_secret.empty());
    }
    Settings settings;
    settings.profile_secret = "wrong\nname=forged";
    CHECK(game::parse_settings(game::serialize_settings(settings)) == Settings{});
}

TEST_CASE("gamepad tuning always leaves usable stick travel", "[gamepad][settings]") {
    const auto settings = game::parse_settings(
        "pad_sensitivity=888\npad_curve=-1\npad_inner=1\npad_outer=1\npad.jump=unknown");
    CHECK(settings.pad_sensitivity == 540.0f);
    CHECK(settings.pad_curve == 1.0f);
    CHECK(settings.pad_inner + settings.pad_outer < 1.0f);
    CHECK(settings.pad_bindings == Settings{}.pad_bindings);
    CHECK(game::parse_settings("pad_inner=nan\npad.menu=Escape\npad_swap_sticks=3") == Settings{});
}

TEST_CASE("controller bindings persist independently from keys with matching labels",
          "[gamepad][settings]") {
    Settings prefs;
    for (std::size_t i = 0; i < game::kPadActionCount; ++i) {
        const auto action = static_cast<PadAction>(i);
        CHECK_FALSE(game::action_name(action).empty());
        CHECK_FALSE(game::binding_name(prefs.pad_bindings[i]).empty());
        CHECK_FALSE(prefs.conflict(action));
    }
    eng::InputState input;
    input.apply_gamepad(true);
    input.apply_key(eng::Key::A, true);
    CHECK_FALSE(game::pressed_pad_button(input));
    input.apply_button(eng::PadButton::A, true);
    const auto button = game::pressed_pad_button(input);
    REQUIRE(button);
    prefs.pad_bindings[static_cast<std::size_t>(PadAction::Menu)] = *button;
    prefs = game::parse_settings(game::serialize_settings(prefs));
    CHECK(prefs.conflict(PadAction::Menu) == PadAction::Jump);
    CHECK_FALSE(prefs.conflict(Action::Left));
    CHECK(prefs.pressed(input, PadAction::Menu));
    input.begin_frame();
    CHECK_FALSE(prefs.pressed(input, PadAction::Menu));
    CHECK(prefs.held(input, PadAction::Menu));
    input.apply_gamepad(false);
    CHECK_FALSE(prefs.held(input, PadAction::Menu));
}

TEST_CASE("settings clamp sliders and ignore unknown fields", "[settings]") {
    const Settings s = game::parse_settings(
        "sensitivity=-2\ntouch_sensitivity=7\nads_multiplier=8\nunknown=4\nfov=300\nvolume=-0.2\n"
        "effects_volume=5\ncrosshair_size=0\nbind.unknown=P\nrender_scale=0.2");
    CHECK(s.sensitivity == 0.0002f);
    CHECK(s.touch_sensitivity == 3.0f);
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
                               "touch_sensitivity=nan\ntouch_configured=2\n"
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
    CHECK(s.touch_sensitivity == 1.0f);
    CHECK_FALSE(s.touch_configured);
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

TEST_CASE("voice uses V by default and older bindings expose conflicts", "[settings][voice]") {
    const auto voice = game::Action::PushToTalk;
    eng::InputState input;
    input.apply_key(eng::Key::V, true);
    CHECK(game::Settings{}.pressed(input, voice));
    const auto old = game::parse_settings("bind.fire=V");
    CHECK(old.conflict(voice) == game::Action::Fire);
    const auto custom = game::parse_settings("bind.fire=V\nbind.push_to_talk=P\nvoice_volume=-2");
    CHECK_FALSE(custom.conflict(voice));
    CHECK_FALSE(custom.held(input, voice));
    input.apply_key(eng::Key::P, true);
    CHECK(custom.held(input, voice));
    CHECK(custom.voice_volume == 0.0f);
    CHECK(game::parse_settings("voice_volume=3").voice_volume == 1.0f);
}

TEST_CASE("Play Again restores the last installed map and local match after a restart",
          "[settings][lobby]") {
    const std::array<std::string, 2> installed{"maps/arena01.glb", "maps/arena03.glb"};
    auto settings = game::parse_settings("name=Sam\n");
    game::RoomSettingsMsg next{"maps/arena01.glb", game::MatchMode::Tdm, 5};
    CHECK_FALSE(settings.restore_match(next, installed));
    CHECK(next.map == installed.front());
    CHECK(settings.remember_match({installed.back(), game::MatchMode::Ctf, 9, 3}));
    auto restored = game::parse_settings(game::serialize_settings(settings));
    game::reset_preferences(restored, false);
    CHECK_FALSE(restored.restore_match(next, {}));
    CHECK(next.map == installed.front());
    REQUIRE(restored.restore_match(next, installed));
    CHECK(next.mode == game::MatchMode::Ctf);
    CHECK(next.map == installed.back());
    CHECK(next.bots == 9);
    CHECK(next.skill == 3);
    CHECK_FALSE(restored.remember_match(next));

    CHECK(restored.remember_match({"maps/depot.glb", game::MatchMode::Zombies, 0, 1}));
    REQUIRE(restored.restore_match(next, installed));
    CHECK(next.mode == game::MatchMode::Zombies);
    CHECK(next.bots == 0);
}

TEST_CASE("An invalid local match never replaces a valid one", "[settings][lobby]") {
    const auto old = game::parse_settings("local_match=1,5,1,maps/arena01.glb\n");
    REQUIRE(old.last_match);
    for (const auto* invalid :
         {"1,0,1,maps/arena03.glb", "2,16,2,maps/arena03.glb", "1,2,4,maps/arena03.glb",
          "250,1,1,maps/arena03.glb", "3,2,maps/arena03.glb", "1,1,1,maps/../bad.glb",
          "1,2,3,maps/showcase.glb", "1,2,3,maps/depot.glb", "12,4,1,maps/depot.glb",
          "12,1,1,maps/arena03.glb", "11,2,1,maps/arena03.glb"}) {
        CAPTURE(invalid);
        CHECK(game::parse_settings(game::serialize_settings(old) + "local_match=" + invalid) ==
              old);
    }
}

TEST_CASE("Lobby history stays bounded and newest first across saves", "[settings][lobby]") {
    Settings settings;
    for (const auto* room : {"AAAA", "BBBB", "CCCC", "DDDD", "EEEE", "CCCC"})
        CHECK(settings.remember_room(room));
    CHECK_FALSE(settings.remember_room("CCCC"));
    CHECK_FALSE(settings.remember_room("ABC1"));
    CHECK_FALSE(settings.remember_room("ABCD?secret=ignored"));
    CHECK_FALSE(settings.remember_player("Alice\nname=Bob"));
    CHECK_FALSE(settings.remember_player("0123456789abcdef0123456789abcdef"));
    for (const auto* player : {"Ana", "Ben", "Lin", "June", "Al", "Mo", "JJ", "June"})
        CHECK(settings.remember_player(player));
    const auto saved = game::parse_settings(game::serialize_settings(settings));
    CHECK(saved == settings);
    CHECK(saved.recent_rooms.front() == "CCCC");
    CHECK(saved.recent_rooms[1] == "EEEE");
    CHECK(saved.recent_rooms.back() == "BBBB");
    CHECK(saved.recent_players.front() == "June");
    CHECK(saved.recent_players[1] == "JJ");
    CHECK(saved.recent_players.back() == "Ben");
}

}  // namespace
