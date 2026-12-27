#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/net/byte_buffer.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/hitscan.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/kill_cam.h"
#include "game/shared/player_class.h"
#include "game/shared/player_movement.h"
#include "game/shared/rating.h"
#include "game/shared/traversal.h"
#include "game/shared/weapon.h"

// Wire protocol (docs/packet-format.md is the human-readable spec; keep in
// sync). Every message begins with a MessageType byte. Deserializers
// validate everything: lengths, ranges, float finiteness. A deserializer
// returning nullopt means "hostile or corrupt packet - drop it".
namespace game {

inline constexpr std::uint16_t kProtocolVersion = 59;
inline constexpr std::uint8_t kMaxPlayers = 16;
inline constexpr std::uint8_t kMaxSpectators = 16;
inline constexpr std::size_t kMaxPickups = 16;
inline constexpr std::size_t kMaxNameLength = 16;
inline constexpr int kSnapshotDivisor = 3;           // 60 Hz ticks -> 20 Hz snapshots
inline constexpr std::size_t kSnapshotHistory = 32;  // per recipient, after visibility filtering
inline constexpr std::size_t kInputRedundancy = 3;
inline constexpr std::uint32_t kMaxInputAhead = 64;  // seq window

// All 32 bits are legal on the wire. Check against the loaded map before
// applying a snapshot or replay to its collision geometry.
constexpr bool valid_door_mask(std::uint32_t mask, std::size_t door_count) {
    return door_count <= kMaxDoors && (door_count == kMaxDoors || (mask >> door_count) == 0);
}

enum class MessageType : std::uint8_t {
    ClientHello = 1,
    ServerWelcome = 2,
    ServerReject = 3,
    PlayerJoined = 4,
    PlayerLeft = 5,
    Input = 6,
    Snapshot = 7,
    // Combat (stage 3), all server -> client, reliable:
    FireEvent = 8,
    PlayerDamaged = 9,
    PlayerDied = 10,
    PlayerRespawned = 11,
    ScoreUpdate = 12,
    MatchState = 13,
    WeaponStatus = 14,
    // Career stats that outlive the match (M29), server -> client,
    // reliable. Pushed after the welcome and again at match end; the
    // client never asks for it, so there is no request to rate-limit.
    Leaderboard = 15,
    // Killcam (M30), server -> the victim only, reliable, on death.
    // Unicast rather than broadcast: it is the one message in the
    // protocol addressed to a single player about their own death.
    KillCam = 16,
    // WebRTC signalling (M19b). These ride the WebSocket connection, which
    // for a WebRTC client exists only to negotiate: once the DataChannel
    // opens, every byte of game traffic moves to it and nothing is sent
    // over the socket again.
    //
    // They are the only messages in the protocol that the game layer never
    // sees. A signalling router in front of ServerGame consumes them,
    // because ServerGame has no business knowing which transports exist --
    // and one reaching it would be counted as malformed and eventually kick
    // the client.
    RtcOffer = 17,      // client -> server, SDP
    RtcAnswer = 18,     // server -> client, SDP
    RtcCandidate = 19,  // both ways, ICE candidate + media id
    // Text chat (M50). Sanitize the text a player types before relay.
    ChatSend = 20,     // client -> server, what the player typed
    ChatMessage = 21,  // server -> players or spectators in the room, stamped with the sender
    // Map rotation (M51), server -> everyone, reliable, at match end.
    //
    // The client loads geometry BEFORE it connects and refuses a server on a
    // different map, so this is the one message that asks it to rebuild the
    // world it is standing in rather than just to draw something new.
    MapChange = 22,
    // Grenades (M55), server -> everyone.
    //
    // Two messages because they answer different questions and want different
    // delivery. GrenadeState is where the things ARE, sent unreliably at the
    // snapshot rate like any other moving object -- a dropped one is corrected
    // 50 ms later. GrenadeExploded is that a blast HAPPENED, sent reliably:
    // it is the only frame that matters and there is no later update to fix a
    // missed one, so a client that lost it would see a grenade vanish in
    // silence next to a player who suddenly died.
    GrenadeState = 23,
    GrenadeExploded = 24,
    ObjectiveEvent = 25,
    HitConfirm = 26,
    MatchSummary = 27,
    VoteCast = 28,
    VoteTally = 29,
    Flashed = 30,
    Highlight = 31,
    VoiceFrame = 32,         // both ways, unreliable
    VoiceMute = 33,          // client -> server, reliable
    RoomSettings = 34,       // private room creator -> server, reliable
    RoomInfo = 35,           // server -> private room members, reliable
    ProfileProgress = 36,    // server -> room, reliable on join and XP awards
    RocketExploded = 37,     // server -> everyone, reliable on impact
    ClassChoice = 38,        // client -> server, reliable for the next spawn
    PingRequest = 39,        // client -> server, reliable
    Ping = 40,               // server -> sender's team, reliable
    MapChunk = 41,           // custom map upload or download, reliable
    CompetitionAction = 42,  // private room player -> server, reliable
    CompetitionState = 43,   // server -> private room members, reliable
    ChallengeProgress = 44,  // server -> profile owner, reliable
    EquipCosmetics = 45,     // player -> server, reliable
    SprayRequest = 46,       // player -> server, reliable, uses last authoritative aim
    SprayPlaced = 47,        // server -> nearby clients, reliable
    ReportPlayer = 48,       // player -> server, reliable
    AdminRequest = 49,       // admin -> server, reliable
    AdminPage = 50,          // server -> requesting admin, reliable
    ModerationNotice = 51,   // server -> affected player, reliable
    LibraryRequest = 52,     // player -> server, reliable
    LibraryPage = 53,        // server -> requesting player, reliable
    LibraryResult = 54,      // server -> requesting player, reliable
    DeathRecap = 55,         // server -> victim only, reliable
    PartyAction = 56,        // private room player -> server, reliable
    PartyState = 57,         // server -> private room players, reliable
};

// The highest value read_message_type will accept, written ONCE and next to
// the enum it bounds.
//
// It used to be spelled out inside read_message_type and again in the test,
// and M55 found what that costs: two new message types were added and BOTH
// copies were left saying MapChange, so the reader silently refused every
// grenade message while the test that exists to catch exactly this passed --
// it compares the two copies, and two stale copies agree.
//
// The durable guard is not this constant, it is a round-trip test per
// message: a message whose type the reader rejects cannot decode, and its
// round-trip test says so immediately.
inline constexpr MessageType kLastMessageType = MessageType::PartyState;

// An SDP session description runs to a couple of kilobytes, the reason
// long_str exists. A candidate line is short.
inline constexpr std::size_t kMaxSdpLength = 8192;
inline constexpr std::size_t kMaxCandidateLength = 512;
inline constexpr std::size_t kMaxMidLength = 64;

struct RtcOfferMsg {
    std::string sdp;
};

struct RtcAnswerMsg {
    std::string sdp;
};

struct RtcCandidateMsg {
    std::string candidate;
    std::string mid;  // which media section the candidate belongs to
};

// Each leaderboard order has its own row cap.
inline constexpr std::size_t kLeaderboardSize = 10;

inline constexpr std::uint8_t kNoPlayer = 255;  // "no player" id (world/none)

// One 20 ms Opus packet. The server checks the envelope and supplies the
// speaker ID from the connection. Only the receiving client decodes audio.
inline constexpr std::size_t kMaxVoiceBytes = 100;

struct VoiceFrameMsg {
    std::uint8_t player_id = kNoPlayer;  // kNoPlayer on upload, actual speaker on relay
    std::uint16_t sequence = 0;
    std::vector<std::uint8_t> opus;
};

struct VoiceMuteMsg {
    std::uint8_t player_id = kNoPlayer;
    bool muted = false;
};

// Long enough for a sentence, short enough that a full lobby spamming the cap
// is still a rounding error against one snapshot.
inline constexpr std::size_t kMaxChatLength = 120;

struct ChatSendMsg {
    std::string text;
};

// The sender is the SERVER's answer, never the client's: a player id the
// server filled in from the connection it arrived on. A client that could
// name its own sender could put words in another player's mouth.
// kNoPlayer denotes a server announcement or a server-labelled spectator chat line.
struct ChatMessageMsg {
    std::uint8_t sender = kNoPlayer;
    std::string text;
};

// The player chooses the words. Only the server resolves the target and
// position, even for the "Enemy here" callout.
enum class Callout : std::uint8_t { Auto, Enemy, Defend, Help, OnMyWay };
enum class PingKind : std::uint8_t { Location, Enemy, Pickup, Objective };
inline constexpr std::size_t kMaxLivePings = 3;  // Per sender.

struct PingRequestMsg {
    Callout callout = Callout::Auto;
};

struct PingMsg {
    std::uint8_t player = 0;  // Sender. An enemy ping never identifies its target.
    Callout callout = Callout::Auto;
    PingKind kind = PingKind::Location;
    glm::vec3 position{0.0f};
};

constexpr std::uint32_t ping_duration_ticks(PingKind kind) {
    return kind == PingKind::Enemy ? 3u * 60u : 8u * 60u;
}

// Strips what must never reach a renderer or a log, and truncates to the cap.
// Returns an empty string when nothing printable survives -- the caller drops
// those rather than broadcasting a blank line.
//
// Control characters are removed rather than escaped: a newline would let one
// message forge several lines in the chat log (and in the server's log), and
// an ESC could rewrite a terminal that is tailing journalctl. Truncation is
// by BYTES and deliberately does not split a UTF-8 sequence.
std::string sanitize_chat(std::string_view text);

// The map the next match will be played on. Sent to everyone at the moment
// the rotation advances, before any snapshot describing positions in it: a
// client that stepped a player through the OLD collision using the NEW
// server positions would fall through the floor.
struct MapChangeMsg {
    std::string map;  // e.g. "maps/arena02.glb"
};

// Which side a player is on (M52). TWO teams, and deliberately not N: two is
// what a spare snapshot bit buys, what the arena's spawn layout supports, and
// what "team deathmatch" means. A third team would be a different mode with a
// different scoreboard, not a bigger enum.
enum class Team : std::uint8_t { A = 0, B = 1 };

enum class MatchMode : std::uint8_t {
    Ffa,
    Tdm,
    Ctf,
    Domination,
    Search,
    GunGame,
    KillConfirmed,
    Hardpoint,
    Survival,
    Infected,
    Oitc,
    // M104. A private 1v1: one life a round, the same weapon for both sides.
    Duel,
    // M126. Co-op: up to eight players hold out against rounds of zombies.
    Zombies
};
inline constexpr MatchMode kLastMatchMode = MatchMode::Zombies;

// Co-op modes: one team against the server, no respawn inside a wave or
// round, teammates revive the downed, and the run ends when nobody stands.
constexpr bool coop_mode(MatchMode mode) {
    return mode == MatchMode::Survival || mode == MatchMode::Zombies;
}

constexpr bool free_for_all(MatchMode mode) {
    return mode == MatchMode::Ffa || mode == MatchMode::GunGame || mode == MatchMode::Oitc;
}

// Modes played in rounds with no respawn inside a round. They share the
// RoundView snapshot section, the freeze at round start and the result pause.
constexpr bool round_mode(MatchMode mode) {
    return mode == MatchMode::Search || mode == MatchMode::Duel;
}

constexpr bool party_mode(MatchMode mode) {
    return mode == MatchMode::Infected || mode == MatchMode::Oitc;
}

// Infected uses the existing team B flag for the knife-only role. In One
// in the Chamber deaths count against lives in the reliable score updates.
inline constexpr std::uint8_t kInfectedWeapons = 1u << kKnifeSlot;
inline constexpr std::uint8_t kChamberWeapons = (1u << kPistolSlot) | (1u << kKnifeSlot);
inline constexpr std::uint8_t kInfectedHealth = 150;
inline constexpr std::uint8_t kChamberLives = 3;

enum class FlagStatus : std::uint8_t { Home, Carried, Dropped };

inline constexpr std::uint16_t kFlagReturnTicks = 20 * 60;
inline constexpr std::uint16_t kPointCaptureTicks = 3 * 60;
inline constexpr std::size_t kMaxTags = 24;
inline constexpr std::uint16_t kTagLifetimeTicks = 30 * 60;
inline constexpr std::size_t kMaxHills = 16;
inline constexpr std::uint16_t kHillTicks = 60 * 60;
inline constexpr std::uint16_t kHillWarningTicks = 10 * 60;

struct FlagState {
    FlagStatus status = FlagStatus::Home;
    std::uint8_t carrier = kNoPlayer;
    glm::vec3 position{0.0f};
    std::uint16_t return_ticks = 0;
    bool operator==(const FlagState&) const = default;
};

struct PointState {
    glm::vec3 position{0.0f};
    // Team A/B or kNoPlayer for an unowned point or idle capture.
    std::uint8_t owner = kNoPlayer;
    std::uint8_t capturing = kNoPlayer;
    std::uint16_t progress = 0;
    bool contested = false;
    bool operator==(const PointState&) const = default;
};

struct KillTag {
    Team team = Team::A;  // The victim's team can deny this tag.
    glm::vec3 position{0.0f};
    std::uint16_t ticks = kTagLifetimeTicks;
    bool operator==(const KillTag&) const = default;
};

// The snapshot carries only the fields used by its mode.
struct ObjectiveState {
    MatchMode mode = MatchMode::Tdm;
    std::array<FlagState, 2> flags{};
    std::array<PointState, 3> points{};
    std::array<std::uint8_t, kMaxPlayers> rungs{};  // Zero-based, indexed by player id.
    std::vector<KillTag> tags{};
    PointState hill{};  // Position, owner and contested only.
    std::uint8_t hill_index = 0;
    std::uint16_t hill_ticks = kHillTicks;
    glm::vec3 next_hill{0.0f};  // Only sent in the last ten seconds.
    std::array<std::uint16_t, kMaxPlayers> objective_counts{};  // Tags, hill seconds or revives.
    bool operator==(const ObjectiveState&) const = default;
};

enum class ObjectiveKind : std::uint8_t {
    Taken,
    Dropped,
    Returned,
    Captured,
    PointCaptured,
    Confirmed,
    Denied,
    HillChanged,
    Promoted,
    Demoted
};

struct ObjectiveEventMsg {
    ObjectiveKind kind = ObjectiveKind::Taken;
    std::uint8_t index = 0;  // Flag/tag team, point/hill index or new rung.
    std::uint8_t player = kNoPlayer;
    Team team = Team::A;
};

constexpr Team other_team(Team team) {
    return team == Team::A ? Team::B : Team::A;
}
constexpr const char* team_name(Team team) {
    return team == Team::A ? "A" : "B";
}

// Snapshot player flags.
inline constexpr std::uint8_t kFlagOnGround = 1u << 0;
inline constexpr std::uint8_t kFlagAlive = 1u << 1;
inline constexpr std::uint8_t kFlagCrouching = 1u << 2;
// Team B when set, team A when clear. Team rides EVERY snapshot rather than
// only the join message, because a player who missed a PlayerJoined -- or who
// was rebalanced between matches -- would otherwise be shooting at the wrong
// colour until they reconnected. One bit, and it is always current.
inline constexpr std::uint8_t kFlagTeamB = 1u << 3;
inline constexpr std::uint8_t kFlagSprinting = 1u << 4;

enum class RejectReason : std::uint8_t {
    VersionMismatch = 1,
    ServerFull = 2,
    BadName = 3,
    RoomNotFound = 4,
    Banned = 5,
    BadProfile = 6,
    ProfileInUse = 7,
    BadClass = 8,
    SpectatorsOff = 9,
};

// For logs, and for the one refusal a player is actually shown. "reason 1" in
// a log is a number someone has to go look up.
constexpr const char* reject_reason_name(RejectReason reason) {
    switch (reason) {
        case RejectReason::VersionMismatch:
            return "version mismatch";
        case RejectReason::ServerFull:
            return "server full";
        case RejectReason::BadName:
            return "bad name";
        case RejectReason::RoomNotFound:
            return "room not found";
        case RejectReason::Banned:
            return "banned by server";
        case RejectReason::BadProfile:
            return "invalid profile code";
        case RejectReason::ProfileInUse:
            return "profile already connected";
        case RejectReason::BadClass:
            return "invalid class";
        case RejectReason::SpectatorsOff:
            return "spectators disabled";
    }
    return "unknown";
}

inline constexpr std::size_t kRoomCodeLength = 4;
inline constexpr std::string_view kRoomAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ";
bool valid_room_code(std::string_view code);

inline constexpr std::uint8_t kProfileSecretBytes = 16;
inline constexpr std::size_t kProfileSecretLength = 2 * kProfileSecretBytes;
bool valid_profile_secret(std::string_view secret);

struct ClientHello {
    std::string name;       // 1..16 bytes
    std::string room = {};  // Empty for Quick Play or creation.
    bool create_private = false;
    std::string secret{};        // 32 lowercase hex digits, empty for guests. Never log this.
    PlayerClass player_class{};  // Apply at the first spawn, even when joining a live match.
    bool spectator = false;
    std::uint32_t watch_room = 0;  // Public room id. Zero for auto selection or a private code.
};

inline constexpr std::uint32_t kClassChoiceCooldownTicks = 15;

struct ClassChoiceMsg {
    PlayerClass choice{};
};

// The server checks ownership, match phase, map availability and capacity.
struct RoomSettingsMsg {
    std::string map;
    MatchMode mode = MatchMode::Tdm;
    std::uint8_t bots = 0;
    std::uint8_t skill = 1;  // BotSkill::Normal
    bool spectators = true;
    bool ready_up = false;
    std::uint8_t best_of = 0;  // 0 disables series play, otherwise 1, 3 or 5.
    bool overtime = false;
    bool pauses = false;
    HouseRules rules{};
};

struct RoomInfoMsg {
    std::string code;
    bool owner = false;  // True only for the recipient who created this room.
    RoomSettingsMsg settings;
};

// Party readiness is separate from tournament ready-up. Only the server
// chooses the acting peer and which party members can follow a group exit.
enum class PartyAction : std::uint8_t {
    Join,
    Ready,
    Leave,
    LeaveTogether,
    PlayAgain,
    ReturnToLobby
};

struct PartyActionMsg {
    PartyAction action = PartyAction::Join;
};

struct PartyMember {
    std::uint32_t peer = 0;  // Human identity from PlayerJoined, stable across a room reset.
    bool ready = false;
    bool operator==(const PartyMember&) const = default;
};

struct PartyStateMsg {
    std::vector<PartyMember> members;
    bool return_to_lobby = false;  // Empty roster, sent only to those leaving together.
    bool in_lobby = false;         // The party remains connected to the private room between games.
};

inline constexpr std::uint8_t kMaxSeriesMaps = 16;
inline constexpr std::uint8_t kPausesPerMap = 2;
inline constexpr std::uint16_t kPauseTicks = 60 * 60;

// The server determines who acted, their team and whether a map is a ban or pick.
enum class CompetitionAction : std::uint8_t { Ready, Map, Pause, Resume };

struct CompetitionActionMsg {
    CompetitionAction action = CompetitionAction::Ready;
    std::uint8_t map = 0;  // Index in CompetitionStateMsg::maps, zero for other actions.
    bool operator==(const CompetitionActionMsg&) const = default;
};

enum class SeriesStage : std::uint8_t { Off, Ban, Pick, Playing, Finished };

struct CompetitionStateMsg {
    std::uint16_t ready = 0;  // Bit per player slot.
    SeriesStage stage = SeriesStage::Off;
    Team turn = Team::A;
    std::vector<std::string> maps;
    std::uint16_t banned = 0;  // Bit per map in the rotation.
    std::vector<std::uint8_t> picks;
    std::uint8_t index = 0;  // Current map in picks, zero-based.
    std::array<std::uint8_t, 2> score{};
    std::array<std::uint8_t, 2> pauses{kPausesPerMap, kPausesPerMap};
    std::uint8_t pause_team = kNoPlayer;
    std::uint16_t pause_ticks = 0;  // A team with zero ticks means pending at round end.
    bool operator==(const CompetitionStateMsg&) const = default;
};

// Keep the largest map below per-message transport limits, including
// framing. The next room or library message identifies the completed file.
inline constexpr std::size_t kMapChunkBytes = 8192;
inline constexpr std::string_view kCustomMapPrefix = "maps/custom-";
struct MapChunkMsg {
    std::uint32_t total = 0;
    std::uint16_t offset = 0;
    std::string bytes;
};

std::vector<MapChunkMsg> map_chunks(std::string_view json);
std::string custom_map_path(std::string_view json);

class MapTransfer {
public:
    void receive(eng::ByteReader& reader);
    // Always consumes the transfer. Empty for missing, partial or mismatched data.
    std::string take(std::string_view path);

private:
    std::uint32_t total_ = 0;
    std::string bytes_;
};

struct ServerWelcome {
    std::uint8_t player_id = 0;  // kNoPlayer for a spectator, who has no team or slot.
    std::uint8_t tick_rate = 60;
    std::uint8_t snapshot_rate = 20;
    std::uint32_t server_tick = 0;
    std::string map;  // e.g. "maps/arena02.glb"
    Team team = Team::A;
    MatchMode mode = MatchMode::Tdm;
    HouseRules rules{};
};

// The name is for display only. Multiple profiles and a legacy career
// record can share a name. The server never sends their identifiers.
struct LeaderboardEntry {
    std::string name;
    std::uint32_t kills = 0;
    std::uint32_t deaths = 0;
    std::uint32_t matches = 0;
    std::uint16_t best_wave = 0;
    RankTier tier = RankTier::Unranked;
    std::uint16_t best_round = 0;  // Zombies (M126)
};

struct LeaderboardMsg {
    // Independent top tens. Sorting just the kills leaders would miss skilled players.
    std::vector<LeaderboardEntry> entries;    // career kills, waves in Survival, rounds in Zombies
    std::vector<LeaderboardEntry> rated{};    // placed profiles in server rating order
    std::vector<LeaderboardEntry> escapes{};  // best_round is the earliest successful landing
};

struct ProfileProgressMsg {
    std::uint8_t player_id = 0;
    std::uint32_t xp = 0;
    bool level_up = false;
    std::uint16_t best_wave = 0;
    RankTier tier = RankTier::Unranked;
    std::uint8_t badge = 0;
    Cosmetics equipped{};
    std::uint16_t owned = 0;
    std::uint16_t best_round = 0;  // Zombies (M126)
};

struct EquipCosmeticsMsg {
    Cosmetics equipped{};
};

struct SprayRequestMsg {};

struct SprayPlacedMsg {
    std::uint8_t spray = 0;
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f};
};

