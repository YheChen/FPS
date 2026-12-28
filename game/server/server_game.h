#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/net/byte_buffer.h"
#include "engine/net/transport.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"
#include "game/server/stats_store.h"
#include "game/shared/aim_review.h"
#include "game/shared/bot.h"
#include "game/shared/bot_tactics.h"
#include "game/shared/break_collision.h"
#include "game/shared/breakables.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/door_collision.h"
#include "game/shared/grenade.h"
#include "game/shared/health.h"
#include "game/shared/highlight.h"
#include "game/shared/house_rules.h"
#include "game/shared/input_command.h"
#include "game/shared/input_queue.h"
#include "game/shared/kill_cam.h"
#include "game/shared/lag_comp.h"
#include "game/shared/map_geometry.h"
#include "game/shared/map_markers.h"
#include "game/shared/match_flow.h"
#include "game/shared/nav.h"
#include "game/shared/objectives.h"
#include "game/shared/party.h"
#include "game/shared/pickups.h"
#include "game/shared/ping_budget.h"
#include "game/shared/player_class.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/rating.h"
#include "game/shared/replay.h"
#include "game/shared/rocket.h"
#include "game/shared/search.h"
#include "game/shared/snapshot_history.h"
#include "game/shared/streaks.h"
#include "game/shared/survival.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

// Authoritative game server: owns the physics world and ALL game state
// (positions, health, weapons, deaths, scores, match timer); consumes
// validated client inputs at a fixed 60 Hz tick; broadcasts 20 Hz full
// snapshots plus reliable combat events. Clients never send positions or
// hit claims - fire is a button in InputCommand, resolved and validated
// entirely server-side (rate, ammo, reload, range, alive checks).
namespace game {

inline constexpr std::uint32_t kChatCooldownTicks = 45;  // 0.75 s for chat and commands
inline constexpr float kMatchSeconds = static_cast<float>(HouseRules{}.time_limit);
inline constexpr float kRespawnSeconds = 3.0f;
inline constexpr float kMatchRestartSeconds = 20.0f;

// One map's collision geometry, ready to become the world. Held rather than
// loaded on demand because ServerGame does no file I/O -- that is main.cpp's
// job, and keeping it that way is what lets the rotation be tested without an
// assets directory (M34).
//
// Two arenas of collision meshes is a few MB. Loading them all at startup
// costs that memory once; loading on rotation would cost a stall in the
// middle of a match handover, on the tick everyone is being respawned.
struct BoxMap;
struct MapGeometry {
    std::string name;  // asset path, e.g. "maps/arena02.glb"
    MapMeshes meshes;
    MapMarkers markers;
    MatchMode mode = MatchMode::Tdm;
    std::shared_ptr<const BoxMap> custom = {};
    std::shared_ptr<const std::string> shared_json = {};
};

class ServerGame {
public:
    // Reject invalid mode/marker combinations before a player can join.
    // Both construction and set_map_rotation throw std::invalid_argument.
    ServerGame(const MapGeometry& map, Arsenal arsenal, bool warmup = true, HouseRules rules = {});
    static bool supports_rules(const HouseRules& rules, MatchMode mode, std::size_t weapon_count);
    const HouseRules& rules() const { return rules_; }
    std::uint64_t broken() const { return cover_.broken; }
    std::uint32_t open_doors() const { return open_doors_; }
    MatchMode mode() const { return objectives_.state.mode; }

    // Supply the current map and its successors in rotation order.
    // The current geometry stays loaded until the first handover.
    //
    // Fewer than two entries means no rotation, which is the default and what
    // every existing deployment does.
    void set_map_rotation(std::vector<MapGeometry> rotation);
    // Replace only the library entries. Keep the active world loaded until handover.
    void set_featured_maps(std::vector<MapGeometry> featured, eng::IServerTransport* net = nullptr);
    const std::string& shared_json() const;
    const std::string& map_name() const { return map_name_; }

    // The room router has checked that the new roster fits. Keep the
    // connection timeline across a private map or mode change.
    void resume_players(const ServerGame& previous, eng::IServerTransport& net);

    // Handles one transport event (connect/message/disconnect).
    void handle_event(const eng::NetEvent& event, eng::IServerTransport& net);

    // Advances one fixed tick and sends snapshots when due.
    void tick(eng::IServerTransport& net);

