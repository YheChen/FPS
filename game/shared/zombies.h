#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/lag_comp.h"
#include "game/shared/map_markers.h"
#include "game/shared/nav.h"
#include "game/shared/protocol.h"

// Zombies (M126): a co-op horde mode.
//
// Survival's enemies are armed bots in player slots, so a wave can never be
// larger than the free slots and every enemy costs a Jolt character, sight
// rays and an A* route every tick. A zombie is a small record in a fixed pool
// instead. It walks a flow field that the server builds from the nav grid a
// few times a second toward the nearest standing player, keeps clear of the
// others, never leaves the walkable cells, and swings when a player is close.
//
// Everything here is a pure function of its inputs, seeded from the zombie's
// serial, so a replay that re-runs the server re-runs the horde exactly.
namespace game {

inline constexpr std::size_t kMaxZombies = 64;
inline constexpr std::uint8_t kMaxZombiePlayers = 8;
inline constexpr std::uint8_t kMaxZombieBots = 3;
inline constexpr float kZombieRadius = 0.4f;
inline constexpr float kZombieHeight = 1.7f;
inline constexpr std::uint16_t kZombieBreakTicks = 10 * 60;
inline constexpr std::uint16_t kZombieRiseTicks = 60;
inline constexpr std::uint16_t kZombieTearTicks = 60;
inline constexpr std::uint16_t kZombieClimbTicks = 36;
inline constexpr std::uint16_t kZombieWindUpTicks = 36;
inline constexpr std::uint16_t kZombieRecoverTicks = 30;
inline constexpr std::uint16_t kZombieDyingTicks = 45;
inline constexpr std::uint8_t kZombieFlashTicks = 6;
// A swing starts when a player is inside kZombieReach and lands only if they
// are still inside kZombieStrikeReach when the wind-up ends.
inline constexpr float kZombieReach = 1.3f;
inline constexpr float kZombieStrikeReach = 1.7f;
inline constexpr float kZombieStrikeHeight = 1.5f;
inline constexpr float kZombieStrikeDamage = 40.0f;
inline constexpr std::uint16_t kBossChargeWindUpTicks = 60;
inline constexpr std::uint16_t kBossSlamWindUpTicks = 48;
inline constexpr std::uint16_t kBossChargeTicks = 45;
inline constexpr std::uint16_t kBossOpenTicks = 90;
inline constexpr float kBossChargeSpeed = 12.0f;
inline constexpr float kBossChargeRadius = 1.0f;
inline constexpr float kBossSlamRadius = 3.6f;
// The flow field is rebuilt four times a second.
inline constexpr std::uint32_t kZombieFlowTicks = 15;
// A zombie that cannot get anywhere for this long is sent back to the queue.
inline constexpr std::uint16_t kZombieLostTicks = 10 * 60;
// Health returns three seconds after the last hurt, 30 a second.
inline constexpr std::uint32_t kZombieRegenDelayTicks = 3 * 60;
inline constexpr float kZombieRegenPerTick = 30.0f / 60.0f;

// --- Rounds -------------------------------------------------------------------
// Round zero is the lobby. `players` counts the whole team, standing or not,
// and is clamped to 1..kMaxZombiePlayers.

// How many zombies the round sends in all.
std::uint16_t zombie_round_total(std::uint16_t round, std::size_t players);
// Pick a kind by zero-based spawn order. Freeze the team size at the
// beginning of a round, including when a lost zombie has to be requeued.
ZombieKind zombie_round_kind(std::uint16_t round, std::size_t players, std::size_t ordinal);
// Both the server and the predicting client use these capsule dimensions.
float zombie_height(ZombieKind kind);
float zombie_radius(ZombieKind kind);
std::uint16_t zombie_windup_ticks(ZombieKind kind);
std::uint16_t zombie_recovery_ticks(ZombieKind kind);

// Walkers set the base health for every other kind.
float zombie_health(std::uint16_t round);
// Each zombie's own pace in m/s, between the round's slowest and fastest.
float zombie_speed(std::uint16_t round, std::uint16_t serial);
// The slowest and fastest pace of a round.
float zombie_min_speed(std::uint16_t round);
float zombie_max_speed(std::uint16_t round);
// How many may be up at once.
std::size_t zombie_live_cap(std::size_t players);
// Ticks from one spawn to the next.
std::uint32_t zombie_spawn_gap(std::uint16_t round);
// One tick of health regeneration.
float zombie_regen(float health, float max, std::uint32_t quiet_ticks);
// XP for a finished run: kills, revives, and every round survived.
std::uint32_t zombies_xp(std::uint32_t kills, std::uint32_t revives, std::uint16_t round,
                         bool escaped = false);

// --- Movement -----------------------------------------------------------------

// Distances over the nav grid from the nearest goal cell, 10 per straight
// step and 14 per diagonal, by a bucketed Dijkstra: linear in the walkable
// cells, so one build serves the whole horde. The steps between cells are
// worked out once per grid and kept.
class FlowField {
public:
    static constexpr std::uint32_t kUnreached = 0xffffffffu;