enum class ReportReason : std::uint8_t { Cheating, Abuse, OffensiveName, Other };
std::string_view report_reason_name(ReportReason reason);

struct ReportPlayerMsg {
    std::uint8_t player_id = 0;
    ReportReason reason = ReportReason::Other;
    std::uint32_t peer = 0;  // Identity from PlayerJoined. Room slots can be reused.
};

enum class RemoteAction : std::uint8_t {
    Players,
    Reports,
    Bans,
    Maps,
    Warn,
    Kick,
    Mute,
    Ban,
    BanProfile,
    Unban,
    Map,
    Resolve
};

struct AdminRequestMsg {
    RemoteAction action = RemoteAction::Players;
    // Lists use a page index. Commands use a peer, ban, map or report ID from that list.
    std::uint32_t target = 0;
    ReportReason reason = ReportReason::Other;
    std::uint16_t minutes = 0;
};

inline constexpr std::size_t kAdminPageSize = 4;
inline constexpr std::uint32_t kLastAdminPage = 65535;

struct AdminItem {
    std::uint32_t id = 0;
    std::string title{};
    std::string detail{};

    bool operator==(const AdminItem&) const = default;
};

struct AdminPageMsg {
    RemoteAction page = RemoteAction::Players;
    std::uint32_t index = 0;
    bool more = false;
    std::vector<AdminItem> items{};
};

