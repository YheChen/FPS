#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/input_command.h"
#include "game/shared/move_config.h"
#include "game/shared/nav.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

// Bot decision-making.
//
// A bot is not a special kind of entity: it is a player whose InputCommands
// are synthesized instead of received. It occupies a normal player slot, so
// movement, hit detection, scoring, snapshots and replay recording all treat
// it exactly like a human. That is deliberate -- a parallel "bot movement"
// path would stop being a test of the real simulation, and would drift.
//
// `decide` is a pure function of (state, senses, config, seed). It never
// touches the physics world, so the whole decision layer is unit-testable
// without a map, a server or a GPU. Gathering the senses is the server's job.
namespace game {

struct BotConfig {
    float turn_speed = 3.2f;           // radians/sec toward the aim point
    float sight_range = 45.0f;         // metres
    float fire_cone_radians = 0.06f;   // only shoots when aim is this close
    float preferred_range = 11.0f;     // backs off when nearer than this
    float engage_range = 26.0f;        // closes when further than this
    float strafe_seconds = 1.6f;       // between strafe direction flips
    float wander_seconds = 2.8f;       // between idle heading changes
    float jump_chance = 0.010f;        // per tick while engaging
    float wall_avoid_distance = 2.2f;  // turns away inside this

    // --- grenades ---------------------------------------------------------
    //
    // A bot throws when it can see an enemy inside the arc's actual reach. It
    // does NOT always cook: a bot that cooks every throw is one behaviour
    // repeated, and the whole point of a fuse you control is that the timing
    // varies. Half its throws leave immediately and the rest are held for a
    // roll of up to grenade_cook_max_seconds.
    //
    // The cap is well under kGrenadeFuseSeconds on purpose. A bot that blows
    // itself up is funny once and then simply removes an opponent for free,
    // which is a worse fight than one that throws slightly early.
    float grenade_chance_per_second = 0.5f;  // while an enemy is in sight
    float grenade_min_range = 4.0f;          // closer than this and it is on itself
    float grenade_cook_chance = 0.5f;        // how often a throw is cooked AT ALL
    float grenade_cook_max_seconds = 1.1f;

    // --bot-weapon pins a slot for automated runs. Otherwise choose by range.
    std::optional<std::uint8_t> weapon_slot;

    // --- the three things that make a bot beatable -----------------------
    //
    // Without these a bot's aim converges on its target and then STAYS there,
    // exactly, forever, however the target moves. `turn_speed` bounds how
    // fast it gets on target; nothing bounded how well it held. Steady-state
    // error was zero, which is not a hard opponent so much as an impossible
    // one.

    // Seconds a target must be continuously visible before the bot reacts to
    // it at all -- no turning, no firing. Human reaction to an unexpected
    // visual stimulus is roughly 0.2-0.3 s, and a bot without any is the
    // single most inhuman thing about it.
    float reaction_seconds = 0.40f;

    // Peak angular aim error, radians. This is an ANGLE, so the linear miss
    // it produces grows with distance -- which is what makes long shots
    // genuinely unreliable while a point-blank fight stays deadly. 0.085 rad
    // is about 1.7 m of sway at 20 m, against a capsule 0.4 m in radius.
    float aim_error_radians = 0.085f;

    // How fast that error wanders. Slow on purpose: fast jitter would average
    // back onto the target across a burst and read as a twitch, where a slow
    // sway makes whole bursts miss the way a real player's do.
    float aim_drift_hz = 0.55f;

    // Trigger discipline, and the one that actually decides how lethal a bot
    // is. The rifle fires 600 rpm for 25 damage against 100 health, so a held
    // trigger kills in 0.4 s of hits -- at which point aim error only changes
    // how long "a moment" is, not the outcome. A bot that held the trigger
    // from first sight until someone died was never really an aiming problem.
    //
    // These also give a human the thing they actually need, which is a gap:
    // time to break line of sight, close, or shoot back.
    float burst_seconds = 0.24f;        // ~2-3 rounds from the rifle
    float burst_pause_seconds = 0.90f;  // then off the trigger

    // --- routes (M58) -------------------------------------------------------
    //
    // How a bot gets somewhere it cannot walk straight to. None of these is a
    // difficulty knob: a bot that cannot find the ramp is not easier, it is
    // broken.