    std::optional<std::uint8_t> human_slot(std::uint32_t peer) const {
        return find_player_by_peer(peer);
    }
    Team team_for(std::uint8_t id) const { return players_.at(id)->team; }
    std::uint8_t team_winner() const { return summary_.winner; }
    std::uint16_t intermission_ticks() const { return static_cast<std::uint16_t>(restart_ticks_); }
    void set_competition(const RoomSettingsMsg& settings);
    void hold_warmup(bool hold) { hold_warmup_ = hold; }
    // LocalMatch uses the normal end-of-match transition on its next tick.
    void request_local_rematch() {
        if (phase_ == MatchPhase::Ended && !series_ && !hold_intermission_ && rotation_.empty())
            restart_ticks_ = 1;
    }
    void hold_intermission(bool hold) { hold_intermission_ = hold; }
    void pause_match(Team team, bool immediate = false);
    void resume_match();
    std::uint8_t pause_team() const { return pause_team_; }
    std::uint16_t pause_ticks() const { return pause_ticks_; }
    // Replays include timeout duration. All gameplay and rewind clocks stand still.
    std::uint32_t timeline_tick() const { return tick_ + paused_elapsed_; }
    std::uint32_t current_tick() const { return tick_; }
    std::uint32_t last_snapshot_rays() const { return last_snapshot_rays_; }
    // Mask of bot slots alerted by the most recent fire event, as in --verbose.
    std::uint16_t last_gunshot_bots() const { return last_gunshot_bots_; }

    // Zombies (M126). The horde as the server holds it, for tests and logs.
    std::span<const std::optional<Zombie>> zombies() const { return zombies_; }
    const ZombieEconomy& economy() const { return economy_; }
    std::uint16_t zombie_round() const { return survival_.wave; }
    std::uint16_t zombies_left() const { return survival_.remaining; }
    // The first round of each run (--zombie-round), for trying late rounds.
    // For measurement: keep up to `count` zombies alive at once, rising one a
    // tick, whatever the round and team size. 0 restores the normal rules.
    void set_zombie_crowd(std::uint8_t count) { zombie_crowd_ = std::min(count, kMaxZombieCrowd); }
    void set_zombie_start_round(std::uint16_t round) {
        zombie_start_round_ = std::clamp<std::uint16_t>(round, 1, kMaxZombieRound);
    }
    // Places one rising zombie at the walkable cell nearest `feet`, outside
    // the round's count. Tests and benchmarks only.
    bool add_zombie(glm::vec3 feet, ZombieKind kind = ZombieKind::Walker);
    std::vector<AcidView> acid() const;
    ZombieBossView boss() const;

    // Adds a bot in a normal player slot. Returns false when the server is
    // full. Bots are ordinary players whose commands are synthesized, so
    // snapshots, hit detection, scoring and replay recording need no special
    // cases for them.
    // Only offline games and private rooms opt in. Public servers never
    // use operator filler bots as cooperative teammates.
    void allow_zombie_teammates() { zombie_teammates_ = true; }
    bool add_bot(std::string name);
    bool set_bot_count(std::size_t count, eng::IServerTransport& net);
    std::uint8_t next_slot(std::string_view profile = {}) const;
    bool has_profile(std::string_view profile) const;
    bool reserved(std::string_view profile) const;
    std::size_t reservation_count() const;
    void prevent_rejoin(std::uint32_t peer);
    void send_identity(std::uint32_t peer, eng::IServerTransport& net) const;

    // Applies to every bot, including ones already in the match. Difficulty
    // is a property of the server, not of an individual bot.
    void set_bot_config(const BotConfig& config);

    // Career stats that outlive the process. Optional: with no store the
    // server behaves exactly as it did before, which is what keeps the
    // feature from being a new way for the server to fail to start.
    // The process owns a single store for all public rooms.
    void set_stats(StatsStore* store);
    // Private rooms may show and equip existing rewards but cannot award XP.
    void set_cosmetic_store(StatsStore* store) { cosmetic_store_ = store; }
    // Calendar time is supplied outside the simulation. Only the public
    // stats store sees it. Playback and prediction never use it.
    static std::uint32_t utc_day();
    void refresh_challenges(std::uint32_t day, eng::IServerTransport& net);
    MatchPhase phase() const { return phase_; }
    // Flushed at match end and on the last player leaving, not per kill --
    // a save is a file rewrite, and a 60 Hz server has better things to do.
    void save_stats() const;