enum class ModerationKind : std::uint8_t {
    AdminGranted,
    AdminRevoked,
    Reported,
    Warned,
    Kicked,
    Banned,
    Done,
    Denied,
    SlowDown
};

struct ModerationNoticeMsg {
    ModerationKind kind = ModerationKind::Denied;
    ReportReason reason = ReportReason::Other;
};

enum class LibraryAction : std::uint8_t {
    Newest,
    Popular,
    Publish,
    Download,
    Vote,
    Report,
    Remove,
    Feature,
    Unfeature
};
enum class LibraryStatus : std::uint8_t {
    Ok,
    Missing,
    Invalid,
    Filtered,
    Full,
    Limit,
    Duplicate,
    Denied,
    SlowDown,
    StorageError
};

struct LibraryRequestMsg {
    LibraryAction action = LibraryAction::Newest;
    std::string map{};  // Exact custom map path for all actions except listings.
    std::uint16_t page = 0;
    ReportReason reason = ReportReason::Other;
};

struct LibraryEntry {
    std::string map{}, name{}, author{};
    std::vector<MatchMode> modes{};
    std::uint32_t plays = 0, votes = 0;
    bool featured = false, voted = false;

    bool operator==(const LibraryEntry&) const = default;
};

inline constexpr std::size_t kLibraryPageSize = 4;

