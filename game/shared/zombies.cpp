#include "game/shared/zombies.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "game/shared/profile.h"
#include "game/shared/rng.h"

namespace game {
namespace {

constexpr float kTau = 2.0f * std::numbers::pi_v<float>;

std::size_t team_size(std::size_t players) {
    return std::clamp<std::size_t>(players, 1, kMaxZombiePlayers);
}

// Health and speed are relative to this round's walker. Use the same
// dimensions to place the head and limb bands on the server and the client.
struct ZombieType {
    float health, speed;
    float radius, height;
    float reach, damage;
    std::uint16_t warning, recovery;
};

constexpr std::array kTypes{
    ZombieType{1.0f, 1.0f, kZombieRadius, kZombieHeight, kZombieReach, kZombieStrikeDamage,
               kZombieWindUpTicks, kZombieRecoverTicks},
    ZombieType{0.55f, 1.8f, 0.33f, 1.55f, 1.25f, 25.0f, 24, 28},  // runner
    ZombieType{1.5f, 0.7f, 0.52f, 1.95f, 1.55f, 60.0f, 48, 48},   // brute
    ZombieType{0.9f, 0.95f, 0.51f, 1.75f, 2.0f, 0.0f, 42, 30},    // bloater, blast
    ZombieType{0.8f, 0.95f, 0.37f, 1.65f, 12.0f, 0.0f, 45, 135},  // spitter, acid
    ZombieType{6.0f, 0.9f, 0.68f, 2.35f, 9.0f, 65.0f, kBossChargeWindUpTicks, kBossOpenTicks},
};
static_assert(kTypes.size() == static_cast<std::size_t>(kLastZombieKind) + 1);

const ZombieType& type_of(ZombieKind kind) {
    return kTypes[static_cast<std::size_t>(kind)];
}

// Matches view_direction(): x = sin(yaw), z = -cos(yaw).
float face(glm::vec2 direction) {
    return std::atan2(direction.x, -direction.y);
}

glm::vec2 flat(glm::vec3 v) {
    return {v.x, v.z};
}

glm::vec2 unit_or_zero(glm::vec2 v) {
    const float length = glm::length(v);
    return length > 1e-4f ? v / length : glm::vec2{0.0f};
}

bool within(glm::vec3 zombie, glm::vec3 player, float reach) {
    const auto gap = flat(player - zombie);
    return glm::dot(gap, gap) <= reach * reach &&
           std::abs(player.y - zombie.y) <= kZombieStrikeHeight;
}

constexpr std::array<glm::ivec2, 8> kSteps{
    {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};

}  // namespace

std::uint16_t zombie_round_total(std::uint16_t round, std::size_t players) {
    if (round == 0)
        return 0;
    const double r = std::min<double>(round, kMaxZombieRound);
    // Gentle at first, then quadratic: 6 on round one, 20 by five, 49 by ten.
    const double base = 4.0 + 2.0 * r + r * r / 4.0;
    const double scale = 1.0 + 0.5 * static_cast<double>(team_size(players) - 1);
    const double total = std::floor(base * scale);
    return static_cast<std::uint16_t>(std::min<double>(total, kMaxZombieRoundSize));
}

ZombieKind zombie_round_kind(std::uint16_t round, std::size_t players, std::size_t ordinal) {
    if (round < 2)
        return ZombieKind::Walker;
    if (round % 5 == 0) {
        if (ordinal == 0)
            return ZombieKind::Boss;
        --ordinal;
    }
    // Deal eight slots at a time. An odd stride permutes all eight slots,
    // so even a solo round includes every kind unlocked so far. Hash each
    // group independently so consecutive packs arrive in different orders.
    const auto seed = hash_combine(round, static_cast<std::uint32_t>(team_size(players)));
    const auto group = hash_combine(seed, static_cast<std::uint32_t>(ordinal / 8));
    const auto slot = ((group | 1u) * static_cast<std::uint32_t>(ordinal % 8) + (group >> 8u)) & 7u;
    constexpr std::array specials{ZombieKind::Runner, ZombieKind::Brute, ZombieKind::Bloater,
                                  ZombieKind::Spitter};
    return slot < specials.size() && slot + 2 <= round ? specials[slot] : ZombieKind::Walker;
}

float zombie_radius(ZombieKind kind) {
    return type_of(kind).radius;
}

float zombie_height(ZombieKind kind) {
    return type_of(kind).height;
}

std::uint16_t zombie_windup_ticks(ZombieKind kind) {
    return type_of(kind).warning;
}

std::uint16_t zombie_recovery_ticks(ZombieKind kind) {
    return type_of(kind).recovery;
}

float zombie_health(std::uint16_t round) {
    const float r = static_cast<float>(std::max<std::uint16_t>(round, 1));
    if (r <= 10.0f)
        return 100.0f + 30.0f * (r - 1.0f);
    // 7% a round after ten, capped where floats still count bullets exactly.
    return std::min(370.0f * std::pow(1.07f, r - 10.0f), 1.0e6f);
}

float zombie_min_speed(std::uint16_t round) {
    const float r = static_cast<float>(std::max<std::uint16_t>(round, 1));
    return std::min(1.2f + 0.12f * (r - 1.0f), 3.2f);
}

float zombie_max_speed(std::uint16_t round) {
    const float r = static_cast<float>(std::max<std::uint16_t>(round, 1));
    return std::min(1.6f + 0.3f * (r - 1.0f), 5.4f);
}

float zombie_speed(std::uint16_t round, std::uint16_t serial) {
    const float low = zombie_min_speed(round);
    const float high = zombie_max_speed(round);
    return low + (high - low) * hash_float01(hash_combine(serial, 0x5eedu));
}

std::size_t zombie_live_cap(std::size_t players) {
    return std::min<std::size_t>(20 + 6 * (team_size(players) - 1), kMaxZombies);
}

std::uint32_t zombie_spawn_gap(std::uint16_t round) {
    const int r = std::max<int>(round, 1);
    return static_cast<std::uint32_t>(std::max(15, 120 - 8 * (r - 1)));
}

float zombie_regen(float health, float max, std::uint32_t quiet_ticks) {
    if (quiet_ticks < kZombieRegenDelayTicks || health >= max || health <= 0.0f)
        return health;
    return std::min(max, health + kZombieRegenPerTick);
}

std::uint32_t zombies_xp(std::uint32_t kills, std::uint32_t revives, std::uint16_t round,
                         bool escaped) {
    const std::uint64_t survived = round > 0 ? round - 1u : 0u;
    const std::uint64_t xp =
        10ull * kills + 150ull * revives + 100ull * survived + (escaped ? kWinXp : 0u);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(xp, 1'000'000));
}

void FlowField::link(const NavGrid& grid) {
    const auto slots = grid.slot_count();
    first_.assign(slots + 1, 0);
    from_.clear();
    for (std::size_t index = 0; index < slots; ++index) {
        first_[index] = static_cast<std::uint32_t>(from_.size());
        const auto cell = grid.cell_at_index(index);
        if (!grid.walkable(cell))
            continue;
        for (const auto& step : kSteps) {
            const auto from = grid.neighbour(cell, step);
            // Distances run toward the goal, so the step that counts is from
            // the neighbour into this cell.
            if (!from || !grid.can_step(*from, cell))
                continue;
            const auto diagonal = step.x != 0 && step.y != 0 ? 1u : 0u;
            from_.push_back(static_cast<std::uint32_t>(grid.index_of(*from)) << 1u | diagonal);
        }
    }
    first_[slots] = static_cast<std::uint32_t>(from_.size());
    linked_ = &grid;
}

void FlowField::prepare(const NavGrid& grid) {
    if (linked_ != &grid || first_.size() != grid.slot_count() + 1)
        link(grid);
}

void FlowField::build(const NavGrid& grid, std::span<const NavCell> goals,
                      std::span<const NavCell> needed) {
    const auto slots = grid.slot_count();
    prepare(grid);
    distance_.assign(slots, kUnreached);
    needed_.assign(slots, 0);
    for (auto& bucket : buckets_)
        bucket.clear();
    std::size_t waiting = 0;
    for (const auto& cell : needed) {
        if (grid.walkable(cell) && !needed_[grid.index_of(cell)]) {
            needed_[grid.index_of(cell)] = 1;
            ++waiting;
        }
    }
    const bool bounded = waiting != 0;
    std::size_t pending = 0;
    for (const auto& goal : goals) {
        if (!grid.walkable(goal))
            continue;
        const auto index = grid.index_of(goal);
        if (distance_[index] == 0)
            continue;
        distance_[index] = 0;
        buckets_[0].push_back(static_cast<std::uint32_t>(index));
        ++pending;
    }
    // Dial's algorithm: every edge costs 10 or 14, so fifteen rotating
    // buckets hold every distance still to settle, and a push never lands in
    // the bucket being drained.
    for (std::uint32_t current = 0; pending != 0; ++current) {
        auto& bucket = buckets_[current % buckets_.size()];
        bool done = false;
        for (std::size_t k = 0; k < bucket.size(); ++k) {
            const auto index = bucket[k];
            --pending;
            if (distance_[index] != current)
                continue;  // settled earlier at a shorter distance
            if (needed_[index]) {
                needed_[index] = 0;
                done = bounded && --waiting == 0;
            }
            for (auto edge = first_[index]; edge < first_[index + 1]; ++edge) {
                const auto from = from_[edge] >> 1u;
                const std::uint32_t cost = current + ((from_[edge] & 1u) != 0 ? 14u : 10u);
                auto& known = distance_[from];
                if (cost < known) {
                    known = cost;
                    buckets_[cost % buckets_.size()].push_back(from);
                    ++pending;
                }
            }
        }
        bucket.clear();
        // Every cell left in a bucket is farther than all the needed ones,
        // and next() only ever steps to a nearer cell.
        if (done)
            break;
    }
}

std::uint32_t FlowField::distance(const NavGrid& grid, NavCell cell) const {
    if (distance_.size() != grid.slot_count() || !grid.in_bounds(cell))
        return kUnreached;
    return distance_[grid.index_of(cell)];
}

std::optional<NavCell> FlowField::next(const NavGrid& grid, NavCell from) const {
    auto best = distance(grid, from);
    if (best == kUnreached || best == 0)
        return std::nullopt;
    std::optional<NavCell> choice;
    for (const auto& step : kSteps) {
        const auto cell = grid.neighbour(from, step);
        if (!cell || grid.link_from(*cell))
            continue;
        const auto d = distance_[grid.index_of(*cell)];
        if (d < best) {
            best = d;
            choice = cell;
        }
    }
    return choice;
}

std::optional<Zombie> make_zombie(const NavGrid& grid, std::uint16_t serial, std::uint16_t round,
                                  glm::vec3 position, ZombieKind kind, std::size_t players) {
    Zombie zombie;
    zombie.serial = serial;
    zombie.kind = kind;
    const auto& type = type_of(kind);
    const float extra =
        kind == ZombieKind::Boss ? 3.0f * static_cast<float>(team_size(players) - 1) : 0.0f;
    zombie.health_max = std::min(8'000'000.0f, zombie_health(round) * (type.health + extra));
    zombie.health = zombie.health_max;
    zombie.speed = zombie_speed(round, serial) * type.speed;
    zombie.yaw = kTau * hash_float01(hash_combine(serial, 0xfaceu));
    zombie.position = position;
    if (!grid.empty()) {
        const auto cell = nearest_walkable(grid, position);
        if (!cell)
            return std::nullopt;
        zombie.cell = *cell;
        // A marker beside a wall can sit in the band the agent radius erodes.
        if (grid.cell_of(position) != cell)
            zombie.position = grid.center_of(*cell);
        zombie.position.y = grid.floor_height(*cell);
    }
    return zombie;
}

float zombie_damage_scale(const Zombie& zombie, glm::vec3 source) {
    if (zombie.kind == ZombieKind::Boss)
        return zombie.boss_action == BossAction::Open ? 2.0f : 0.25f;
    if (zombie.kind != ZombieKind::Brute)
        return 1.0f;
    const glm::vec2 facing{std::sin(zombie.yaw), -std::cos(zombie.yaw)};
    const float dot = glm::dot(facing, flat(source - zombie.position));
    if (dot > 0.0f)
        return 0.25f;
    return dot < 0.0f ? 1.5f : 1.0f;
}

ZombieBossView zombie_boss_view(const Zombie& zombie) {
    if (zombie.kind != ZombieKind::Boss || zombie.state == ZombieState::Dying ||
        zombie.health <= 0.0f)
        return {};
    ZombieBossView view;
    view.serial = zombie.serial;
    const auto permille = std::round(1000.0f * zombie.health / zombie.health_max);
    view.health = static_cast<std::uint16_t>(std::clamp(permille, 1.0f, 1000.0f));
    view.action = zombie.boss_action;
    if (view.action != BossAction::None)
        view.ticks = static_cast<std::uint8_t>(zombie.state_ticks);
    return view;
}

namespace {

bool try_step(const NavGrid& grid, Zombie& zombie, glm::vec2 step) {
    const glm::vec3 to = zombie.position + glm::vec3{step.x, 0.0f, step.y};
    const auto column = grid.cell_of(to);
    if (!column)
        return false;
    NavCell destination = zombie.cell;
    if (column->x != zombie.cell.x || column->y != zombie.cell.y) {
        const glm::ivec2 offset{column->x - zombie.cell.x, column->y - zombie.cell.y};
        if (std::abs(offset.x) > 1 || std::abs(offset.y) > 1)
            return false;
        const auto next = grid.neighbour(zombie.cell, offset);
        // A jump pad or teleporter would strand a zombie that cannot use it.
        if (!next || grid.link_from(*next))
            return false;
        destination = *next;
    }
    zombie.position = {to.x, grid.floor_height(destination), to.z};
    zombie.cell = destination;
    return true;
}

}  // namespace

void slide_on_grid(const NavGrid& grid, Zombie& zombie, glm::vec2 step) {
    if (grid.empty()) {
        zombie.position += glm::vec3{step.x, 0.0f, step.y};
        return;
    }
    if (try_step(grid, zombie, step))
        return;
    // Slide along whichever axis is still open, the longer one first.
    const glm::vec2 x{step.x, 0.0f};
    const glm::vec2 z{0.0f, step.y};
    if (std::abs(step.x) >= std::abs(step.y)) {
        if (!try_step(grid, zombie, x))
            try_step(grid, zombie, z);
    } else if (!try_step(grid, zombie, z)) {
        try_step(grid, zombie, x);
    }
}

namespace {

bool melee_attack(ZombieKind kind) {
    return kind == ZombieKind::Walker || kind == ZombieKind::Runner || kind == ZombieKind::Brute;
}

bool clear_attack(const NavGrid& grid, const Zombie& zombie, glm::vec3 target) {
    if (grid.empty())
        return true;
    const auto goal = nearest_walkable(grid, target);
    return goal && straight_walk_clear(grid, zombie.cell, *goal);
}

void recover(Zombie& zombie) {
    zombie.state = ZombieState::Recover;
    zombie.state_ticks = zombie_recovery_ticks(zombie.kind);
    if (zombie.kind == ZombieKind::Boss)
        zombie.boss_action = BossAction::Open;
}

void charge(const NavGrid& grid, Zombie& zombie, std::size_t index,
            std::span<const ZombiePrey> prey, float dt, HordeTick& result) {
    // A sidestep during the warning must work. Keep the original heading
    // and stop at the first solid cell or player instead of sliding.
    const glm::vec2 direction{std::sin(zombie.yaw), -std::cos(zombie.yaw)};
    const auto step = direction * kBossChargeSpeed * dt;
    if (grid.empty())
        zombie.position += glm::vec3{step.x, 0.0f, step.y};
    else if (!try_step(grid, zombie, step)) {
        recover(zombie);
        return;
    }
    for (const auto& player : prey) {
        if (within(zombie.position, player.feet, kBossChargeRadius) &&
            clear_attack(grid, zombie, player.feet)) {
            result.strikes.push_back({index, player.id, type_of(zombie.kind).damage});
            recover(zombie);
            return;
        }
    }
    if (--zombie.state_ticks == 0)
        recover(zombie);
}

void wind_up(const NavGrid& grid, Zombie& zombie, std::size_t index,
             std::span<const ZombiePrey> prey, HordeTick& result) {
    const auto kind = zombie.kind;
    const auto target = std::find_if(prey.begin(), prey.end(), [&](const ZombiePrey& player) {
        return player.id == zombie.target;
    });
    if (melee_attack(kind) && target != prey.end()) {
        const auto direction = flat(target->feet - zombie.position);
        if (direction != glm::vec2{0.0f})
            zombie.yaw = face(direction);
    }
    if (--zombie.state_ticks != 0)
        return;
    if (zombie.boss_action == BossAction::Charge) {
        zombie.state = ZombieState::Charging;
        zombie.state_ticks = kBossChargeTicks;
        return;
    }
    if (zombie.boss_action == BossAction::Slam) {
        for (const auto& player : prey)
            if (within(zombie.position, player.feet, kBossSlamRadius) &&
                clear_attack(grid, zombie, player.feet))
                result.strikes.push_back({index, player.id, 55.0f});
    } else if (kind == ZombieKind::Bloater) {
        result.bursts.push_back(index);
    } else if (kind == ZombieKind::Spitter) {
        result.spits.push_back(index);
    } else if (target != prey.end() && within(zombie.position, target->feet, kZombieStrikeReach)) {
        result.strikes.push_back({index, zombie.target, type_of(kind).damage});
    }
    recover(zombie);
}

// Exterior marker lanes have no walkable route through the player clip.
// Walk down the lane, strip boards at the sill, then vault onto the grid.
// Only one zombie can work on or pass through a given window at a time.
void enter_window(Zombie& z, const ZombieWindow& window, std::uint8_t& boards,
                  std::span<const std::optional<Zombie>> horde, float dt) {
    const auto sill = window.position - 0.55f * window.inward;
    if (z.state == ZombieState::Climb) {
        const float t =
            1.0f - static_cast<float>(--z.state_ticks) / static_cast<float>(kZombieClimbTicks);
        z.position = glm::mix(sill, z.landing, t);
        z.position.y += 4.0f * t * (1.0f - t);
        if (z.state_ticks == 0) {
            z.position = z.landing;
            z.state = ZombieState::Chasing;
            z.window.reset();
        }
        return;
    }

    if (z.state == ZombieState::Tear) {
        if (--z.state_ticks != 0)
            return;
        if (boards)
            --boards;
    } else {
        const auto gap = sill - z.position;
        const auto distance = glm::length(gap);
        z.yaw = face(flat(gap));
        const float travel = z.speed * dt;
        for (const auto& other : horde) {
            if (!other || other->window != z.window || other->serial == z.serial ||
                other->state == ZombieState::Dying)
                continue;
            const float ahead = glm::distance(sill, other->position);
            if ((ahead < distance || (ahead == distance && other->serial < z.serial)) &&
                glm::distance(z.position, other->position) < 2.0f * kZombieRadius + travel)
                return;
            if (distance <= travel &&
                (other->state == ZombieState::Climb || other->state == ZombieState::Tear))
                return;
        }
        if (distance > travel) {
            z.position += gap * (travel / distance);
            return;
        }
        z.position = sill;
        z.yaw = face(flat(window.inward));
    }

    z.state = boards ? ZombieState::Tear : ZombieState::Climb;
    z.state_ticks = boards ? kZombieTearTicks : kZombieClimbTicks;
}

}  // namespace

HordeTick step_horde(std::span<std::optional<Zombie>> horde, const NavGrid& grid,
                     const FlowField& flow, std::span<const ZombiePrey> prey, float dt,
                     std::span<const ZombieWindow> windows, std::span<std::uint8_t> boards) {
    HordeTick result;
    // Separation reads where everyone stood at the start of the tick, so the
    // pool order never decides who gives way.
    std::vector<glm::vec2> start(horde.size());
    std::vector<std::uint8_t> solid(horde.size(), 0);
    for (std::size_t i = 0; i < horde.size(); ++i) {
        if (horde[i] && !horde[i]->window && horde[i]->state != ZombieState::Dying) {
            start[i] = flat(horde[i]->position);
            solid[i] = 1;
        }
    }

    for (std::size_t i = 0; i < horde.size(); ++i) {
        if (!horde[i])
            continue;
        auto& z = *horde[i];
        if (z.flash)
            --z.flash;
        if (z.state == ZombieState::Rising) {
            if (--z.state_ticks == 0)
                z.state = ZombieState::Chasing;
            continue;
        }
        if (z.state == ZombieState::Dying) {
            if (--z.state_ticks == 0)
                horde[i].reset();
            continue;
        }
        if (z.window) {
            const auto index = *z.window;
            if (index < windows.size() && index < boards.size())
                enter_window(z, windows[index], boards[index], horde, dt);
            else
                result.lost.push_back(i);
            continue;
        }
        if (z.state == ZombieState::WindUp) {
            wind_up(grid, z, i, prey, result);
            continue;
        }
        if (z.state == ZombieState::Charging) {
            charge(grid, z, i, prey, dt, result);
            continue;
        }
        if (z.state == ZombieState::Recover) {
            if (--z.state_ticks == 0) {
                z.state = ZombieState::Chasing;
                z.boss_action = BossAction::None;
            }
            continue;
        }

        // Chasing. The nearest standing player within a storey or so.
        const ZombiePrey* nearest = nullptr;
        float nearest_gap = std::numeric_limits<float>::max();
        for (const auto& p : prey) {
            const auto gap = flat(p.feet - z.position);
            const float d2 = glm::dot(gap, gap);
            if (std::abs(p.feet.y - z.position.y) < 2.5f && d2 < nearest_gap) {
                nearest_gap = d2;
                nearest = &p;
            }
        }
        // A wall between them is not reach: the path must be short too.
        const auto here = flow.distance(grid, z.cell);
        const bool close_by_path = grid.empty() || here <= 30;
        const auto& type = type_of(z.kind);
        const bool in_reach =
            nearest && within(z.position, nearest->feet, type.reach) &&
            (melee_attack(z.kind) ? close_by_path : clear_attack(grid, z, nearest->feet));
        // Hush delays committing to an attack by half a second. Keep
        // chasing while listening, so even a lone quiet player is hunted.
        if (!in_reach || !nearest->quiet || z.target != nearest->id)
            z.notice_ticks = 0;
        if (in_reach && nearest->quiet && z.notice_ticks < 30) {
            z.target = nearest->id;
            ++z.notice_ticks;
        } else if (in_reach) {
            z.notice_ticks = 0;
            z.state = ZombieState::WindUp;
            z.state_ticks = type.warning;
            z.aim = nearest->feet;
            if (z.kind == ZombieKind::Boss) {
                if (within(z.position, nearest->feet, kBossSlamRadius)) {
                    z.boss_action = BossAction::Slam;
                    z.state_ticks = kBossSlamWindUpTicks;
                } else {
                    z.boss_action = BossAction::Charge;
                }
            }
            z.target = nearest->id;
            z.stuck_ticks = 0;
            if (nearest_gap > 1e-8f)
                z.yaw = face(flat(nearest->feet - z.position));
            continue;
        }

        glm::vec2 heading{0.0f};
        if (nearest && close_by_path && nearest_gap < 2.5f * 2.5f &&
            std::abs(nearest->feet.y - z.position.y) < 1.0f) {
            heading = unit_or_zero(flat(nearest->feet - z.position));
        } else if (const auto next = flow.next(grid, z.cell)) {
            heading = unit_or_zero(flat(grid.center_of(*next) - z.position));
        } else if (grid.empty() && nearest) {
            heading = unit_or_zero(flat(nearest->feet - z.position));
        }

        glm::vec2 push{0.0f};
        const float player_spacing = type.radius + kZombieRadius;
        for (std::size_t j = 0; j < horde.size(); ++j) {
            if (j == i || !solid[j] ||
                std::abs(z.position.y - horde[j]->position.y) >= kZombieStrikeHeight)
                continue;
            const float spacing = type.radius + zombie_radius(horde[j]->kind);
            auto gap = start[i] - start[j];
            const float d = glm::length(gap);
            if (d >= spacing)
                continue;
            if (d < 1e-4f) {
                // Two at one point split along a direction both agree on.
                const auto other = horde[j]->serial;
                const float angle = kTau * hash_float01(hash_combine(std::min(z.serial, other),
                                                                     std::max(z.serial, other)));
                gap = glm::vec2{std::cos(angle), std::sin(angle)} * (i < j ? 1.0f : -1.0f);
            } else {
                gap /= d;
            }
            push += gap * ((spacing - d) / spacing);
        }
        // Players are not in the pool, but nobody walks through them either.
        for (const auto& p : prey) {
            const auto gap = flat(z.position - p.feet);
            const float d = glm::length(gap);
            if (d < player_spacing && d > 1e-4f &&
                std::abs(z.position.y - p.feet.y) < kZombieStrikeHeight)
                push += gap / d * ((player_spacing - d) / player_spacing);
        }

        glm::vec2 move = heading + 1.5f * push;
        const float length = glm::length(move);
        if (length > 1.0f)
            move /= length;
        const auto before = z.position;
        if (length > 1e-4f)
            slide_on_grid(grid, z, move * z.speed * dt);
        if (heading != glm::vec2{0.0f})
            z.yaw = face(heading);

        // Stuck: no route to anyone, or no progress at all.
        const auto moved = flat(z.position - before);
        if (here == FlowField::kUnreached || glm::dot(moved, moved) < 1e-8f) {
            if (++z.stuck_ticks >= kZombieLostTicks)
                result.lost.push_back(i);
        } else {
            z.stuck_ticks = 0;
        }
    }
    return result;
}

glm::vec3 zombie_body(const Zombie& zombie) {
    if (zombie.state != ZombieState::Rising)
        return zombie.position;
    const float left = static_cast<float>(std::min(zombie.state_ticks, kZombieRiseTicks)) /
                       static_cast<float>(kZombieRiseTicks);
    return zombie.position - glm::vec3{0.0f, left * zombie_height(zombie.kind), 0.0f};
}

ZombieView zombie_view(const Zombie& zombie) {
    ZombieView view;
    view.serial = zombie.serial;
    view.kind = zombie.kind;
    view.state = zombie.state;
    view.flash = zombie.flash > 0;
    const glm::vec3 body = zombie_body(zombie);
    for (int axis = 0; axis < 3; ++axis) {
        const float units = std::round(body[axis] * kZombieUnitsPerMetre);
        view.position[static_cast<std::size_t>(axis)] = static_cast<std::int16_t>(
            std::clamp(units, static_cast<float>(std::numeric_limits<std::int16_t>::min()),
                       static_cast<float>(std::numeric_limits<std::int16_t>::max())));
    }
    const float turn = std::remainder(zombie.yaw, kTau) / kTau;  // [-0.5, 0.5]
    view.yaw = static_cast<std::uint8_t>(static_cast<int>(std::lround(turn * 256.0f)) & 0xff);
    return view;
}

glm::vec3 zombie_feet(const ZombieView& view) {
    return glm::vec3{static_cast<float>(view.position[0]), static_cast<float>(view.position[1]),
                     static_cast<float>(view.position[2])} /
           kZombieUnitsPerMetre;
}

float zombie_yaw(const ZombieView& view) {
    return static_cast<float>(view.yaw) * kTau / 256.0f;
}

}  // namespace game