    // Detection is evidence for an operator, never an input to the simulation.
    using ReviewSink = std::function<void(const Replay&, std::string_view)>;
    void set_review_sink(ReviewSink sink);
    // Opt-in, public matches only. The callback consumes one JSONL document
    // before returning. An interrupted match has no end record.
    using BalanceSink = std::function<void(std::string_view)>;
    void set_balance_sink(BalanceSink sink);
    void flush_balance();
    void flush_review();
    std::string suspects() const;
    AimReport aim_report(std::uint8_t id) const;

    void start_recording(std::filesystem::path path);
    // The sink receives only complete matches. An explicit path also
    // captures a partial match for local debugging.
    void set_replay_sink(std::function<void(const Replay&)> sink);
    bool recording() const { return recording_.has_value(); }
    std::uint32_t replay_checksum() const { return checksum_; }
    // Writes the recording started by start_recording(). No-op (returning
    // true) when not recording.
    bool write_replay() const;
    std::size_t player_count() const;

    // Public read-only views. Built on demand, outside the simulation tick.
    std::string status_json() const;
    std::string leaderboard_json() const;
    std::string ratings_json() const;
    void forfeit_absentees();

private:
    // Per connection. Neither the budget nor the listener's choices reset
    // on respawn or map change.
    struct VoiceState {
        static constexpr std::size_t kBurst = 640;
        std::size_t bytes = kBurst;
        std::bitset<kMaxPlayers> muted;
        std::array<std::uint8_t, kMaxPlayers> active_ticks{};

        void advance();
        bool listen(std::uint8_t sender);
    };

    struct Player {
        std::uint32_t peer = 0;
        std::string name;
        std::string profile;  // SHA-1 of the recovery code, never the code itself
        bool allow_resume = true;
        std::string balance_alias;  // Anonymous slot occupant, never a name or address.
        // A bot has no peer: nothing is ever sent to it, and its commands
        // come from decide() instead of the network.
        bool is_bot = false;
        BotState bot_state;
        std::array<std::uint32_t, kMaxPlayers> visible_since{};
        float kick_yaw = 0;
        float kick_pitch = 0;
        BotMemory memory;
        std::optional<SurvivalEnemy> invader;
        Downed down{};
        bool use_pressed = false;
        std::optional<std::size_t> repairing;
        std::uint8_t repair_ticks = 0;
        std::uint32_t down_tick = 0;
        std::uint32_t hurt_tick = 0;  // the last tick any damage landed
        float stride = 0.0f;
        PlayerState state;
        std::unique_ptr<eng::CharacterController> controller;
        float view_yaw = 0.0f;
        float view_pitch = 0.0f;

        // Which side, assigned by the server on join and never by the client.
        Team team = Team::A;

        std::uint8_t pose_flags() const {
            return (state.on_ground ? kFlagOnGround : 0u) | (alive ? kFlagAlive : 0u) |
                   (state.crouching ? kFlagCrouching : 0u) |
                   (state.sprinting ? kFlagSprinting : 0u) | (team == Team::B ? kFlagTeamB : 0u);
        }

        // Grenades (M55). `cooking` is the pin being out: the server sets it
        // when it sees the button go down and clears it on release, so the
        // cook time is measured here rather than reported by a client.
        std::uint8_t grenades = kGrenadesPerLife;
        bool cooking = false;
        float cook_remaining = 0.0f;

        // Combat (authoritative).
        Health health;
        StreakState streak;
        Wallet wallet{.tactical = GrenadeKind::Smoke};
        std::uint32_t blind_ticks = 0;
        bool damaged = false;
        bool observing = false;  // joined after the buy phase
        std::uint32_t last_input_tick = 0;
        Loadout loadout;
        // A class picked mid-life remains pending until the next spawn.
        PlayerClass selected{};
        PlayerClass active_class{};
        Arsenal arsenal;
        Perk perk = Perk::Quickdraw;
        std::optional<std::uint32_t> last_class_choice;
        // The newest input sequence whose weapon tick `loadout` includes
        // (M57). WeaponStatus carries it so the owner's client can resume
        // its predicted tick from exactly this state and replay only the
        // commands after it. Tracked rather than read off
        // last_processed_input because a status can go out mid-tick -- the
        // grenade button is handled before the weapon tick -- and then the
        // loadout does not yet include the command being processed.
        std::uint32_t weapon_sequence = 0;
        bool alive = true;
        float respawn_remaining = 0.0f;
        MatchRow stats{};
        std::uint16_t human_streak = 0;
        std::array<std::uint32_t, 2> recent_kills{};
        bool human_kill = false;
        float damage_dealt = 0.0f;
        std::uint32_t life_ticks = 0;
        AssistTracker assists;
        std::optional<std::uint8_t> vote;
        std::uint32_t last_vote_tick = 0;