struct LibraryPageMsg {
    LibraryAction order = LibraryAction::Newest;
    std::uint16_t page = 0;
    bool more = false;
    std::vector<LibraryEntry> items{};
};

struct LibraryResultMsg {
    LibraryAction action = LibraryAction::Newest;
    LibraryStatus status = LibraryStatus::Denied;
    std::string map{};
};

struct ChallengeProgressMsg {
    ChallengeProgress progress{};
    // Newly completed only. Bits 0–5 are challenges, 6–49 are achievements.
    std::uint64_t completed = 0;
};

// Stats v5 shares the counters and dates, without the transient notices.
// Only a stored profile can have an empty, undated state.
void write_challenge_state(eng::ByteWriter& w, const ChallengeProgress& state);
std::optional<ChallengeProgress> read_challenge_state(eng::ByteReader& r,
                                                      std::size_t achievements = kAchievementCount);

// The seconds before a death, from the killer's eyes. Samples are oldest
// first at the snapshot rate. Empty when the killer is gone or the death had
// no killer (a fall, or the world), in which case the client just shows the
// ordinary death overlay.
struct KillCamMsg {
    std::uint8_t killer = kNoPlayer;
    std::vector<ViewSample> samples;
};

// Play of the Game is presentation data. All ticks are relative to the
// start of the clip, including when a player joins partway through.
inline constexpr std::uint16_t kHighlightMaxTicks = 8 * 60;
inline constexpr std::size_t kHighlightMaxSamples = 8 * 20;
inline constexpr std::size_t kHighlightMaxEvents = 64;

struct HighlightSample {
    std::uint16_t tick = 0;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    std::uint8_t flags = 0;  // SnapshotPlayer flags
    std::uint8_t slot = 0;
};

struct HighlightTrack {
    std::uint8_t id = 0;
    std::string name;
    Team team = Team::A;
    std::vector<HighlightSample> samples;
};

struct HighlightEvent {
    std::uint16_t tick = 0;
    std::uint8_t actor = 0;
    std::uint8_t victim = kNoPlayer;  // kNoPlayer for an attack, otherwise a kill
    std::uint8_t slot = 0;
    glm::vec3 from{0.0f};
    glm::vec3 to{0.0f};
    bool stab = false;
};

struct HighlightMsg {
    std::uint8_t hero = 0;
    std::uint32_t score = 0;
    std::uint16_t duration_ticks = 0;
    std::vector<HighlightTrack> tracks;
    std::vector<HighlightEvent> events;
};

struct ServerReject {
    RejectReason reason = RejectReason::VersionMismatch;
};

struct PlayerJoined {
    std::uint8_t player_id = 0;
    std::string name;
    Team team = Team::A;
    bool bot = false;
    std::uint32_t peer = 0;  // Zero only for bots.
};

struct PlayerLeft {
    std::uint8_t player_id = 0;
};