    // With `needed` cells, the search stops once each one it can reach has
    // its final distance, which is all next() reads from them.
    void build(const NavGrid& grid, std::span<const NavCell> goals,
               std::span<const NavCell> needed = {});
    // Caches the grid's steps now, so that the first build() need not. On a
    // large map in a Debug build that takes tens of milliseconds.
    void prepare(const NavGrid& grid);
    // Forgets the distances. The cached steps stay.
    void clear() { distance_.clear(); }
    // Forgets the steps too. Call it when the grid's walkable cells change.
    void unlink() {
        clear();
        first_.clear();
        from_.clear();
        linked_ = nullptr;
    }
    bool empty() const { return distance_.empty(); }
    std::uint32_t distance(const NavGrid& grid, NavCell cell) const;
    // The neighbouring cell one step closer to a goal. Nothing at a goal, off
    // the grid, or where no goal can be reached.
    std::optional<NavCell> next(const NavGrid& grid, NavCell from) const;

private:
    void link(const NavGrid& grid);

    const NavGrid* linked_ = nullptr;
    // Per cell, the cells that can step into it: first_[i] to first_[i + 1]
    // in from_, each stored as index << 1 | diagonal.
    std::vector<std::uint32_t> first_;
    std::vector<std::uint32_t> from_;
    std::vector<std::uint32_t> distance_;
    std::vector<std::uint8_t> needed_;
    std::array<std::vector<std::uint32_t>, 15> buckets_;
};

struct Zombie {
    std::uint16_t serial = 0;  // the RNG seed and the wire id
    ZombieKind kind = ZombieKind::Walker;
    ZombieState state = ZombieState::Rising;
    std::uint16_t state_ticks = kZombieRiseTicks;  // left in a timed state
    glm::vec3 position{0.0f};                      // feet, over `cell`
    NavCell cell{};
    // Outside zombies reserve a legal landing cell. They join the flow
    // field only when the climb through their assigned window finishes.
    std::optional<std::uint8_t> window;
    glm::vec3 landing{0.0f};
    float yaw = 0.0f;
    float health = 100.0f;
    float health_max = 100.0f;
    glm::vec3 aim{0.0f};  // Target feet when the warning began.
    BossAction boss_action = BossAction::None;
    float speed = 1.5f;
    std::uint8_t target = kNoPlayer;  // the player being noticed or swung at
    std::uint8_t notice_ticks = 0;
    std::uint8_t flash = 0;
    std::uint16_t stuck_ticks = 0;
    bool counted = true;  // part of the round's total
    PositionHistory history;
};

// A standing player the horde can chase and strike.
struct ZombiePrey {
    std::uint8_t id = kNoPlayer;
    glm::vec3 feet{0.0f};
    bool quiet = false;
};

struct ZombieStrike {
    std::size_t zombie = 0;  // pool index
    std::uint8_t player = kNoPlayer;
    float damage = kZombieStrikeDamage;
};

struct HordeTick {
    std::vector<ZombieStrike> strikes;
    std::vector<std::size_t> bursts;  // bloater pool indices
    std::vector<std::size_t> spits;   // spitter pool indices, lob at aim
    std::vector<std::size_t> lost;    // pool indices to send back to the queue
};

// A fresh zombie rising at the walkable cell nearest `position`. Nothing if
// there is no walkable cell within two metres.
std::optional<Zombie> make_zombie(const NavGrid& grid, std::uint16_t serial, std::uint16_t round,
                                  glm::vec3 position, ZombieKind kind = ZombieKind::Walker,
                                  std::size_t players = 1);

// Applied after the normal hit-zone multiplier.
float zombie_damage_scale(const Zombie& zombie, glm::vec3 source);
ZombieBossView zombie_boss_view(const Zombie& zombie);

// Moves feet by `step` across the grid, sliding along a blocked axis. The
// zombie never enters a cell it cannot step to from the one it is in.
void slide_on_grid(const NavGrid& grid, Zombie& zombie, glm::vec2 step);

// One tick for the whole pool, in pool order: timers, swings, movement.
// Removes zombies whose dying animation has finished.
HordeTick step_horde(std::span<std::optional<Zombie>> horde, const NavGrid& grid,
                     const FlowField& flow, std::span<const ZombiePrey> prey, float dt,
                     std::span<const ZombieWindow> windows = {},
                     std::span<std::uint8_t> boards = {});

// Where the body stands: a rising zombie climbs out of the floor, so its
// feet start a full height down. Hits, blasts, the lag-compensation history
// and the snapshot all use this, so what is drawn is what can be shot.
glm::vec3 zombie_body(const Zombie& zombie);

// The wire form, and back.
ZombieView zombie_view(const Zombie& zombie);
glm::vec3 zombie_feet(const ZombieView& view);
float zombie_yaw(const ZombieView& view);

}  // namespace game
