#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/net/transport.h"
#include "game/shared/bot.h"
#include "game/shared/player_class.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// Version 19 coalesces backlogged held inputs. Replaying those same
// arrivals through the earlier FIFO can produce a different simulation.
inline constexpr std::uint16_t kReplayVersion = 19;
inline constexpr std::size_t kMaxReplayBytes = 32u * 1024u * 1024u;
inline constexpr std::uint32_t kMaxReplayTicks = 2u * 60u * 60u * 60u;
inline constexpr std::size_t kMaxReplayEvents = 1'000'000;
inline constexpr std::size_t kMaxReplayMarks = 65'536;

// Players already in the room at the match boundary. Later arrivals are
// events. An alias is a replay-local stand-in for a profile secret.
struct ReplayPlayer {
    std::uint8_t id = 0;
    std::string name;
    glm::vec3 spawn{0.0f};
    bool bot = false;
    std::uint32_t peer = 0;
    Team team = Team::A;
    PlayerClass selected{};
    std::uint32_t sequence = 0;
    std::string alias{};
};

enum class ReplayControl : std::uint8_t {
    None,
    PauseA = 4,
    PauseB = 5,
    Resume = 6,
    BreakCover = 7,
    RestoreCover = 8,
    OpenDoor = 9,  // event.peer is the zero-based door index for both controls.
    CloseDoor = 10
};

struct ReplayEvent {
    std::uint32_t tick = 0;  // Last completed tick. Preserve arrival order within a tick.
    eng::NetEvent event;
    // Empty for network events, a name to add a bot, or "-" to remove the
    // bot in the slot indicated by event.peer.
    std::string add_bot{};
    ReplayControl control = ReplayControl::None;
    std::optional<std::uint16_t> team_a{};  // Only for balanced joins and warmup departures.
};

// Timeline hints only. The simulation computes its own kills and objectives.
struct ReplayMark {
    std::uint32_t tick = 0;
    bool kill = false;
    std::uint8_t player = kNoPlayer;
};

struct Replay {
    std::string map_path;
    MatchMode mode = MatchMode::Tdm;
    bool warmup = false;
    std::uint32_t start_tick = 0;
    std::uint32_t end_tick = 0;
    Arsenal arsenal;
    BotConfig bots;
    HouseRules rules{};
    std::vector<ReplayPlayer> players;
    std::vector<ReplayEvent> events;
    std::vector<ReplayMark> marks;
    std::uint32_t checksum = 0;
    std::size_t next_spawn = 0;
    bool overtime = false;
    bool restarted = false;  // The first tick has already run update_match().
    // Zombies only: the round a run starts from, and the measurement crowd
    // (0 for none). Both change the horde, so playback must use them.
    std::uint16_t zombie_round = 1;
    std::uint8_t zombie_crowd = 0;
    std::uint32_t open_doors = 0;  // Door state at start_tick.
};

bool valid_replay_map(std::string_view path);
bool valid_replay_message(std::span<const std::uint8_t> data);

// Invalid or oversized recordings yield an empty buffer on encode and
// nullopt on decode. Never return a partial match.
std::vector<std::uint8_t> encode_replay(const Replay& replay);
std::optional<Replay> decode_replay(std::span<const std::uint8_t> bytes);
bool write_replay_file(const std::filesystem::path& path, const Replay& replay);
std::optional<Replay> read_replay_file(const std::filesystem::path& path);

}  // namespace game