// Carries the newest command plus up to kInputRedundancy-1 previous ones
// (loss redundancy). commands[0] is the OLDEST; sequence numbers are
// consecutive ending at newest_sequence.
struct InputPacket {
    std::uint32_t newest_sequence = 0;
    std::uint32_t client_tick = 0;
    // The server tick the client was RENDERING remote players at when these
    // commands were made (its interpolation render tick). Drives server-side
    // rewind for hitscan lag compensation; clamped by the server to
    // [current - kMaxRewindTicks, current]. 0 = no estimate yet.
    std::uint32_t view_tick = 0;
    std::vector<InputCommand> commands;  // 1..kInputRedundancy, seq filled on read
    std::uint32_t snapshot_ack = 0;      // newest reconstructed snapshot, 0 requests a full one
};

struct SnapshotPlayer {
    std::uint8_t player_id = 0;
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    std::uint8_t flags = 0;
    MovementTech tech{};
    std::uint8_t health = 100;
    std::uint8_t armor = 0;
    bool light_step = false;
    // Only the held weapon is public. The other build belongs to the owner.
    std::uint8_t slot = 0;
    Attachments parts{};
};

struct StrikeView {
    std::uint8_t owner = 0;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    std::uint16_t ticks = 0;
    bool operator==(const StrikeView&) const = default;
};

struct SentryView {
    std::uint8_t owner = 0;
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    std::uint16_t ticks = 0;
    std::uint8_t health = 0;
    bool operator==(const SentryView&) const = default;
};

// Match a launch, its in-flight snapshots and its impact across channels.
// A second rocket can be in the air while the first is still travelling.
inline constexpr std::size_t kMaxRockets = 2u * kMaxPlayers;
inline constexpr float kRocketSpeed = 30.0f;
struct RocketView {
    std::uint8_t shooter = 0;
    std::uint32_t input_sequence = 0;
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    bool operator==(const RocketView&) const = default;
};

struct RocketExplodedMsg {
    std::uint8_t shooter = 0;
    std::uint32_t input_sequence = 0;
    glm::vec3 position{0.0f};
    std::uint32_t tick = 0;
};

enum class RoundPhase : std::uint8_t { Buy, Live, Planted, Result };
// Draw is Duel only: both players fell on the same tick, or time ran out level.
enum class RoundReason : std::uint8_t { None, Elimination, Timeout, Detonated, Defused, Draw };

// Team B attacks first in each overtime pair and in the ordinary round 13.
constexpr Team round_attackers(std::uint8_t number, std::uint16_t score_limit = 0) {
    if (score_limit == 1)
        return Team::A;
    const int half = score_limit == 0 ? 6 : score_limit - 1;
    return number <= half || (number > 2 * half && number % 2 == 0) ? Team::A : Team::B;
}

struct RoundView {
    RoundPhase phase = RoundPhase::Buy;
    RoundReason reason = RoundReason::None;
    Team attackers = Team::A;
    Team winner = Team::A;
    std::uint8_t number = 1;
    std::uint16_t ticks = 600;
    std::uint8_t carrier = kNoPlayer;
    glm::vec3 bomb{0.0f};
    std::uint8_t site = kNoPlayer;
    std::uint8_t actor = kNoPlayer;
    std::uint16_t progress = 0;
    bool operator==(const RoundView&) const = default;
};

// Keep the complete wave (4 + 2*n + a possible boss) inside a u16.
inline constexpr std::uint16_t kMaxSurvivalWave = 32000;

inline constexpr std::uint8_t kRepairTicks = 45;
inline constexpr std::uint8_t kNoRepairWindow = 255;

struct SurvivalView {
    std::uint16_t wave = 0;
    std::uint16_t remaining = 0;  // Living and queued enemies.
    std::uint16_t break_ticks = 0;
    std::uint16_t down_mask = 0;
    std::uint16_t boss_mask = 0;
    // Timer pairs are indexed by the downed teammate's slot.
    std::array<std::uint16_t, kMaxPlayers> bleed_ticks{};
    std::array<std::uint16_t, kMaxPlayers> revive_ticks{};
    // Only the recipient's own Use hold. Revive timers above are public.
    std::uint8_t reviving = kNoPlayer;
    std::uint8_t repair_window = kNoRepairWindow;  // Zombies only
    std::uint8_t repair_ticks = 0;
    bool operator==(const SurvivalView&) const = default;
};

// Zombies (M126) are not players: they live in their own pool on the server
// and cross the wire in serial order after selecting the nearest, at most
// kMaxZombieViews to each recipient.
enum class ZombieState : std::uint8_t {
    Rising,
    Chasing,
    WindUp,
    Recover,
    Dying,
    Climb,
    Tear,
    Charging
};
inline constexpr ZombieState kLastZombieState = ZombieState::Charging;
enum class ZombieKind : std::uint8_t { Walker, Runner, Brute, Bloater, Spitter, Boss };
inline constexpr ZombieKind kLastZombieKind = ZombieKind::Boss;
enum class BossAction : std::uint8_t { None, Charge, Slam, Open };
struct ZombieBossView {
    std::uint16_t serial = 0;
    std::uint16_t health = 0;  // per mille, zero when absent
    BossAction action = BossAction::None;
    std::uint8_t ticks = 0;
    bool operator==(const ZombieBossView&) const = default;
};

inline constexpr std::size_t kMaxAcid = 16;
inline constexpr std::uint16_t kAcidTicks = 240;
inline constexpr float kAcidRadius = 2.4f;
struct AcidView {
    glm::vec3 position{};
    std::uint16_t ticks = 0;
    bool landed = false;
    bool operator==(const AcidView&) const = default;
};
inline constexpr std::size_t kMaxZombieViews = 48;
// Kept as integers so a delta against the acknowledged baseline is exact.
inline constexpr float kZombieUnitsPerMetre = 64.0f;
// The highest Zombies round, and the most zombies any one round can hold.
inline constexpr std::uint16_t kMaxZombieRound = 999;
// The most zombies a measurement crowd (--zombie-crowd) keeps alive at once.
inline constexpr std::uint8_t kMaxZombieCrowd = 64;
inline constexpr std::uint16_t kMaxZombieRoundSize = 60000;
// A FireRay or HitConfirm that struck a zombie rather than a player.
inline constexpr std::uint8_t kZombieTarget = 254;

inline constexpr std::uint32_t kMaxZombiePoints = 9'999'999;
inline constexpr std::uint32_t kZombieStartPoints = 500;
inline constexpr std::uint8_t kWindowBoards = 6;

inline constexpr std::size_t kMaxZombieTraps = 4;
inline constexpr std::uint16_t kZombieExfilRound = 15;
inline constexpr std::uint16_t kZombieTrapActiveTicks = 6 * 60;
inline constexpr std::uint16_t kZombieTrapCooldownTicks = 30 * 60;
inline constexpr std::uint16_t kZombieExfilTicks = 90 * 60;

struct ZombieTrapState {
    std::uint16_t active_ticks = 0;
    std::uint16_t cooldown_ticks = 0;
    std::uint8_t buyer = kNoPlayer;
    bool operator==(const ZombieTrapState&) const = default;
};

constexpr bool zombie_escaped(std::uint16_t mask, std::uint8_t id) {
    return id < kMaxPlayers && (mask & (1u << id)) != 0;
}

