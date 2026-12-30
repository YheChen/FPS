#include "game/client/settings.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

#include "game/client/hud_colours.h"
#include "game/client/surf_practice.h"
#include "game/shared/attachments.h"
#include "game/shared/bot.h"
#include "game/shared/house_presets.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/secure_random.h"
#include "game/shared/zombies.h"

namespace game {
namespace {

using eng::Key;
using eng::MouseButton;
using eng::PadButton;

template <class Button>
struct ActionInfo {
    std::string_view key;
    std::string_view label;
    Button initial;
};

// Config keys are stable across changes to menu wording and action order.
constexpr ActionInfo<Binding> kActions[] = {
    {"forward", "Forward", Key::W},
    {"back", "Back", Key::S},
    {"left", "Left", Key::A},
    {"right", "Right", Key::D},
    {"jump", "Jump", Key::Space},
    {"sprint", "Sprint", Key::LeftShift},
    {"crouch", "Crouch / slide", Key::LeftControl},
    {"fire", "Fire", MouseButton::Left},
    {"aim", "Aim / stab", MouseButton::Right},
    {"reload", "Reload", Key::R},
    {"grenade", "Frag", Key::G},
    {"tactical", "Tactical", Key::Q},
    {"use", "Use", Key::E},
    {"streak", "Streak", Key::K},
    {"scoreboard", "Scoreboard", Key::Tab},
    {"chat", "Chat", Key::T},
    {"weapon1", "Primary", Key::Num1},
    {"weapon2", "Secondary", Key::Num2},
    {"weapon3", "Knife", Key::Num3},
    {"weapon4", "Extra slot 4", Key::Num4},
    {"weapon5", "Extra slot 5", Key::Num5},
    {"weapon6", "Extra slot 6", Key::Num6},
    {"weapon7", "Extra slot 7", Key::Num7},
    {"weapon8", "Extra slot 8", Key::Num8},
    {"smoke", "Buy smoke", Key::Num9},
    {"flash", "Buy flash", Key::Num0},
    {"push_to_talk", "Push to talk", Key::V},
    {"next_class", "Next class", Key::C},
    {"ping", "Ping / hold for wheel", MouseButton::Middle},
    {"ping_alt", "Ping (alternate)", Key::Z},
    {"spray", "Spray", Key::X},
    {"last_weapon", "Last weapon", Key::F},
};
static_assert(std::size(kActions) == kActionCount);

constexpr ActionInfo<PadButton> kPadActions[] = {
    {"sprint", "Sprint", PadButton::LeftStick}, {"fire", "Fire", PadButton::RT},
    {"aim", "Aim / stab", PadButton::LT},       {"jump", "Jump", PadButton::A},
    {"crouch", "Crouch / slide", PadButton::B}, {"interact", "Reload / hold to use", PadButton::X},
    {"cycle", "Cycle weapon", PadButton::Y},    {"grenade", "Frag", PadButton::RB},
    {"tactical", "Tactical", PadButton::LB},    {"streak", "Streak", PadButton::Up},
    {"menu", "Menu", PadButton::Start},         {"next_class", "Next class", PadButton::Right},
};
static_assert(std::size(kPadActions) == kPadActionCount);

constexpr std::string_view kPadNames[] = {
    "A",  "B",  "X",        "Y",          "L Stick",    "R Stick",     "LB",    "RB",
    "LT", "RT", "D-pad Up", "D-pad Down", "D-pad Left", "D-pad Right", "Start", "Back"};
static_assert(std::size(kPadNames) == static_cast<std::size_t>(PadButton::kCount));

// Escape, Enter and the debug keys have fixed functions. Leave them out of
// both capture and parsing so a hand-edited file cannot claim them either.
constexpr std::string_view kKeyNames[] = {
    "A",      "B",     "C",     "D",  "E",    "F",    "G",     "H",       "I",         "J",
    "K",      "L",     "M",     "N",  "O",    "P",    "Q",     "R",       "S",         "T",
    "U",      "V",     "W",     "X",  "Y",    "Z",    "1",     "2",       "3",         "4",
    "5",      "6",     "7",     "8",  "9",    "0",    "Space", "L Shift", "R Shift",   "L Ctrl",
    "R Ctrl", "L Alt", "R Alt", "Up", "Down", "Left", "Right", "Tab",     "Backspace", "Caps Lock",
};
constexpr std::string_view kMouseNames[] = {"Mouse 1", "Mouse 2", "Mouse 3", "Mouse 4", "Mouse 5"};
static_assert(std::size(kKeyNames) == static_cast<std::size_t>(Key::Escape));
static_assert(std::size(kMouseNames) == static_cast<std::size_t>(MouseButton::kCount));

template <typename Matches>
std::optional<Binding> find_binding(Matches matches) {
    for (std::size_t i = 0; i < std::size(kKeyNames); ++i) {
        if (matches(static_cast<Key>(i), kKeyNames[i]))
            return static_cast<Key>(i);
    }
    for (std::size_t i = 0; i < std::size(kMouseNames); ++i) {
        if (matches(static_cast<MouseButton>(i), kMouseNames[i]))
            return static_cast<MouseButton>(i);
    }
    return std::nullopt;
}

struct Slider {
    std::string_view key;
    float Settings::* member;
    float lo;
    float hi;
};

constexpr Slider kSliders[] = {
    {"sensitivity", &Settings::sensitivity, 0.0002f, 0.02f},
    {"touch_sensitivity", &Settings::touch_sensitivity, 0.1f, 3.0f},
    {"ads_multiplier", &Settings::ads_multiplier, 0.1f, 2.0f},
    {"scoped_multiplier", &Settings::scoped_multiplier, 0.1f, 2.0f},
    {"fov", &Settings::fov_degrees, 50.0f, 120.0f},
    {"volume", &Settings::volume, 0.0f, 1.0f},
    {"voice_volume", &Settings::voice_volume, 0.0f, 1.0f},
    {"effects_volume", &Settings::effects_volume, 0.0f, 1.0f},
    {"music_volume", &Settings::music_volume, 0.0f, 1.0f},
    {"announcer_volume", &Settings::announcer_volume, 0.0f, 1.0f},
    {"crosshair_size", &Settings::crosshair_size, 0.5f, 3.0f},
    {"minimap_size", &Settings::minimap_size, 0.75f, 1.5f},
    {"minimap_zoom", &Settings::minimap_zoom, 0.5f, 2.0f},
    {"render_scale", &Settings::render_scale, 0.5f, 1.0f},
    {"pad_sensitivity", &Settings::pad_sensitivity, 45.0f, 540.0f},
    {"pad_curve", &Settings::pad_curve, 1.0f, 3.0f},
    {"pad_inner", &Settings::pad_inner, 0.0f, 0.4f},
    {"pad_outer", &Settings::pad_outer, 0.0f, 0.3f},
};

struct Toggle {
    std::string_view key;
    bool Settings::* member;
};

constexpr Toggle kToggles[] = {
    {"touch_configured", &Settings::touch_configured},
    {"tutorial_offered", &Settings::tutorial_offered},
    {"invert_y", &Settings::invert_y},
    {"toggle_aim", &Settings::toggle_aim},
    {"toggle_crouch", &Settings::toggle_crouch},
    {"auto_sprint", &Settings::auto_sprint},
    {"auto_switch", &Settings::auto_switch},
    {"sound_cues", &Settings::sound_cues},
    {"minimap", &Settings::minimap},
    {"minimap_rotate", &Settings::minimap_rotate},
    {"bloom", &Settings::bloom},
    {"fxaa", &Settings::fxaa},
    {"pad_swap_sticks", &Settings::pad_swap_sticks},
};

template <typename Number>
std::optional<Number> number(std::string_view text) {
    Number n{};
    const auto* last = text.data() + text.size();
    const auto result = std::from_chars(text.data(), last, n);
    if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(n))
        return std::nullopt;
    return n;
}

template <typename Target, typename Choice>
void read_choice(Target& target, std::string_view text, Choice last) {
    if (const auto index = number<int>(text);
        index && *index >= 0 && *index <= static_cast<int>(last))
        target = static_cast<Choice>(*index);
}

bool valid_text(std::string_view text, std::size_t limit) {
    return !text.empty() && text.size() <= limit &&
           std::none_of(text.begin(), text.end(), [](char ch) {
               return static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f;
           });
}

bool valid_class_name(std::string_view label) {
    return valid_text(label, kMaxClassNameLength) &&
           label.find_first_not_of(' ') != std::string_view::npos;
}

// Read the whole preset before replacing it. A damaged field must not leave a
// mix of a player's choices and fallback weapons or perks.
void read_class(PlayerClass& target, std::string_view value) {
    // Four fields in legacy saves. New saves append a complete set of
    // four mounts for each weapon. A truncated set never partially applies.
    std::array<std::uint8_t, 12> fields{};
    const auto count = std::count(value.begin(), value.end(), ',');
    if (count != 3 && count != 11)
        return;
    const std::size_t length = count == 3 ? 4u : fields.size();
    for (std::size_t i = 0; i < length; ++i) {
        const auto comma = value.find(',');
        const auto field = number<std::uint8_t>(value.substr(0, comma));
        if (!field)
            return;
        fields[i] = *field;
        if (comma != std::string_view::npos)
            value.remove_prefix(comma + 1);
    }
    const auto parts = [&](std::size_t offset) {
        return Attachments{static_cast<Attachment>(fields[offset]),
                           static_cast<Attachment>(fields[offset + 1]),
                           static_cast<Attachment>(fields[offset + 2]),
                           static_cast<Attachment>(fields[offset + 3])};
    };
    const PlayerClass choice{
        fields[0], fields[1], static_cast<GrenadeKind>(fields[2]), static_cast<Perk>(fields[3]),
        parts(4),  parts(8)};
    if (valid_class(choice))
        target = choice;
}

bool valid_local_match(const SavedBotMatch& local) {
    constexpr std::string_view stems =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
    const std::string_view path = local.map;
    if (path.size() <= 9 || path.size() > 128 || !path.starts_with("maps/") ||
        !path.ends_with(".glb") ||
        path.substr(5, path.size() - 9).find_first_not_of(stems) != std::string_view::npos ||
        path == "maps/showcase.glb" || is_surf_map(path) || local.mode > kLastMatchMode ||
        local.skill > static_cast<std::uint8_t>(BotSkill::Deadly))
        return false;

    const bool zombies =
        std::find(kZombieMaps.begin(), kZombieMaps.end(), path) != kZombieMaps.end();
    if (local.mode == MatchMode::Zombies)
        return zombies && local.bots <= kMaxZombieBots;
    if (zombies || (local.mode == MatchMode::Duel && local.bots != 1))
        return false;
    return local.bots > 0 && local.bots < kMaxPlayers;
}

void read_local_match(Settings& settings, std::string_view value) {
    std::array<std::uint8_t, 3> fields{};
    for (auto& field : fields) {
        const auto comma = value.find(',');
        const auto n = number<std::uint8_t>(value.substr(0, comma));
        if (!n || comma == std::string_view::npos)
            return;
        field = *n;
        value.remove_prefix(comma + 1);
    }
    if (value.size() <= 128)
        settings.remember_match(
            {std::string(value), static_cast<MatchMode>(fields[0]), fields[1], fields[2]});
}

template <std::size_t N>
bool remember(std::array<std::string, N>& list, std::string_view item) {
    if (list.front() == item)
        return false;
    const auto found = std::find(list.begin(), list.end(), item);
    if (found == list.end())
        list.back() = item;
    std::rotate(list.begin(), found == list.end() ? list.end() - 1 : found,
                found == list.end() ? list.end() : found + 1);
    return true;
}

// Apply legacy defaults only once we know the device and aim sensitivity,
// independently of the order of the fields in the save.
struct SavedOverrides {
    bool aim = false;
    bool scoped = false;
    bool colourblind = false;
    std::optional<std::uint8_t> palette;
    std::optional<Quality> ao;
    std::optional<Quality> shadows;
    std::optional<Quality> fog;
};

void read_hud(HudSettings& hud, SavedOverrides& saved, std::string_view key,
              std::string_view value) {
    if (key == "hud_scale") {
        if (const auto n = number<float>(value))
            hud.scale = std::clamp(*n, 0.75f, 1.5f);
    } else if (key == "hud_opacity") {
        if (const auto n = number<float>(value))
            hud.opacity = std::clamp(*n, 0.3f, 1.0f);
    } else if (key == "hud_minimal" && (value == "0" || value == "1")) {
        hud.minimal = value == "1";
    } else if (key == "hud_performance" && (value == "0" || value == "1")) {
        hud.performance = value == "1";
    } else if (key.starts_with("hud_position.")) {
        // An incomplete pair must not move either axis.
        const auto index =
            number<std::size_t>(key.substr(std::string_view{"hud_position."}.size()));
        const auto comma = value.find(',');
        if (!index || *index >= hud.positions.size() || comma == std::string_view::npos)
            return;
        const auto x = number<float>(value.substr(0, comma));
        const auto y = number<float>(value.substr(comma + 1));
        if (x && y)
            hud.positions[*index] = {std::clamp(*x, -100.0f, 100.0f),
                                     std::clamp(*y, -100.0f, 100.0f)};
    } else if (key == "hud_team_palette") {
        read_choice(saved.palette, value, static_cast<std::uint8_t>(kTeamPalettes.size() - 1));
    } else {
        constexpr auto last = static_cast<std::uint8_t>(kHitColours.size() - 1);
        if (key == "hud_hit_colour")
            read_choice(hud.hit_colour, value, last);
        else if (key == "hud_head_colour")
            read_choice(hud.head_colour, value, last);
        else if (key == "hud_kill_colour")
            read_choice(hud.kill_colour, value, last);
    }
}

void read_field(Settings& s, SavedOverrides& saved, std::string_view key, std::string_view value) {
    for (const auto& slider : kSliders) {
        if (key == slider.key) {
            if (const auto n = number<float>(value)) {
                s.*slider.member = std::clamp(*n, slider.lo, slider.hi);
                if (slider.member == &Settings::scoped_multiplier)
                    saved.scoped = true;
            }
            return;
        }
    }
    for (const auto& toggle : kToggles) {
        if (key == toggle.key) {
            if (value == "0" || value == "1") {
                s.*toggle.member = value == "1";
                if (toggle.member == &Settings::toggle_aim)
                    saved.aim = true;
            }
            return;
        }
    }
    if (key.starts_with("hud_"))
        read_hud(s.hud, saved, key, value);
    else if (key == "colourblind" && (value == "0" || value == "1"))
        saved.colourblind = value == "1";
    else if (key == "name" && valid_text(value, kMaxNameLength))
        s.name = value;
    else if (key == "last_ip" && valid_text(value, kAddressCapacity - 1))
        s.last_ip = value;
    else if (key == "profile_secret" && valid_profile_secret(value))
        s.profile_secret = value;
    else if (key == "local_match")
        read_local_match(s, value);
    else if (key == "recent_player")
        s.remember_player(value);
    else if (key == "recent_room")
        s.remember_room(value);
    else if (key == "selected_class")
        read_choice(s.selected_class, value, s.classes.size() - 1);
    else if (key.starts_with("class_name.")) {
        if (const auto index = number<std::size_t>(key.substr(11)))
            s.rename_class(*index, value);
    } else if (key.starts_with("class.")) {
        if (const auto index = number<std::size_t>(key.substr(6));
            index && *index < s.classes.size())
            read_class(s.classes[*index], value);
    } else if (key == "crosshair_style")
        read_choice(s.crosshair_style, value, CrosshairStyle::Circle);
    else if (key == "crosshair_colour")
        read_choice(s.crosshair_colour, value, CrosshairColour::Red);
    else if (key == "ao")
        read_choice(saved.ao, value, Quality::High);
    else if (key == "shadows")
        read_choice(saved.shadows, value, Quality::High);
    else if (key == "fog")
        read_choice(saved.fog, value, Quality::High);
    else if (key.starts_with("pad.")) {
        for (std::size_t i = 0; i < kPadActionCount; ++i) {
            if (key.substr(4) != kPadActions[i].key)
                continue;
            for (std::size_t b = 0; b < std::size(kPadNames); ++b) {
                if (value == kPadNames[b]) {
                    s.pad_bindings[i] = static_cast<PadButton>(b);
                    return;
                }
            }
            return;
        }
    } else if (key.starts_with("bind.")) {
        for (std::size_t i = 0; i < kActionCount; ++i) {
            if (key.substr(5) == kActions[i].key) {
                if (auto binding =
                        find_binding([&](auto, std::string_view name) { return value == name; }))
                    s.bindings[i] = *binding;
                return;
            }
        }
    }
}

template <typename ActionType, typename Buttons>
std::optional<ActionType> find_conflict(ActionType action, const Buttons& buttons) {
    const auto index = static_cast<std::size_t>(action);
    if (index < buttons.size()) {
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            if (i != index && buttons[index] == buttons[i])
                return static_cast<ActionType>(i);
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<Quality> parse_quality(std::string_view name) {
    if (name == "off")
        return Quality::Off;
    if (name == "low")
        return Quality::Low;
    if (name == "high")
        return Quality::High;
    return std::nullopt;
}

void apply_touch_defaults(Settings& settings) {
    settings.touch_configured = true;
    settings.toggle_aim = true;
    settings.ao = Quality::Low;
    settings.shadows = Quality::Low;
    settings.fog = Quality::Low;
    settings.render_scale = 0.7f;
    settings.bloom = false;
    settings.fxaa = false;
}

bool offer_tutorial(Settings& settings) {
    return !std::exchange(settings.tutorial_offered, true);
}

void reset_preferences(Settings& settings, bool touch) {
    Settings defaults;
    defaults.touch_configured = settings.touch_configured;
    defaults.tutorial_offered = settings.tutorial_offered;
    if (touch)
        apply_touch_defaults(defaults);
    defaults.name = settings.name;
    defaults.last_ip = settings.last_ip;
    defaults.profile_secret = settings.profile_secret;
    defaults.last_match = settings.last_match;
    defaults.recent_players = settings.recent_players;
    defaults.recent_rooms = settings.recent_rooms;
    defaults.classes = settings.classes;
    defaults.class_names = settings.class_names;
    defaults.selected_class = settings.selected_class;
    defaults.bindings = settings.bindings;
    defaults.pad_bindings = settings.pad_bindings;
    settings = defaults;
}

bool Settings::remember_match(const RoomSettingsMsg& setup) {
    const SavedBotMatch candidate{setup.map, setup.mode, setup.bots, setup.skill};
    if (!valid_local_match(candidate) || last_match == candidate)
        return false;
    last_match = candidate;
    return true;
}

bool Settings::restore_match(RoomSettingsMsg& target,
                             std::span<const std::string> installed) const {
    // The menu keeps Zombies maps separate from the ordinary rotation.
    if (!last_match || !valid_local_match(*last_match) ||
        (last_match->mode != MatchMode::Zombies &&
         std::find(installed.begin(), installed.end(), last_match->map) == installed.end()))
        return false;
    target = {last_match->map, last_match->mode, last_match->bots, last_match->skill};
    adapt_house_rules(target.rules, target.mode);
    return true;
}

bool Settings::remember_player(std::string_view label) {
    return valid_text(label, kMaxNameLength) &&
           label.find_first_not_of(' ') != std::string_view::npos &&
           remember(recent_players, label);
}

bool Settings::remember_room(std::string_view code) {
    return valid_room_code(code) && remember(recent_rooms, code);
}

bool Settings::rename_class(std::size_t index, std::string_view label) {
    if (index >= classes.size() || !valid_class_name(label))
        return false;
    class_names[index] = label;
    return true;
}

bool Settings::duplicate_class(std::size_t from, std::size_t to) {
    if (from >= classes.size() || to >= classes.size() || from == to)
        return false;
    constexpr std::string_view suffix = " copy";
    const auto& source = class_names[from];
    // Make room for the suffix without cutting a UTF-8 character in half.
    auto end = kMaxClassNameLength - suffix.size();
    while (end > 0 && end < source.size() && (source[end] & 0xc0) == 0x80)
        --end;
    class_names[to] = source.substr(0, end).append(suffix);
    classes[to] = classes[from];
    selected_class = to;
    return true;
}

bool Settings::reset_class(std::size_t index) {
    if (index >= classes.size())
        return false;
    classes[index] = kDefaultClasses[index];
    class_names[index] = default_class_names()[index];
    return true;
}

PlayerClass Settings::spawn_class(std::optional<std::uint8_t> weapon) const {
    auto choice = classes[selected_class];
    if (weapon) {
        if (std::ranges::find(kPrimarySlots, *weapon) != kPrimarySlots.end() &&
            choice.primary != *weapon) {
            choice.primary = *weapon;
            choice.primary_parts = {};
        } else if (std::ranges::find(kSecondarySlots, *weapon) != kSecondarySlots.end() &&
                   choice.secondary != *weapon) {
            choice.secondary = *weapon;
            choice.secondary_parts = {};
        }
    }
    return choice;
}

bool ensure_profile(Settings& settings) {
    if (valid_profile_secret(settings.profile_secret))
        return false;
    std::array<std::uint8_t, kProfileSecretBytes> bytes{};
    settings.profile_secret.clear();
    if (!secure_random(bytes))
        return false;
    constexpr char hex[] = "0123456789abcdef";
    for (const auto byte : bytes) {
        settings.profile_secret += hex[byte >> 4];
        settings.profile_secret += hex[byte & 15];
    }
    return true;
}

std::array<Binding, kActionCount> Settings::default_bindings() {
    std::array<Binding, kActionCount> result{};
    for (std::size_t i = 0; i < kActionCount; ++i)
        result[i] = kActions[i].initial;
    return result;
}

std::string_view action_name(Action action) {
    return action < Action::Count ? kActions[static_cast<std::size_t>(action)].label : "";
}

std::string_view binding_name(Binding binding) {
    if (auto* key = std::get_if<Key>(&binding)) {
        const auto index = static_cast<std::size_t>(*key);
        return index < std::size(kKeyNames) ? kKeyNames[index] : "";
    }
    const auto index = static_cast<std::size_t>(std::get<MouseButton>(binding));
    return index < std::size(kMouseNames) ? kMouseNames[index] : "";
}

std::optional<Binding> pressed_binding(const eng::InputState& input) {
    return find_binding([&](auto button, std::string_view) { return input.was_pressed(button); });
}

bool Settings::held(const eng::InputState& input, Action action) const {
    return action < Action::Count && std::visit([&](auto button) { return input.is_down(button); },
                                                bindings[static_cast<std::size_t>(action)]);
}

bool Settings::pressed(const eng::InputState& input, Action action) const {
    return action < Action::Count &&
           std::visit([&](auto button) { return input.was_pressed(button); },
                      bindings[static_cast<std::size_t>(action)]);
}

std::optional<Action> Settings::conflict(Action action) const {
    return find_conflict(action, bindings);
}

void Settings::reset_binding(Action action) {
    const auto index = static_cast<std::size_t>(action);
    if (index < bindings.size())
        bindings[index] = kActions[index].initial;
}

std::array<PadButton, kPadActionCount> Settings::default_pad_bindings() {
    std::array<PadButton, kPadActionCount> result{};
    for (std::size_t i = 0; i < kPadActionCount; ++i)
        result[i] = kPadActions[i].initial;
    return result;
}

std::string_view action_name(PadAction action) {
    return action < PadAction::Count ? kPadActions[static_cast<std::size_t>(action)].label : "";
}

std::string_view binding_name(PadButton button) {
    return button < PadButton::kCount ? kPadNames[static_cast<std::size_t>(button)] : "";
}

std::optional<PadButton> pressed_pad_button(const eng::InputState& input) {
    for (std::size_t i = 0; i < std::size(kPadNames); ++i) {
        const auto button = static_cast<PadButton>(i);
        if (input.was_pressed(button))
            return button;
    }
    return std::nullopt;
}

bool Settings::held(const eng::InputState& input, PadAction action) const {
    return action < PadAction::Count &&
           input.is_down(pad_bindings[static_cast<std::size_t>(action)]);
}

bool Settings::pressed(const eng::InputState& input, PadAction action) const {
    return action < PadAction::Count &&
           input.was_pressed(pad_bindings[static_cast<std::size_t>(action)]);
}

std::optional<PadAction> Settings::conflict(PadAction action) const {
    return find_conflict(action, pad_bindings);
}

void Settings::reset_binding(PadAction action) {
    const auto index = static_cast<std::size_t>(action);
    if (index < pad_bindings.size())
        pad_bindings[index] = kPadActions[index].initial;
}

Settings parse_settings(std::string_view text) {
    Settings settings;
    SavedOverrides saved;
    bool legacy = true;
    bool saved_last_weapon = false;
    while (!text.empty()) {
        const auto nl = text.find('\n');
        auto line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (line.starts_with("bind.weapon6="))
            legacy = false;
        if (line.starts_with("bind.last_weapon="))
            saved_last_weapon = true;
        if (const auto eq = line.find('='); eq != std::string_view::npos)
            read_field(settings, saved, line.substr(0, eq), line.substr(eq + 1));
    }
    const auto fallback = settings.touch_configured ? Quality::Low : Quality::High;
    settings.ao = saved.ao.value_or(fallback);
    settings.shadows = saved.shadows.value_or(fallback);
    settings.fog = saved.fog.value_or(fallback);
    settings.hud.team_palette =
        saved.palette.value_or(static_cast<std::uint8_t>(saved.colourblind));
    if (!saved.aim)
        settings.toggle_aim = settings.touch_configured;
    if (!saved.scoped)
        settings.scoped_multiplier = settings.ads_multiplier;
    // Older saves wrote all bindings, including the two tactical defaults
    // now used for the pistol and LMG. Keep any custom tactical bindings.
    if (legacy) {
        auto& smoke = settings.bindings[static_cast<std::size_t>(Action::Smoke)];
        auto& flash = settings.bindings[static_cast<std::size_t>(Action::Flash)];
        if (smoke == Binding{Key::Num6})
            smoke = Key::Num9;
        if (flash == Binding{Key::Num7})
            flash = Key::Num0;
    }
    // Formerly F was free during play. Respect an existing custom bind
    // on upgrade, and leave deliberate conflicts in new saves alone.
    if (!saved_last_weapon && settings.conflict(Action::LastWeapon)) {
        const auto available = find_binding([&](auto button, std::string_view) {
            return std::find(settings.bindings.begin(), settings.bindings.end(), Binding{button}) ==
                   settings.bindings.end();
        });
        if (available)
            settings.bindings[static_cast<std::size_t>(Action::LastWeapon)] = *available;
    }
    return settings;
}

std::string serialize_settings(const Settings& settings) {
    std::string text;
    for (const auto& slider : kSliders)
        text += std::format("{}={}\n", slider.key, settings.*slider.member);
    for (const auto& toggle : kToggles)
        text += std::format("{}={}\n", toggle.key, static_cast<int>(settings.*toggle.member));
    const auto& hud = settings.hud;
    text +=
        std::format("hud_scale={}\nhud_opacity={}\nhud_minimal={}\nhud_performance={}\n", hud.scale,
                    hud.opacity, static_cast<int>(hud.minimal), static_cast<int>(hud.performance));
    text += std::format(
        "hud_team_palette={}\nhud_hit_colour={}\nhud_head_colour={}\nhud_kill_colour={}\n",
        hud.team_palette, hud.hit_colour, hud.head_colour, hud.kill_colour);
    for (std::size_t i = 0; i < hud.positions.size(); ++i)
        text += std::format("hud_position.{}={},{}\n", i, hud.positions[i].x, hud.positions[i].y);
    text += std::format("crosshair_style={}\ncrosshair_colour={}\n",
                        static_cast<int>(settings.crosshair_style),
                        static_cast<int>(settings.crosshair_colour));
    text += std::format("ao={}\nshadows={}\nfog={}\n", static_cast<int>(settings.ao),
                        static_cast<int>(settings.shadows), static_cast<int>(settings.fog));
    if (valid_text(settings.name, kMaxNameLength))
        text += std::format("name={}\n", settings.name);
    if (valid_text(settings.last_ip, kAddressCapacity - 1))
        text += std::format("last_ip={}\n", settings.last_ip);
    if (valid_profile_secret(settings.profile_secret))
        text += std::format("profile_secret={}\n", settings.profile_secret);
    if (const auto& match = settings.last_match; match && valid_local_match(*match))
        text += std::format("local_match={},{},{},{}\n", static_cast<int>(match->mode), match->bots,
                            match->skill, match->map);
    // Replaying oldest first rebuilds the most-recent-first order.
    for (auto it = settings.recent_players.rbegin(); it != settings.recent_players.rend(); ++it)
        if (valid_text(*it, kMaxNameLength))
            text += std::format("recent_player={}\n", *it);
    for (auto it = settings.recent_rooms.rbegin(); it != settings.recent_rooms.rend(); ++it)
        if (valid_room_code(*it))
            text += std::format("recent_room={}\n", *it);
    text += std::format("selected_class={}\n", settings.selected_class);
    for (std::size_t i = 0; i < settings.classes.size(); ++i) {
        if (valid_class_name(settings.class_names[i]))
            text += std::format("class_name.{}={}\n", i, settings.class_names[i]);
        const auto& choice = settings.classes[i];
        text += std::format("class.{}={},{},{},{}", i, choice.primary, choice.secondary,
                            static_cast<int>(choice.tactical), static_cast<int>(choice.perk));
        for (const auto& parts : {choice.primary_parts, choice.secondary_parts})
            text += std::format(",{},{},{},{}", static_cast<int>(parts.optic),
                                static_cast<int>(parts.muzzle), static_cast<int>(parts.grip),
                                static_cast<int>(parts.magazine));
        text += '\n';
    }
    for (std::size_t i = 0; i < kActionCount; ++i)
        text += std::format("bind.{}={}\n", kActions[i].key, binding_name(settings.bindings[i]));
    for (std::size_t i = 0; i < kPadActionCount; ++i)
        text +=
            std::format("pad.{}={}\n", kPadActions[i].key, binding_name(settings.pad_bindings[i]));
    return text;
}

}  // namespace game