        std::uint32_t last_processed_input = 0;
        std::map<std::uint32_t, InputCommand> pending;  // seq -> command
        InputCommand last_command;                      // reused when starved
        InputTiming input_timing;

        // The last couple of seconds of where this player was looking, so a
        // victim can be shown their own death from the killer's eyes.
        // Separate from `history` below: that one is half a second of
        // positions for rewind, this is seconds of positions AND angles.
        ViewTrail trail;

        // Lag compensation: recent positions + the client's claimed view
        // tick (already range-limited at deserialization, clamped on use).
        PositionHistory history;
        std::uint32_t view_tick = 0;

        // Per viewpoint, so a dead teammate sees the same hold window
        // as the player being watched, including when that player is a bot.
        std::array<std::optional<std::uint32_t>, kMaxPlayers> last_visible{};
        std::bitset<kMaxPlayers> replicated;
        float input_rtt_seconds = 0.0f;

        // Basic abuse accounting.
        int input_packets_this_second = 0;
        int bad_messages = 0;
        // Chat is rate limited per player, in ticks rather than wall clock so
        // it shares the simulation's one source of time. A player who talks
        // faster than this is simply not relayed -- silently, because telling
        // a spammer they were throttled is a second message per attempt.
        std::uint32_t last_chat_tick = 0;
        bool has_chatted = false;
        VoiceState voice;
        PingBudget ping_budget;
        bool cosmetic_dirty = false;
        std::optional<std::uint32_t> last_equip;
        std::optional<std::uint32_t> last_spray_attempt;
        std::optional<std::uint32_t> last_spray;
        SnapshotHistory snapshots;
    };

    // Disconnected players leave the world, objectives and visibility
    // immediately. Their slots cannot be given away during this grace period.
    struct Reservation {
        std::unique_ptr<Player> saved;
        std::uint32_t since = 0;
        std::uint8_t round = 0;
    };
    std::array<Reservation, kMaxPlayers> held_{};
    // Each entry retains its pre-match rating even after a forfeit frees the slot.
    struct Entrant {
        std::string name;
        std::string profile;
        SkillRating skill;
        Team team;
        std::uint8_t id;
    };
    std::array<std::optional<Entrant>, kMaxPlayers> entrants_{};
    std::set<std::string> forfeits_;
    std::optional<std::uint16_t> replay_sides_;
    SkillRating skill_of(std::string_view profile) const;
    Team split_teams(eng::IServerTransport& net, std::uint8_t joining = kNoPlayer,
                     std::string_view profile = {});
    void track_entrants();
    void rate_entrant(const Entrant& entrant, bool left);
    void forfeit(std::uint8_t id);
    void expire_reservations();
    void restore_player(Player& player, Reservation& reservation, std::uint8_t id);
    ProfileProgressMsg profile_progress(std::uint8_t id, bool level_up = false) const;
    void handle_equip(std::uint8_t id, Cosmetics choice, eng::IServerTransport& net);
    void handle_spray(std::uint8_t id, eng::IServerTransport& net);
    void send_profiles(std::uint8_t newcomer, eng::IServerTransport& net) const;
    void credit_profiles(eng::IServerTransport& net);
    std::uint32_t challenge_day_ = 0;
    bool counts_for_challenges(std::uint8_t id) const;
    void send_challenges(std::uint8_t id, eng::IServerTransport& net,
                         std::uint64_t completed = 0) const;
    struct Credit {
        Metric metric;
        std::uint16_t amount = 1;
    };
    void challenge_event(std::uint8_t id, eng::IServerTransport& net,
                         std::initializer_list<Credit> credits);
    void challenge_kill(std::uint8_t id, KillSource source, std::uint8_t weapon, bool headshot,
                        eng::IServerTransport& net);
    void join_player(std::uint32_t peer, const std::string& name, std::uint32_t sequence,
                     eng::IServerTransport& net, const std::string& profile,
                     const PlayerClass& choice, std::optional<Team> preserved_team = {});

