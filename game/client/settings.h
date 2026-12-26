#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

#include "engine/platform/input.h"
#include "game/client/hud_settings.h"
#include "game/shared/player_class.h"
#include "game/shared/protocol.h"

namespace game {

inline constexpr std::size_t kAddressCapacity = 256;
inline constexpr std::size_t kMaxClassNameLength = 20;  // UTF-8 bytes, excluding the terminator

enum class CrosshairStyle { Cross, Dot, Circle };
enum class CrosshairColour { White, Green, Cyan, Yellow, Red };
enum class Quality { Off, Low, High };
std::optional<Quality> parse_quality(std::string_view name);

enum class Action : std::uint8_t {
    Forward,
    Back,
    Left,
    Right,
    Jump,
    Sprint,
    Crouch,
    Fire,
    Aim,
    Reload,
    Grenade,
    Tactical,
    Use,
    Streak,
    Scoreboard,
    Chat,
    Weapon1,
    Weapon2,
    Weapon3,
    Weapon4,
    Weapon5,
    Weapon6,
    Weapon7,
    Weapon8,
    Smoke,
    Flash,
    PushToTalk,
    NextClass,
    Ping,
    PingAlt,
    Spray,
    LastWeapon,
    Count,
};

inline constexpr std::size_t kActionCount = static_cast<std::size_t>(Action::Count);
using Binding = std::variant<eng::Key, eng::MouseButton>;

// The controller has a single tap/hold action for reload and use, and a
// cycle action instead of individual weapon slots. Keep its bindings independent.
enum class PadAction : std::uint8_t {
    Sprint,
    Fire,
    Aim,
    Jump,
    Crouch,
    Interact,
    Cycle,
    Grenade,
    Tactical,
    Streak,
    Menu,
    NextClass,
    Count
};
inline constexpr std::size_t kPadActionCount = static_cast<std::size_t>(PadAction::Count);

std::string_view action_name(Action action);
std::string_view binding_name(Binding binding);
std::optional<Binding> pressed_binding(const eng::InputState& input);
std::string_view action_name(PadAction action);
std::string_view binding_name(eng::PadButton button);
std::optional<eng::PadButton> pressed_pad_button(const eng::InputState& input);

// Keep only the local choices. No server address, invite or identity is
// needed to start the same bot match.
struct SavedBotMatch {
    std::string map;
    MatchMode mode = MatchMode::Tdm;
    std::uint8_t bots = 5;
    std::uint8_t skill = 1;
    bool operator==(const SavedBotMatch&) const = default;
};

struct Settings {
    float sensitivity = 0.002f;      // radians per pixel
    float touch_sensitivity = 1.0f;  // multiplier for a drag on the look side
    bool touch_configured = false;
    bool tutorial_offered = false;
    float ads_multiplier = 1.0f;
    float scoped_multiplier = 1.0f;
    bool toggle_aim = false;
    bool toggle_crouch = false;
    bool auto_sprint = false;
    bool auto_switch = false;
    bool invert_y = false;
    float fov_degrees = 70.0f;
    float volume = 1.0f;
    float effects_volume = 1.0f;
    float voice_volume = 1.0f;
    float music_volume = 0.25f;
    float announcer_volume = 0.6f;
    std::string name = "player";
    std::string last_ip = "127.0.0.1";
    std::string profile_secret;  // Bearer token. Only expose on explicit request.
    std::optional<SavedBotMatch> last_match;
    std::array<std::string, 6> recent_players{};
    std::array<std::string, 4> recent_rooms{};
    bool remember_match(const RoomSettingsMsg& setup);
    bool restore_match(RoomSettingsMsg& target, std::span<const std::string> installed) const;
    bool remember_player(std::string_view label);
    bool remember_room(std::string_view code);
    std::array<PlayerClass, kDefaultClasses.size()> classes = kDefaultClasses;
    // Local labels never travel with a spawn request.
    static std::array<std::string, kDefaultClasses.size()> default_class_names() {
        return {"Class 1", "Class 2", "Class 3"};
    }
    std::array<std::string, kDefaultClasses.size()> class_names = default_class_names();
    std::size_t selected_class = 0;
    bool rename_class(std::size_t index, std::string_view label);
    bool duplicate_class(std::size_t from, std::size_t to);
    bool reset_class(std::size_t index);
    // --weapon can override one weapon for a test run without editing the save.
    PlayerClass spawn_class(std::optional<std::uint8_t> weapon = {}) const;
    CrosshairStyle crosshair_style = CrosshairStyle::Cross;
    CrosshairColour crosshair_colour = CrosshairColour::White;
    float crosshair_size = 1.0f;
    HudSettings hud{};
    bool sound_cues = false;
    bool minimap = true;
    bool minimap_rotate = true;
    float minimap_size = 1.0f;
    float minimap_zoom = 1.0f;
    Quality ao = Quality::High;
    Quality shadows = Quality::High;
    Quality fog = Quality::High;
    bool bloom = true;
    bool fxaa = true;
    float render_scale = 1.0f;
    std::array<Binding, kActionCount> bindings = default_bindings();
    float pad_sensitivity = 180.0f;  // degrees per second at full deflection
    float pad_curve = 1.8f;
    float pad_inner = 0.15f;
    float pad_outer = 0.05f;
    bool pad_swap_sticks = false;
    std::array<eng::PadButton, kPadActionCount> pad_bindings = default_pad_bindings();

    static std::array<Binding, kActionCount> default_bindings();
    void reset_binding(Action action);
    bool held(const eng::InputState& input, Action action) const;
    bool pressed(const eng::InputState& input, Action action) const;
    std::optional<Action> conflict(Action action) const;
    static std::array<eng::PadButton, kPadActionCount> default_pad_bindings();
    void reset_binding(PadAction action);
    bool held(const eng::InputState& input, PadAction action) const;
    bool pressed(const eng::InputState& input, PadAction action) const;
    std::optional<PadAction> conflict(PadAction action) const;
    bool operator==(const Settings&) const = default;
};

// Applied once on the first touch launch and when restoring defaults on a phone.
void apply_touch_defaults(Settings& settings);
// Mark the first lobby visit when the offer can actually be shown.
bool offer_tutorial(Settings& settings);
// Keep first-run flags, identity, last server, classes and bindings across a reset.
void reset_preferences(Settings& settings, bool touch);
// Returns true only when a new code was created and needs saving.
bool ensure_profile(Settings& settings);

// Both storage backends use the same line-oriented format and validation.
Settings parse_settings(std::string_view text);
std::string serialize_settings(const Settings& settings);

}  // namespace game