struct ZombieEconomy {
    std::array<std::uint32_t, kMaxPlayers> points{};
    std::uint16_t opened = 0;
    std::array<std::uint8_t, 16> boards{};
    bool power = false;
    std::uint8_t crate = 0;
    std::uint8_t crate_uses = 0;
    std::array<std::uint8_t, kMaxPlayers> perks{};
    std::array<std::uint8_t, kMaxPlayers> upgrades{};
    std::array<ZombieTrapState, kMaxZombieTraps> traps{};
    std::uint16_t exfil_ticks = 0;
    bool exfil_complete = false;
    std::uint16_t escaped_mask = 0;
    bool operator==(const ZombieEconomy&) const = default;
};

struct ZombieView {
    std::uint16_t serial = 0;  // unique for the whole run, ascending in a snapshot
    ZombieKind kind = ZombieKind::Walker;
    ZombieState state = ZombieState::Chasing;
    bool flash = false;                      // took a hit in the last few ticks
    std::array<std::int16_t, 3> position{};  // feet, in 1/kZombieUnitsPerMetre m
    std::uint8_t yaw = 0;                    // 256 steps per turn
    bool operator==(const ZombieView&) const = default;
};

struct Snapshot {
    std::uint32_t server_tick = 0;
    std::uint32_t last_processed_input = 0;  // per recipient
    std::vector<SnapshotPlayer> players;     // <= kMaxPlayers
    ObjectiveState objectives{};
    // One timer per pickup marker, ordered by numeric suffix. Zero means available.
    std::vector<std::uint16_t> pickup_ticks;  // <= kMaxPickups
    // Only the recipient's streak, earned rewards and radar timer.
    std::uint8_t streak = 0;
    std::uint8_t rewards = 0;
    std::uint16_t uav_ticks = 0;
    // Everyone sees the same warnings and deployed sentries.
    std::vector<StrikeView> strikes;
    std::vector<SentryView> sentries;
    std::vector<RocketView> rockets;
    // Search, Duel, Survival and Zombies share a section with the recipient's funds.
    RoundView round{};
    SurvivalView survival{};
    std::uint16_t money = 0;
    // The recipient's current life in every mode, independent of any pending choice.
    std::uint8_t owned = class_weapons(PlayerClass{});
    Perk perk = PlayerClass{}.perk;
    PlayerClass active_class{};
    std::uint64_t broken = 0;      // map marker index, one bit per removed piece
    std::uint32_t open_doors = 0;  // bit i is set when traversal.doors[i] is open
    // Zombies only. The recipient's nearest zombies, sorted by serial.
    std::vector<ZombieView> zombies;
    ZombieEconomy economy{};
    ZombieBossView boss{};
    std::vector<AcidView> acid;
};

// One ray of a shot. hit_player == kNoPlayer means it hit world geometry or
// nothing, and kZombieTarget a zombie.
struct FireRay {
    glm::vec3 to{0.0f};
    std::uint8_t hit_player = kNoPlayer;
};

// A shot was fired (visuals/audio on every client). A single trigger pull is
// ONE event carrying every pellet's ray, so a shotgun draws 8 tracers but
// plays one bang. A rocket has a single ray to the point it would reach
// after one second of unobstructed travel. Its actual impact arrives later.
struct FireEventMsg {
    std::uint8_t shooter = 0;
    std::uint8_t slot = 0;  // weapon that fired, for per-weapon sound/FX
    // The shooter's input sequence the server fired on (M57, protocol 13).
    // The shooter's own client has already drawn this shot from its own
    // prediction of that same command, and this is how it knows WHICH of
    // its predictions the echo answers: pairing by order instead mis-pairs
    // every echo after the first shot the two sides disagree about. It is
    // also the pellet seed (with the shooter id), so the predicted spread is
    // the authoritative one. For rockets, every client also pairs it with
    // the shooter id to track a launch, including one fired by a bot.
    std::uint32_t input_sequence = 0;
    glm::vec3 from{0.0f};
    std::vector<FireRay> rays;  // 1..kMaxPellets
    bool stab = false;          // Server-selected heavy knife attack.
    Attachments parts{};
};

inline constexpr std::size_t kMaxPellets = 32;

struct PlayerDamagedMsg {
    std::uint8_t victim = 0;
    std::uint8_t attacker = 0;
    float health = 0.0f;  // victim's health after the hit
    float amount = 0.0f;  // damage dealt, for the attacker's damage numbers
    // Where it landed, so the shooter's hitmarker can say "head" and the kill
    // feed can too. For a shotgun this is the best zone any pellet reached,
    // not a per-pellet list: one trigger pull is one damage event.
    HitZone zone = HitZone::Torso;
};

// Only the shooter receives this after the server has resolved damage.
enum class HitKind : std::uint8_t { Body, Headshot, Kill };

struct HitConfirmMsg {
    HitKind kind = HitKind::Body;
    std::uint8_t victim = 0;
};

// Zombie: a zombie's swing downed the victim (M126).
enum class KillSource : std::uint8_t { Weapon, Grenade, Airstrike, Sentry, Rocket, Zombie };

struct PlayerDiedMsg {
    std::uint8_t victim = 0;
    std::uint8_t killer = 0;  // kNoPlayer for environment deaths
    KillSource source = KillSource::Weapon;
};

// A private receipt from the victim's perspective, fixed at the lethal tick.
// Regeneration and pickups can make the exchange exceed either maximum HP.
inline constexpr float kMaxRecapDamage = 65535.0f;
struct DeathRecapMsg {
    std::uint8_t killer = kNoPlayer;
    KillSource source = KillSource::Weapon;
    std::uint8_t weapon = 0;  // weapon slot for Weapon, zero for other causes
    float dealt = 0.0f;
    float received = 0.0f;
    float health = 0.0f;  // killer's remaining HP
};

struct PlayerRespawnedMsg {
    std::uint8_t player = 0;
    glm::vec3 position{0.0f};
};

struct ScoreUpdateMsg {
    std::uint8_t player = 0;
    std::uint16_t kills = 0;
    std::uint16_t deaths = 0;
};

enum class MatchPhase : std::uint8_t {
    Warmup = 0,
    Playing = 1,
    Ended = 2,
};

struct MatchStateMsg {
    MatchPhase phase = MatchPhase::Playing;
    std::uint16_t seconds_remaining = 0;
    // Team kills, flags or points. The per-player ScoreUpdate stays as it was: these
    // are not a sum the client could compute for itself, because it only
    // knows about players currently connected and a team keeps the kills of
    // players who have since left.
    std::uint16_t score_a = 0;
    std::uint16_t score_b = 0;
    MatchMode mode = MatchMode::Tdm;
};

struct MatchRow {
    std::uint8_t id = 0;
    std::string name;
    Team team = Team::A;
    std::uint16_t kills = 0;
    std::uint16_t deaths = 0;
    std::uint16_t assists = 0;
    std::uint32_t damage = 0;
    std::uint32_t shots = 0;
    std::uint32_t hits = 0;
    std::uint16_t objectives = 0;
    std::uint32_t longest_ticks = 0;
};

struct MatchSummaryMsg {
    // Team index, or a player id in free-for-all. kNoPlayer means a draw.
    std::uint8_t winner = kNoPlayer;
    std::vector<MatchRow> rows;
    std::uint8_t most_damage = kNoPlayer;
    std::uint8_t best_accuracy = kNoPlayer;
    std::uint8_t most_objectives = kNoPlayer;
    bool exfil_complete = false;
    std::uint16_t escaped_mask = 0;  // Individual Zombies winners, one bit per id.
};