    // A route to a moving target is recomputed this often. The target has
    // walked on by then, but a route to where it was half a second ago still
    // goes round the same pillar.
    float route_repath_seconds = 0.5f;
    // Distance in metres, including height, at which a waypoint counts as
    // reached. Allow for the controller's wobble around a point.
    float route_waypoint_radius = 0.7f;
    // A bot that has somewhere to go and has not moved this far in this long
    // is caught on something the grid did not predict. The route is dropped
    // and chosen again rather than pushed into the same thing forever.
    float route_stuck_seconds = 1.5f;
    float route_stuck_distance = 0.35f;
    // Roaming picks somewhere at least this far away, so an idle bot crosses
    // the arena rather than pacing one corner of it.
    float route_roam_min_distance = 10.0f;
};

// Presets, so difficulty is a launch flag rather than a recompile.
//
// `Deadly` is the pre-existing behaviour -- zero reaction time, zero aim
// error -- kept because it is the useful control case when measuring whether
// a change to movement or hit detection made bots better or worse.
enum class BotSkill : std::uint8_t { Easy, Normal, Hard, Deadly };

// One player as a bot's target selection sees them. Deliberately not the
// server's Player: this is the whole of what the rule below needs, which is
// what lets the rule be tested without a ServerGame, a transport or a match.
struct BotTarget {
    glm::vec3 position{0.0f};
    Team team = Team::A;
    bool alive = false;
};

// Index of the nearest LIVING ENEMY, or nullopt when there is none.
//
// This exists as a named, pure function because it is a RULE, and the version
// of it that lived inline in the server was wrong for a whole milestone: it
// took the nearest living PLAYER while its comment said "enemy", which was the
// same sentence until teams existed. A bot then locks onto whichever teammate
// is closest and empties magazine after magazine into someone it cannot hurt.
//
// It resisted testing through the server -- a bot-blind build still lands
// plenty of cross-team hits by chance, so no assertion on damage counts could
// separate the two -- which is exactly why the rule is out here now.
std::optional<std::size_t> nearest_enemy(const glm::vec3& from, Team team,
                                         std::span<const BotTarget> candidates);

// Where the bot should move, independently of whom it aims at. The server
// assigns defenders so a lone bot on either side can always attack.
std::optional<glm::vec3> objective_goal(const ObjectiveState& objectives,
                                        const std::array<glm::vec3, 2>& bases, glm::vec3 position,
                                        Team team, std::uint8_t id, bool defend);

BotConfig bot_config_for(BotSkill skill);
// Keep the skill preset's aim and timing. Aggressive bots close sooner,
// careful ones prefer to fight from farther away.
BotConfig bot_personality(const BotConfig& config, std::uint8_t id);
const char* bot_skill_name(BotSkill skill);
std::optional<BotSkill> bot_skill_from_name(std::string_view name);

// Centre of the head zone for both visibility and weapon aim.
float bot_head_height(bool crouching, const MoveConfig& movement);

// Everything a bot can perceive this tick. Explicit rather than a pointer to
// the world, so `decide` stays pure and a test can hand it any situation.
struct BotSenses {
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
    bool on_ground = false;

    std::uint32_t blind_ticks = 0;
    bool has_target = false;
    std::uint8_t target_id = kNoPlayer;
    glm::vec3 target_position{0.0f};
    // Keep the feet for pursuit. Only a visible target in a headshots-only
    // game supplies a head height, measured from those feet.
    float eye_height = 1.6f;
    std::optional<float> target_head_height;
    // False when the target is known but behind cover: the bot keeps moving
    // toward its last seen position without shooting a wall.
    bool target_visible = false;
    // Most recent enemy sound, while the server still considers it fresh.
    // A bearing to investigate, never enough information to shoot.
    std::optional<glm::vec3> heard;

    // Distance to the nearest obstacle straight ahead. Large means clear.
    float forward_clearance = 1000.0f;

    // Whether there is a grenade left to throw this life. The decision layer
    // cannot see the loadout, and a bot that pulls a pin it does not have
    // would hold a button forever waiting for a throw that never happens.
    bool has_grenade = false;

    // The next point on the bot's route (M58), from navigate(). Absent when
    // there is no grid, no route, or the bot has arrived; decide() then
    // steers the way it always did -- straight at the target, away from the
    // nearest wall.
    bool has_waypoint = false;
    glm::vec3 waypoint{0.0f};
    // Read-only routing data for this decision, never retained in BotState.
    const NavGrid* navigation = nullptr;
    bool used_last_tick = false;

