#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "engine/net/transport.h"
#include "game/client/settings.h"
#include "game/shared/protocol.h"

namespace game {

struct ClientArgs {
    std::optional<double> run_seconds;
    bool editor = false;
    bool surf = false;
    int bots = 0;
    MatchMode bot_mode = MatchMode::Tdm;
    std::optional<std::string> connect_host;  // online mode when set
    std::uint16_t port = 7777;
    std::string name = "player";
    std::optional<std::string> room;
    bool party = false;
    bool create_private = false;
    std::optional<std::string> watch;
    std::uint32_t watch_room = 0;
    std::string error;
    bool vsync = true;          // --no-vsync: automated multi-window runs must not
                                // block on swap (macOS throttles occluded windows)
    eng::NetSimConfig net_sim;  // --fake-latency/--fake-jitter/--fake-loss
    // Automated-verification hooks (harmless in normal play):
    std::optional<std::uint32_t> preview_doors;
    std::optional<std::uint32_t> preview_tick;
    bool auto_door = false;
    bool screenshot_phone = false;
    bool screenshot_minimap = false;
    bool minimap_trace = false;
    bool auto_fire = false;        // pull the trigger every other tick
    bool auto_ping = false;        // hold the wheel from 1 to 3 s and release on Defend here
    bool results_capture = false;  // Native short bot match, capture after the highlight.
    bool scoreboard = false;       // hold the scoreboard open for a screenshot
    // --aim: hold the sights up. Exists for the same reason --auto-fire
    // does: aim down sights changes the FOV, the cone and the reticle,
    // and none of that could be captured in a screenshot without a way
    // to hold the right mouse button from a command line.
    bool aim = false;
    bool auto_walk = false;  // hold W: bob needs distance actually travelled
    // --grenade SECONDS: pull the pin one second in, hold for SECONDS, throw.
    // Exists for the same reason --aim and --auto-fire do: a grenade needs a
    // held button AND a release, and neither can be produced from a command
    // line without this. ONLINE ONLY, and that is not an oversight -- grenades
    // are server-owned and offline practice has no server to own them.
    std::optional<double> grenade_cook;
    bool tactical = false;  // --tactical throws one second after joining
    std::optional<Attachments> parts;
    std::optional<std::uint8_t> weapon;           // start on this slot (1-based, as the keys are)
    std::optional<float> fixed_yaw;               // lock the view yaw (radians)
    std::optional<float> fixed_pitch;             // lock the view pitch (radians, + is up)
    std::optional<Quality> quality;               // override AO, shadows and fog for this run
    std::optional<std::string> tutorial_capture;  // Native scripted walkthrough directory.
    std::optional<std::string> screenshot;        // PNG written on the final frame
    // --screenshot-at S: write the PNG at S seconds instead of on the final
    // frame. Without it, anything that only exists DURING a transition -- the
    // sights rising, a map rotating, a reload arcing, a weapon coming up --
    // could not be captured at all, because --screenshot only ever caught the
    // frame the run ended on, by which time every transition has finished.
    std::optional<double> screenshot_at;
    std::optional<std::string> screenshot_burst;  // Prefix for eight consecutive native frames.
    std::optional<std::string> screenshot_marker;
    std::optional<std::string> screenshot_zombie;
    std::optional<std::string> screenshot_players;  // A pair of kit characters at a fixed pose.
    bool frame_study = false;
    bool study_before = false;
    bool horde_benchmark = false;            // fixed camera and 48 actors in an empty courtyard
    bool zombie_baseline = false;            // compare against the original per-character path
    std::optional<std::string> replay_path;  // --replay: watch a recording
    bool audio_trace = false;                // dump every spatialized sound
    bool sound_cues = false;                 // show visual sound cues for this run
    // Geometry is loaded before the menu for offline practice and the fallback backdrop.
    // So the map has to be chosen before the server can be asked which one it
    // is running; a mismatch is caught at the welcome instead.
    std::string map = "maps/arena01.glb";  // --map

    // An offline Zombies run can have zero bot teammates. A join link
    // with no bot count still goes to the server named by the link.
    bool start_local_match() const {
        return bots > 0 || (bot_mode == MatchMode::Zombies && !connect_host && !watch && !room &&
                            !create_private && !replay_path && !editor);
    }
};

ClientArgs parse_client_args(int argc, char** argv);
std::string server_host(std::string_view address, std::uint16_t& port);
bool valid_server_address(const std::string& host, std::uint16_t port);
std::string lobby_address(const std::string& saved);
std::string invite_link(const std::string& code, const std::string& address);

}  // namespace game
