#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include <string_view>

#include "game/client/client_mode.h"
#include "game/client/hud_bindings.h"
#include "game/client/match_events.h"
#include "game/client/results_actions.h"
#include "game/shared/attachments.h"

namespace eng {
class AudioEngine;
struct Camera;
class InputState;
class PhysicsWorld;
}  // namespace eng

namespace game {

struct Arsenal;
struct ClientArgs;
class HighlightPlayback;
class Hotbar;
struct InputCommand;
struct Loadout;
struct MapMarkers;
class MatchAudio;
class MinimapView;
struct MoveConfig;
class NetClient;
class PingWheel;
struct PlayerState;
class ReplaySession;
struct ShopControls;
class SpectatorView;
class SurfRecords;
struct SurfRun;
class Theater;
struct TouchCircle;
class TouchInput;
struct Tutorial;

// The scene already rendered for this frame. Prompts use the player's aim,
// which can differ from the rendered view during aim kick or spectating.
struct HudView {
    const eng::Camera& camera;
    const eng::PhysicsWorld& world;
    const MapMarkers& markers;
    std::string_view map_path;
    const SurfRun& surf_run;
    const SurfRecords& surf_records;
    const PlayerState& player;
    const MoveConfig& movement;
    const Loadout& loadout;
    const Arsenal& arsenal;
    float yaw;
    float pitch;
    std::uint32_t open_doors;
    double render_tick;
    std::uint8_t watching;
};

struct HudVisibility {
    ClientMode mode;
    bool menu;
    bool debug;
    bool scores;
    bool flying;
    bool highlight;
    bool kill_cam;
    bool active_inputs;
};

// Draw the viewer's own score strip and playback controls. The session
// transition itself is owned by the frame loop.
bool draw_replay_controls(ReplaySession& playback, Theater& theater, const Settings& settings,
                          const eng::InputState& input);

// A single ImGui frame, in layer order. A null connection means practice,
// replay or preview. All borrowed data is consumed before the next tick.
class FrameHud {
public:
    FrameHud(HudView view, HudVisibility visibility, NetClient* net, HudBindings hints,
             const eng::InputState& input, const TouchInput& touch);
    void draw_map(MinimapView& minimap, const SpectatorView& spectator, const PingMarkers& pings,
                  bool chat_open, const ClientArgs& args) const;
    void draw_mode(const HighlightPlayback& highlight, const SpectatorView& spectator,
                   const PingMarkers& pings, const InputCommand& command, bool tutorial,
                   bool chat_open, const eng::AudioEngine* cue_source) const;
    ResultsAction draw_panels(const std::deque<KillFeedEntry>& feed, bool rating_order,
                              const HighlightPlayback& highlight, bool local, bool chat_open,
                              bool results_enabled, bool pad_view) const;
    void draw_chat(const ShopControls& shop, const std::deque<ChatEntry>& log, double time,
                   bool& open, bool& focus, std::span<char> buffer) const;
    void draw_feedback(const DamageCues& cues, const HitFeedback& hits) const;
    void draw_inventory(const Hotbar& hotbar, Attachment optic, float ads,
                        std::span<const DamageNumber> numbers, int kills, int deaths,
                        const Tutorial* tutorial, bool training_grenade) const;
    void draw_foreground(const PingWheel& wheel, const TouchCircle& menu_button,
                         const MatchAudio& audio, bool chat_open, bool local) const;

private:
    void draw_objectives(const InputCommand& command) const;
    void draw_door() const;
    void draw_sights(Attachment optic, float ads) const;

    HudView view_;
    HudVisibility visible_;
    NetClient* net_;
    HudBindings hints_;
    const eng::InputState& input_;
    const TouchInput& touch_;
    bool hardcore_;
    int first_vertex_;
};

}  // namespace game