    // Mode hooks run in simulation order. Capture the phase gates once, before
    // any player acts, and resolve objectives after the last damage of the tick.
    struct ModeTick {
        bool round_or_wave;
        bool shopping;
        bool frozen;
    };
    ModeTick begin_mode_tick(eng::IServerTransport& net);
    void apply_mode_input(Player& player, InputCommand& command, const ModeTick& gates,
                          eng::IServerTransport& net);
    bool mode_uses_action(std::uint8_t id, const InputCommand& command) const;
    void finish_mode_tick(eng::IServerTransport& net);
    void mode_death(std::uint8_t victim_id, eng::IServerTransport& net);
    void mode_kill(std::uint8_t killer_id, std::uint8_t victim_id, KillSource source,
                   std::uint8_t weapon, eng::IServerTransport& net);
    void mode_leave(std::uint8_t player_id, eng::IServerTransport& net);
    void mode_join(Player& player, std::uint8_t slot);
    void respawn_player(std::uint8_t player_id, eng::IServerTransport& net);

    void set_spawn_loadout(Player& player, std::uint8_t id);
    void restrict_loadout(Player& player) const;
    void step_objectives(eng::IServerTransport& net);
    void ladder_kill(std::uint8_t killer, std::uint8_t victim, std::uint8_t weapon,
                     eng::IServerTransport& net);
    void handle_class_choice(Player& player, eng::ByteReader& reader, eng::IServerTransport& net);
    void handle_hello(std::uint32_t peer, eng::ByteReader& reader, eng::IServerTransport& net);
    // Swaps in the next map: rebuilds the collision world, re-seats every
    // player's controller in it, and tells the clients. Returns false when
    // there is no rotation to advance.
    bool advance_map(eng::IServerTransport& net);
    std::size_t roster_limit() const;
    void open_vote();
    void handle_vote(std::uint8_t sender, eng::ByteReader& reader, eng::IServerTransport& net);
    void handle_chat(std::uint8_t sender, eng::ByteReader& reader, eng::IServerTransport& net);
    void handle_ping(std::uint8_t sender, Callout callout, eng::IServerTransport& net);
    void handle_voice(std::uint8_t sender, MessageType type, eng::ByteReader& reader,
                      eng::IServerTransport& net);
    void handle_input(Player& player, eng::ByteReader& reader, eng::IServerTransport& net);
    // Gathers what a bot can perceive. Lives here, not in decide(), so the
    // decision layer stays a pure function with no world access.
    InputCommand zombie_bot_command(std::uint8_t id);
    BotSenses sense_for_bot(std::uint8_t bot_id, const BotConfig& config);
    std::uint16_t bot_noise(std::uint8_t source, float radius, bool suppressed = false);
    void send_fire_event(const FireEventMsg& event, eng::IServerTransport& net);
    void bot_step(std::uint8_t source, glm::vec3 from);
    std::vector<glm::vec3> teammate_paths(std::uint8_t id) const;
    bool bomb_spotted_ = false;
    glm::vec3 spotted_bomb_{0.0f};
    std::uint32_t spotted_at_ = 0;
    void drop_player(std::uint8_t player_id, eng::IServerTransport& net);
    std::optional<std::uint8_t> find_player_by_peer(std::uint32_t peer) const;
    std::uint8_t viewpoint(std::uint8_t recipient) const;
    void forget_visibility(std::uint8_t id);
    void send_snapshots(eng::IServerTransport& net);

    // Combat.
    void launch(std::uint8_t shooter, const InputCommand& command, eng::IServerTransport& net);
    void step_rockets(eng::IServerTransport& net);
    AimSample aim_sample(std::uint8_t id, const InputCommand& command, bool held) const;
    void check_aim(std::uint8_t id);
    void reset_aim(std::uint8_t id, bool new_player);
    std::array<AimReview, kMaxPlayers> aim_{};
    std::bitset<kMaxPlayers> reported_;
    std::string reports_, previous_reports_;
    ReviewSink review_sink_;
    bool reviewed_ = false;

