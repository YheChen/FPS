#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

// Match recording and playback.
//
// A replay stores consumed inputs, spawns and external impulses. The simulation is
// already deterministic (advance_player is a pure function of state + command,
// and game/shared/rng.h is a pure hash), so replaying the same inputs through
// the same code reproduces the match exactly. Recording every position would be
// larger, would drift out of sync with the code that produced them, and would
// quietly stop being a check on determinism at all.
//
// That property is the point: a replay that diverges is a determinism bug, and
// the test suite uses one as exactly that regression test.
//
// Cosmetic systems (particles, character animation) deliberately run on the
// render clock with their own RNG, so they are neither recorded nor replayed.
namespace game {

// Version 4 adds an optional spawn reset to the v3 command flags.
inline constexpr std::uint16_t kReplayVersion = 4;

// Guards against a corrupt header asking for a huge allocation.
inline constexpr std::uint32_t kMaxReplayFrames = 60u * 60u * 60u;  // one hour at 60 Hz

struct ReplayPlayer {
    std::uint8_t id = 0;
    std::string name;
    glm::vec3 spawn{0.0f};
};

struct ReplayCommand {
    std::uint8_t player_id = 0;
    InputCommand command;
    // The server resolves impacts after every player has moved this tick.
    glm::vec3 impulse{0.0f};
    // Reinitialise movement before this command, e.g. on a revive or when
    // a new enemy joins a wave through an earlier enemy's slot.
    std::optional<glm::vec3> reset_position = std::nullopt;
};

void apply_impulse(PlayerState& player, const glm::vec3& impulse);
TraversalEvent advance_replay_player(PlayerState& player, const ReplayCommand& entry,
                                     eng::CharacterController& controller, eng::PhysicsWorld& world,
                                     const Traversal& traversal = {});

// Every input the server applied on one tick. Ticks are stored explicitly
// rather than implied by position, so a frame where nobody sent input is
// still representable and gaps are detectable.
struct ReplayFrame {
    std::uint32_t tick = 0;
    std::vector<ReplayCommand> commands;
};

struct Replay {
    std::string map_path;
    std::uint16_t tick_rate_hz = 60;
    std::vector<ReplayPlayer> players;
    std::vector<ReplayFrame> frames;

    const ReplayPlayer* find_player(std::uint8_t id) const;
};

// Same explicit little-endian encoding as the wire protocol, and decoded with
// the same hostile-input discipline: a truncated, corrupt or hand-edited file
// yields nullopt rather than a half-built Replay.
std::vector<std::uint8_t> encode_replay(const Replay& replay);
std::optional<Replay> decode_replay(std::span<const std::uint8_t> bytes);

bool write_replay_file(const std::filesystem::path& path, const Replay& replay);
std::optional<Replay> read_replay_file(const std::filesystem::path& path);

// Accumulates a Replay while a match runs. Inert until begin() is called, so
// the server can construct one unconditionally and only arm it when asked.
class ReplayRecorder {
public:
    void begin(std::string map_path, std::uint16_t tick_rate_hz);
    bool recording() const { return recording_; }

    // A repeated id updates its header only until its first command. After
    // that, preserve the original spawn and record a reset for the new life.
    void add_player(std::uint8_t id, std::string name, const glm::vec3& spawn);
    void reset_player(std::uint8_t id, glm::vec3 position);

    // Records one applied input. Commands for the same tick are grouped;
    // ticks must not go backwards (an out-of-order tick is dropped, since
    // replaying it would not reproduce what the server actually did).
    void record(std::uint32_t tick, std::uint8_t player_id, const InputCommand& command);

    void record_impulse(std::uint32_t tick, std::uint8_t player_id, const glm::vec3& impulse);

    const Replay& replay() const { return replay_; }
    std::size_t frame_count() const { return replay_.frames.size(); }

private:
    Replay replay_;
    std::array<bool, kMaxPlayers> started_{};
    std::array<std::optional<glm::vec3>, kMaxPlayers> pending_reset_{};
    bool recording_ = false;
};

}  // namespace game