struct VoteCastMsg {
    std::uint8_t index = 0;  // zero-based, never includes a player id
};

struct VoteChoice {
    std::string map;
    MatchMode mode = MatchMode::Tdm;
    std::uint8_t votes = 0;
};

struct VoteTallyMsg {
    std::vector<VoteChoice> choices;  // 1–3 distinct pairs, rotation's next entry first
};

// One weapon's state machine exactly as the server holds it (M57): every
// field update_weapon reads, so a client can resume the tick from it.
struct WeaponSlotStatus {
    std::uint8_t ammo = 0;
    float cooldown_seconds = 0.0f;
    float reload_remaining_seconds = 0.0f;
    bool trigger_was_held = false;
};

// Sent only to the owning player when their ammo/reload state changes.
struct WeaponStatusMsg {
    std::uint8_t ammo = 0;
    bool reloading = false;
    std::uint8_t slot = 0;      // which weapon is raised
    std::uint8_t magazine = 0;  // that weapon's magazine size, for the HUD
    bool switching = false;     // weapon still being raised
    // Grenades left this life, and whether the pin is currently out. Rides
    // this message rather than a new one because it is the same kind of fact,
    // addressed to the same single owner: what is in YOUR hands.
    std::uint8_t grenades = 0;
    bool cooking = false;
    // --- reconciliation (M57, protocol 13) --------------------------------
    // The client predicts its own weapon tick, so a status is no longer what
    // the HUD draws: it is the server's loadout to resume from. Resuming
    // needs to know WHEN it is from -- the newest input sequence whose
    // weapon tick it includes -- so the client can replay only the commands
    // the server had not yet run. And it needs the whole state machine, not
    // the summary above: a client that knows the magazine but not the
    // cooldown predicts its next shot on the wrong tick.
    std::uint32_t input_sequence = 0;
    float switch_remaining_seconds = 0.0f;
    std::array<WeaponSlotStatus, kMaxWeapons> weapons{};
    RecoilState recoil{};
    float ads_fraction = 0.0f;
    GrenadeKind tactical = GrenadeKind::Frag;  // Frag denotes an empty tactical slot.
    // Resume weapon prediction even if the new life's snapshot has not arrived.
    bool quickdraw = false;
    std::uint8_t owned = class_weapons(PlayerClass{});
    std::uint8_t zombie_perks = 0;
    std::uint8_t upgrades = 0;
    PlayerClass active_class{};
};

// Where the live grenades are. Sent at the snapshot rate, unreliably: a
// dropped update is corrected by the next one.
struct GrenadeStateMsg {
    // A player can have a frag and a tactical grenade in flight at once.
    static constexpr std::size_t kMaxLive = 2u * kMaxPlayers;
    struct Live {
        std::uint8_t id = 0;
        std::uint8_t thrower = kNoPlayer;
        glm::vec3 position{0.0f};
        GrenadeKind kind = GrenadeKind::Frag;
    };
    std::vector<Live> grenades;
};

// A blast, at the point it actually happened. Reliable: there is no later
// update that repairs a missed explosion.
struct GrenadeExplodedMsg {
    std::uint8_t id = 0;
    std::uint8_t thrower = kNoPlayer;
    glm::vec3 position{0.0f};
    GrenadeKind kind = GrenadeKind::Frag;
    std::uint32_t tick = 0;
};

struct FlashedMsg {
    float intensity = 0.0f;  // server-computed strength for this recipient
};

// --- encode ---------------------------------------------------------------
void write(eng::ByteWriter& w, const ClientHello& m);
void write(eng::ByteWriter& w, const ClassChoiceMsg& m);
// The replay roster and the network use the same twelve-byte class record.
void write_class(eng::ByteWriter& w, const PlayerClass& choice);
std::optional<PlayerClass> read_class(eng::ByteReader& r);
// Shared by the room request, authoritative welcome and replay header.
void write_house_rules(eng::ByteWriter& w, const HouseRules& rules);
std::optional<HouseRules> read_house_rules(eng::ByteReader& r, MatchMode mode);
void write(eng::ByteWriter& w, const RoomSettingsMsg& m);
void write(eng::ByteWriter& w, const RoomInfoMsg& m);
void write(eng::ByteWriter& w, const PartyActionMsg& m);
void write(eng::ByteWriter& w, const PartyStateMsg& m);
void write(eng::ByteWriter& w, const CompetitionActionMsg& m);
void write(eng::ByteWriter& w, const CompetitionStateMsg& m);
void write(eng::ByteWriter& w, const MapChunkMsg& m);
void write(eng::ByteWriter& w, const ServerWelcome& m);
void write(eng::ByteWriter& w, const ServerReject& m);
void write(eng::ByteWriter& w, const PlayerJoined& m);
void write(eng::ByteWriter& w, const PlayerLeft& m);
void write(eng::ByteWriter& w, const InputPacket& m);
void write(eng::ByteWriter& w, const Snapshot& m);
// Supply the recipient's acknowledged, visibility-filtered frame or nullptr for a full one.
void write_snapshot(eng::ByteWriter& w, const Snapshot& m, std::uint8_t recipient,
                    const Snapshot* baseline);
void write(eng::ByteWriter& w, const ObjectiveEventMsg& m);
void write(eng::ByteWriter& w, const FireEventMsg& m);
void write(eng::ByteWriter& w, const PlayerDamagedMsg& m);
void write(eng::ByteWriter& w, const HitConfirmMsg& m);
void write(eng::ByteWriter& w, const PlayerDiedMsg& m);
void write(eng::ByteWriter& w, const DeathRecapMsg& m);
void write(eng::ByteWriter& w, const PlayerRespawnedMsg& m);
void write(eng::ByteWriter& w, const ScoreUpdateMsg& m);
void write(eng::ByteWriter& w, const MatchStateMsg& m);
void write(eng::ByteWriter& w, const MatchSummaryMsg& m);
void write(eng::ByteWriter& w, const VoteCastMsg& m);
void write(eng::ByteWriter& w, const VoteTallyMsg& m);
void write(eng::ByteWriter& w, const LeaderboardMsg& m);
void write(eng::ByteWriter& w, const ProfileProgressMsg& m);
void write(eng::ByteWriter& w, const EquipCosmeticsMsg& m);
void write(eng::ByteWriter& w, const SprayRequestMsg& m);
void write(eng::ByteWriter& w, const SprayPlacedMsg& m);
void write(eng::ByteWriter& w, const ReportPlayerMsg& m);
void write(eng::ByteWriter& w, const AdminRequestMsg& m);
void write(eng::ByteWriter& w, const AdminPageMsg& m);
void write(eng::ByteWriter& w, const ModerationNoticeMsg& m);
void write(eng::ByteWriter& w, const LibraryRequestMsg& m);
void write(eng::ByteWriter& w, const LibraryPageMsg& m);
void write(eng::ByteWriter& w, const LibraryResultMsg& m);
void write(eng::ByteWriter& w, const ChallengeProgressMsg& m);
void write(eng::ByteWriter& w, const KillCamMsg& m);
void write(eng::ByteWriter& w, const HighlightMsg& m);
void write(eng::ByteWriter& w, const WeaponStatusMsg& m);
void write(eng::ByteWriter& w, const GrenadeStateMsg& m);
void write(eng::ByteWriter& w, const GrenadeExplodedMsg& m);
void write(eng::ByteWriter& w, const RocketExplodedMsg& m);
void write(eng::ByteWriter& w, const FlashedMsg& m);
void write(eng::ByteWriter& w, const RtcOfferMsg& m);
void write(eng::ByteWriter& w, const RtcAnswerMsg& m);
void write(eng::ByteWriter& w, const RtcCandidateMsg& m);
void write(eng::ByteWriter& w, const ChatSendMsg& m);
void write(eng::ByteWriter& w, const ChatMessageMsg& m);
void write(eng::ByteWriter& w, const PingRequestMsg& m);
void write(eng::ByteWriter& w, const PingMsg& m);
void write(eng::ByteWriter& w, const VoiceFrameMsg& m);
void write(eng::ByteWriter& w, const VoiceMuteMsg& m);
void write(eng::ByteWriter& w, const MapChangeMsg& m);