    void fire_hitscan(std::uint8_t shooter_id, const InputCommand& command, bool stab,
                      AimSample& sample, eng::IServerTransport& net);
    // HP lost by [victim][attacker] during both current lives. The extra
    // attacker column covers unowned damage, including the horde.
    std::array<std::array<float, kMaxPlayers + 1>, kMaxPlayers> exchange_{};
    void clear_exchange(std::uint8_t id);
    void damage_player(std::uint8_t victim_id, std::uint8_t attacker, float amount, HitZone zone,
                       eng::IServerTransport& net, KillSource source = KillSource::Weapon,
                       std::uint8_t weapon = kMaxWeapons);
    void kill_player(std::uint8_t victim_id, std::uint8_t killer_id, eng::IServerTransport& net,
                     KillSource source = KillSource::Weapon, bool headshot = false,
                     std::uint8_t weapon = kMaxWeapons);
    void release_bomb(std::uint8_t player_id);
    void prepare_search_player(Player& player, bool survived);
    void purchase(Player& player, BuyItem item, eng::IServerTransport& net);
    void step_search(eng::IServerTransport& net);
    // Duel (M104): rounds of one life each. See game/shared/duel.h.
    void step_duel(eng::IServerTransport& net);
    // The two spawns furthest apart, swapped each round, so a duel always
    // starts across the whole arena.
    std::optional<glm::vec3> duel_spawn(Team team) const;
    std::array<Interaction, kMaxPlayers> hold_inputs() const;
    void step_survival(eng::IServerTransport& net);
    void start_wave(eng::IServerTransport& net);
    bool send_invader(eng::IServerTransport& net);
    void revive(std::uint8_t id, eng::IServerTransport& net);
    void between_waves(eng::IServerTransport& net);
    SurvivalView survival_view(const std::bitset<kMaxPlayers>& visible) const;
    // Zombies (M126): server_zombies.cpp. Rounds share survival_'s view.
    bool zombie_team_down(eng::IServerTransport& net);
    void step_zombies(eng::IServerTransport& net);
    void step_zombie_traps(eng::IServerTransport& net);
    void call_zombie_exfil(std::uint8_t id, eng::IServerTransport& net);
    void land_zombie_exfil(eng::IServerTransport& net);
    void start_zombie_round(eng::IServerTransport& net);
    void zombie_round_cleared(eng::IServerTransport& net);
    bool spawn_zombie();
    void clear_zombies();
    void damage_zombie(std::size_t index, std::uint8_t attacker, float amount, HitZone zone,
                       eng::IServerTransport& net, bool knife = false);
    void kill_zombie(std::size_t index, std::uint8_t attacker, eng::IServerTransport& net);
    void burst_bloater(glm::vec3 origin, std::uint8_t attacker, eng::IServerTransport& net);
    void launch_acid(const Zombie& zombie);
    void step_acid(eng::IServerTransport& net);
    void reset_zombie_economy();
    void reset_zombie_wallet(std::uint8_t id, std::uint32_t points);
    void lose_latest_perk(std::uint8_t id, eng::IServerTransport& net);
    void refresh_routes();
    void invalidate_routes();
    void zombie_use(std::uint8_t id, bool held, eng::IServerTransport& net);
    void give_points(std::uint8_t id, std::uint32_t amount);
    std::vector<ZombieView> zombie_views(std::uint8_t viewer) const;
    std::size_t zombie_team() const;
    std::size_t live_zombies() const;
    void sample_highlight();
    void end_match(eng::IServerTransport& net);
    void update_match(eng::IServerTransport& net);
    void restart_match(eng::IServerTransport& net);
    template <typename Message>
    static std::vector<std::uint8_t> encode(const Message& message) {
        eng::ByteWriter writer;
        write(writer, message);
        return {writer.data().begin(), writer.data().end()};
    }
    void broadcast_reliable(const std::vector<std::uint8_t>& data, eng::IServerTransport& net);
    void send_weapon_status(const Player& player, eng::IServerTransport& net);
    MatchStateMsg match_state() const;
    // The team a joining player goes on: whichever has fewer, ties to A. Bots
    // count, so a solo player never ends up alone against four of them.
    Team assign_team() const;
    // Spawn selection is team-aware (M52): the point furthest from the nearest
    // LIVING ENEMY, so a team does not respawn into the side that just wiped
    // it. Falls back to the old round-robin when no enemy is alive to measure
    // against, which is also what keeps free-for-all behaviour unchanged when
    // everyone happens to be on one team.
    glm::vec3 pick_spawn(Team team);
    // Evens the sides. Only ever called between matches: moving somebody
    // mid-fight is worse than a 3v2.
    void rebalance_teams();
    // Grenades: the button edge, the flight, and the blast.
    void throw_grenade(std::uint8_t player_id, GrenadeKind kind, float fuse);
    void update_grenade_button(std::uint8_t player_id, const InputCommand& command,
                               eng::IServerTransport& net);
    void step_pickups(eng::IServerTransport& net);
    void step_grenades(eng::IServerTransport& net);
    void detonate(const GrenadeState& grenade, eng::IServerTransport& net,
                  KillSource source = KillSource::Grenade);
    void frag_blast(glm::vec3 origin, std::uint8_t attacker, Team team, KillSource source,
                    eng::IServerTransport& net);
    Contestants contestants() const;
    void activate_reward(std::uint8_t id, const InputCommand& command);
    void step_rewards(eng::IServerTransport& net);
    void damage_sentry(std::uint8_t owner, float amount);
    LeaderboardMsg leaderboard() const;
    void send_leaderboard(std::uint32_t peer, eng::IServerTransport& net) const;