    // Exact destination, retained after navigate() exhausts the waypoints.
    // A bot capturing a point must stay there while fighting.
    std::optional<glm::vec3> objective;
    float objective_radius = 0.5f;  // Leave room when regrouping on a teammate.
    BuyItem purchase = BuyItem::None;
    bool interact = false;
    std::optional<std::uint8_t> equipped;  // Forced slot, e.g. the current Gun Game rung.
    std::size_t weapon_count = kMaxWeapons;
    std::uint8_t owned = 0xff;
    std::uint8_t held_slot = kRifleSlot;
    bool release_trigger = false;  // semi-automatic, held last tick
    bool use_reward = false;
    bool mark_strike = false;
    bool ready_to_slide = false;
    bool sliding = false;
};

// Only navigate() chooses a route. The command also remembers when a
// bot has committed to boarding a platform on that route.
struct BotRoute {
    std::vector<glm::vec3> points;  // from find_path: the goal is the last
    std::size_t next = 0;           // index into points; == size() when done
    glm::vec3 goal{0.0f};
    bool roaming = false;        // a goal of the bot's own choosing, not an enemy
    bool entering_link = false;  // keep steering to the trigger until it fires
    bool crossing = false;       // do not replan from a lift or halfway up a ladder
    bool boarding = false;       // keep walking once a safe boarding window was chosen
    float repath_timer = 0.0f;
    // Stuck detection: where the bot last made progress, and for how long it
    // has failed to since.
    glm::vec3 progress_anchor{0.0f};
    float stuck_timer = 0.0f;
};

// Carried between ticks. Kept separate from the senses so the decision
// function can stay a pure transformation of the two.
struct BotState {
    float strafe_timer = 0.0f;
    float wander_timer = 0.0f;
    float strafe_sign = 1.0f;
    float wander_yaw = 0.0f;
    float aim_yaw = 0.0f;
    float aim_pitch = 0.0f;
    // Accumulated seconds, driving the aim wander. A continuous time base is
    // what lets the error be smooth; the per-tick `seed` cannot provide one.
    float aim_time = 0.0f;
    // Fixed once per bot, so two bots sharing a config do not sway in
    // lockstep and read as one opponent duplicated.
    float aim_phase = 0.0f;
    // How long the current target has been continuously visible, for the
    // reaction delay. Held (not reset) while a known target is behind cover:
    // the bot already knows it is there, and re-reacting on every flicker of
    // line-of-sight would be its own artefact.
    float target_seen_seconds = 0.0f;
    float heard_seconds = 0.0f;  // listening never primes the visual reaction timer
    // Trigger discipline: seconds left in the current burst or pause.
    float burst_timer = 0.0f;
    bool bursting = false;
    // Grenade: seconds of hold left once a throw is committed to. Held rather
    // than re-rolled each tick, because the cook duration IS the decision --
    // rolling every tick would give every bot the same expected fuse and undo
    // the variety this exists for. Negative means "not throwing".
    float grenade_hold_seconds = -1.0f;
    // Last visible feet of the current enemy, including their floor. Clear
    // the id with the route on respawn and map changes.
    std::uint8_t last_seen_id = kNoPlayer;
    glm::vec3 last_seen_position{0.0f};
    // The route being walked (M58). Reset by the server on respawn and on a
    // map change, when the points stop describing anything.
    BotRoute route;
    bool pad_flight = false;  // coast to the solved landing without air steering
    bool initialized = false;
};

// Remember the target for navigation only. Objectives (including pickups)
// take priority, and a fresh sighting still updates the next pursuit.
std::optional<glm::vec3> pursuit_goal(BotState& state, const BotSenses& senses,
                                      const BotConfig& config);

// Chooses where the bot should be heading and returns the next point to walk
// toward, or nullopt when there is nowhere to go: no grid, no route to the
// target, or already there.
//
// With `chase` set the route leads to it and is refreshed on a timer; without
// it the bot roams, picking somewhere reachable and far enough away to be a
// walk. Pure, like decide(): the grid is immutable data, the randomness is a
// hash of `seed`, and the only thing written is `state.route`. Gathering
// `chase` and teammates' routes is the server's job.
std::optional<glm::vec3> navigate(BotState& state, const NavGrid& grid, const glm::vec3& position,
                                  const std::optional<glm::vec3>& chase, const BotConfig& config,
                                  float dt, std::uint32_t seed,
                                  std::span<const glm::vec3> teammates = {},
                                  const MoveConfig& movement = kMove);

// Use the same view ray and input buttons as a player to open a door,
// climb or board a waiting platform. Shared by ordinary and Zombie allies.
void follow_moving_route(InputCommand& command, BotState& state, const BotSenses& senses);

// Steer along a unit direction in the XZ plane while looking along yaw.
void press_toward(InputCommand& command, const glm::vec2& direction, float yaw);

// Yaw that points from `from` toward `to`, in the project's convention
// (yaw 0 looks down -Z, positive yaw turns toward +X).
float yaw_towards(const glm::vec3& from, const glm::vec3& to);

// Shortest signed angular difference from `current` to `target`, in
// (-pi, pi]. Turning the long way round is the classic bug here.
float shortest_angle_delta(float current, float target);

// Produces this tick's command. `seed` should vary per (tick, bot) and is
// hashed internally: the randomness is deterministic, so a recorded match
// containing bots replays exactly like any other.
InputCommand decide(BotState& state, const BotSenses& senses, const BotConfig& config, float dt,
                    std::uint32_t seed, const MoveConfig& movement = kMove);

}  // namespace game