// --- decode (after the type byte has been consumed) -------------------------
// Set error on failure so an invalid code doesn't trigger a version-mismatch retry.
std::optional<ClientHello> read_client_hello(eng::ByteReader& r, RejectReason* error = nullptr);
std::optional<ClassChoiceMsg> read_class_choice(eng::ByteReader& r);
std::optional<RoomSettingsMsg> read_room_settings(eng::ByteReader& r);
std::optional<RoomInfoMsg> read_room_info(eng::ByteReader& r);
std::optional<PartyActionMsg> read_party_action(eng::ByteReader& r);
std::optional<PartyStateMsg> read_party_state(eng::ByteReader& r);
std::optional<CompetitionActionMsg> read_competition_action(eng::ByteReader& r);
std::optional<CompetitionStateMsg> read_competition_state(eng::ByteReader& r);
std::optional<MapChunkMsg> read_map_chunk(eng::ByteReader& r);
std::optional<ServerWelcome> read_server_welcome(eng::ByteReader& r);
std::optional<ServerReject> read_server_reject(eng::ByteReader& r);
std::optional<PlayerJoined> read_player_joined(eng::ByteReader& r);
std::optional<PlayerLeft> read_player_left(eng::ByteReader& r);
std::optional<InputPacket> read_input_packet(eng::ByteReader& r);
std::optional<Snapshot> read_snapshot(eng::ByteReader& r);
// History contains only successfully reconstructed snapshots for this recipient.
// Pass the loaded map's door count when known to reject nonexistent slots.
std::optional<Snapshot> read_snapshot_delta(eng::ByteReader& r, std::span<const Snapshot> history,
                                            std::uint8_t recipient, const HouseRules& rules = {},
                                            std::size_t door_count = kMaxDoors);
std::optional<ObjectiveEventMsg> read_objective_event(eng::ByteReader& r);
std::optional<FireEventMsg> read_fire_event(eng::ByteReader& r);
std::optional<PlayerDamagedMsg> read_player_damaged(eng::ByteReader& r);
std::optional<PlayerDamagedMsg> read_player_damaged_for_rules(eng::ByteReader& r,
                                                              const HouseRules& rules);
std::optional<HitConfirmMsg> read_hit_confirm(eng::ByteReader& r);
std::optional<PlayerDiedMsg> read_player_died(eng::ByteReader& r);
std::optional<DeathRecapMsg> read_death_recap(eng::ByteReader& r);
std::optional<PlayerRespawnedMsg> read_player_respawned(eng::ByteReader& r);
std::optional<ScoreUpdateMsg> read_score_update(eng::ByteReader& r);
std::optional<MatchStateMsg> read_match_state(eng::ByteReader& r);
std::optional<MatchSummaryMsg> read_match_summary(eng::ByteReader& r);
std::optional<VoteCastMsg> read_vote_cast(eng::ByteReader& r);
std::optional<VoteTallyMsg> read_vote_tally(eng::ByteReader& r);
std::optional<LeaderboardMsg> read_leaderboard(eng::ByteReader& r);
std::optional<ProfileProgressMsg> read_profile_progress(eng::ByteReader& r);
std::optional<EquipCosmeticsMsg> read_equip_cosmetics(eng::ByteReader& r);
std::optional<SprayRequestMsg> read_spray_request(eng::ByteReader& r);
std::optional<SprayPlacedMsg> read_spray_placed(eng::ByteReader& r);
std::optional<ReportPlayerMsg> read_report_player(eng::ByteReader& r);
std::optional<AdminRequestMsg> read_admin_request(eng::ByteReader& r);
std::optional<AdminPageMsg> read_admin_page(eng::ByteReader& r);
std::optional<ModerationNoticeMsg> read_moderation_notice(eng::ByteReader& r);
std::optional<LibraryRequestMsg> read_library_request(eng::ByteReader& r);
std::optional<LibraryPageMsg> read_library_page(eng::ByteReader& r);
std::optional<LibraryResultMsg> read_library_result(eng::ByteReader& r);
std::optional<ChallengeProgressMsg> read_challenge_progress(eng::ByteReader& r);
std::optional<KillCamMsg> read_kill_cam(eng::ByteReader& r);
std::optional<HighlightMsg> read_highlight(eng::ByteReader& r);
std::optional<WeaponStatusMsg> read_weapon_status(eng::ByteReader& r);
std::optional<WeaponStatusMsg> read_weapon_status_for_rules(eng::ByteReader& r,
                                                            const HouseRules& rules);
std::optional<GrenadeStateMsg> read_grenade_state(eng::ByteReader& r);
std::optional<GrenadeExplodedMsg> read_grenade_exploded(eng::ByteReader& r);
std::optional<RocketExplodedMsg> read_rocket_exploded(eng::ByteReader& r);
std::optional<FlashedMsg> read_flashed(eng::ByteReader& r);
std::optional<RtcOfferMsg> read_rtc_offer(eng::ByteReader& r);
std::optional<RtcAnswerMsg> read_rtc_answer(eng::ByteReader& r);
std::optional<RtcCandidateMsg> read_rtc_candidate(eng::ByteReader& r);
std::optional<ChatSendMsg> read_chat_send(eng::ByteReader& r);
std::optional<ChatMessageMsg> read_chat_message(eng::ByteReader& r);
std::optional<PingRequestMsg> read_ping_request(eng::ByteReader& r);
std::optional<PingMsg> read_ping(eng::ByteReader& r);
std::optional<VoiceFrameMsg> read_voice_frame(eng::ByteReader& r);
std::optional<VoiceMuteMsg> read_voice_mute(eng::ByteReader& r);
std::optional<MapChangeMsg> read_map_change(eng::ByteReader& r);

// Validate one complete, standalone wire message in either direction.
// Uses default house rules and no snapshot history. Stateful callers still
// supply their own rules and baseline to the corresponding readers.
bool decode_message(std::span<const std::uint8_t> bytes);

// Reads and validates the leading type byte.
std::optional<MessageType> read_message_type(eng::ByteReader& r);

}  // namespace game