    HouseRules rules_;
    MoveConfig move_ = move_config(rules_);
    eng::PhysicsWorld world_;
    // The bots' walkability grid for the current map (M58), built from the
    // same meshes as world_. One per rotation entry is built up front, like
    // the collision is loaded up front: a rebuild on the handover tick would
    // be a stall on the tick everyone is being respawned.
    NavGrid nav_;
    std::vector<NavGrid> rotation_nav_;
    MapMarkers markers_;
    DoorCollision door_collision_;
    std::uint32_t open_doors_ = 0;
    void set_open_doors(std::uint32_t opened);
    void use_door(std::uint8_t id, const InputCommand& command, std::uint32_t& toggled);
    BreakState cover_;
    BreakCollision cover_collision_;
    void sync_cover(std::uint64_t previous);
    void restore_cover();
    void explode_cover(glm::vec3 origin, float radius, float damage, float contact_radius = 0.0f);
    std::string map_name_;
    std::shared_ptr<const std::string> shared_json_;
    std::vector<MapGeometry> rotation_;
    std::size_t operator_maps_ = 0;  // Featured maps follow this permanent prefix.
    std::size_t rotation_index_ = 0;
    Arsenal arsenal_;
    std::array<std::optional<Player>, kMaxPlayers> players_;
    BotConfig bot_config_;
    std::uint16_t last_gunshot_bots_ = 0;
    struct RallyPoint {
        glm::vec3 position;
        std::uint32_t tick;
    };
    std::array<std::optional<RallyPoint>, 2> rally_{};
    StatsStore* stats_ = nullptr;
    StatsStore* cosmetic_store_ = nullptr;
    friend class SpectatorStream;
    // Enabled only for routed rooms. The stream drains these after each
    // tick. It owns the delay queue so no live peer can select it as a baseline.
    bool watchable_ = false;
    std::vector<std::vector<std::uint8_t>> observer_events_;
    std::vector<std::uint8_t> observer_snapshot_;
    std::vector<std::uint8_t> observer_grenades_;
    void observe(const std::vector<std::uint8_t>& data);
    friend class MatchReplay;
    void begin_replay(bool restarted);
    void record_input(const eng::NetEvent& event);
    void record_event(ReplayEvent event);
    void record_broadcast(const std::vector<std::uint8_t>& bytes);
    void record_mark(bool kill, std::uint8_t id);
    void finish_replay_tick();
    std::string replay_alias(const std::string& profile);
    struct Balance {
        std::uint32_t start = 0;
        std::uint32_t aliases = 0;
        std::size_t humans = 0;
        std::size_t bots = 0;
        // Per victim, the first tick each attacker hit this life. Zero is unused.
        std::array<std::array<std::uint32_t, kMaxPlayers>, kMaxPlayers> first{};
        std::string events;
        bool truncated = false;
    };
    BalanceSink balance_sink_;
    std::unique_ptr<Balance> balance_;
    void balance_tick();
    void balance_depart(std::uint8_t id);
    std::string balance_identity(std::uint8_t id);
    void balance_append(std::string line);
    void balance_combat(std::uint8_t victim, std::uint8_t attacker, KillSource source,
                        std::uint8_t weapon, bool headshot, std::optional<float> damage = {},
                        float absorbed = 0);
    void balance_objective(const ObjectiveEventMsg& event);
    void balance_objective(std::string_view kind, std::uint8_t id, Team team,
                           std::uint16_t index = 0);
    std::string balance_result();
    std::function<void(const Replay&)> replay_sink_;
    std::optional<Replay> recording_;
    std::map<std::string, std::string> aliases_;
    std::size_t replay_bytes_ = 0;
    std::uint32_t checksum_ = 0;
    bool ready_up_ = false;
    bool series_ = false;
    bool overtime_ = false;
    bool allow_pauses_ = false;
    bool hold_warmup_ = false;
    bool hold_intermission_ = false;
    std::uint8_t pause_team_ = kNoPlayer;
    std::uint16_t pause_ticks_ = 0;
    std::uint32_t paused_elapsed_ = 0;
    void begin_pause(Team team);
    void paused_step(eng::IServerTransport& net);

    bool replaying_ = false;
    bool replay_first_tick_ = false;
    bool replay_complete_ = false;
    HighlightRecorder highlight_;
    bool highlight_kill_ = false;
    std::filesystem::path replay_path_;
    std::uint32_t tick_ = 0;
    std::uint32_t last_snapshot_rays_ = 0;
    std::size_t next_spawn_ = 0;
    // Team kills, indexed by Team. Not derived from the per-player scores:
    // those disappear when a player leaves and a team's kills do not.
    std::array<std::uint16_t, 2> team_kills_{};
    std::vector<GrenadeState> grenades_;
    std::vector<RocketState> rockets_;
    std::vector<SmokeCloud> smoke_;
    std::uint8_t next_grenade_id_ = 1;

    std::vector<std::uint16_t> pickup_ticks_;
    std::array<std::optional<StrikeView>, kMaxPlayers> strikes_{};
    std::array<std::optional<Sentry>, kMaxPlayers> sentries_{};
    RoundView round_{};
    SurvivalView survival_{};
    std::uint16_t spawned_ = 0;
    std::uint32_t next_invader_tick_ = 0;
    std::array<std::optional<Zombie>, kMaxZombies> zombies_{};
    struct Acid {
        AcidView view;
        glm::vec3 velocity{};
    };
    std::vector<Acid> acid_;
    std::vector<glm::vec3> bursts_;
    // Freeze the schedule at the start of the round. A stranded zombie
    // rejoins its own queue so the boss cannot vanish or be drawn twice.
    std::size_t zombie_round_team_ = 0;
    std::size_t zombie_ordinal_ = 0;
    std::vector<ZombieKind> zombie_retries_;
    FlowField flow_;
    ZombieEconomy economy_;
    std::array<std::vector<ZombiePerk>, kMaxPlayers> perk_order_{};
    ZombieBarrierCollision barrier_collision_;
    std::array<std::uint8_t, kMaxPlayers> paid_repairs_{};
    bool zombie_teammates_ = false;
    bool zombie_self_revive_spent_ = false;
    std::uint16_t zombie_serial_ = 0;
    std::uint16_t zombie_queue_ = 0;  // still to rise this round
    std::uint32_t next_zombie_tick_ = 0;
    std::uint16_t zombie_start_round_ = 1;
    std::uint8_t zombie_crowd_ = 0;
    Objectives objectives_;
    void start_party(eng::IServerTransport& net);
    void step_party(eng::IServerTransport& net);
    void party_join(Player& player);
    void infect(std::uint8_t id, eng::IServerTransport& net);
    bool party_started_ = false;
    std::uint32_t infection_ticks_ = kInfectionTicks;
    std::uint32_t lone_ticks_ = 0;
    std::uint8_t party_winner_ = kNoPlayer;
    std::uint8_t gun_winner_ = kNoPlayer;
    bool warmup_enabled_;
    Warmup warmup_{};
    MatchPhase phase_;
    float match_remaining_ = static_cast<float>(rules_.time_limit);
    std::uint32_t match_ticks_ = 0;
    std::uint32_t restart_ticks_ = 0;
    MatchSummaryMsg summary_;
    VoteTallyMsg tally_;
    std::array<std::size_t, 3> vote_maps_{};
};

}  // namespace game
