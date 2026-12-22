#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/server/server_game.h"
#include "game/shared/challenges.h"
#include "game/shared/hitscan.h"
#include "game/shared/penetration.h"
#include "game/shared/rng.h"
#include "game/shared/survival.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"

// Zombies (M126): the server half. The rules and the horde's movement are
// pure functions in game/shared/zombies.h; this file owns the pool, the
// rounds, spawning, damage both ways and what each client is sent.
namespace game {
namespace {
template <class Message>
std::vector<std::uint8_t> reliable_bytes(const Message& message) {
    eng::ByteWriter w;
    write(w, message);
    return {w.data().begin(), w.data().end()};
}

// Within this distance a zombie is always sent. Farther out, only inside a
// wide cone ahead of the viewer, and never past the far limit.
constexpr float kZombieNear = 30.0f;
constexpr float kZombieFar = 90.0f;
const float kZombieCone = std::cos(glm::radians(75.0f));
}  // namespace

std::size_t ServerGame::zombie_team() const {
    std::size_t team = 0;
    for (const auto& p : players_)
        if (p && p->team == Team::A && !p->observing)
            ++team;
    return team;
}

std::size_t ServerGame::live_zombies() const {
    return static_cast<std::size_t>(std::count_if(
        zombies_.begin(), zombies_.end(),
        [](const std::optional<Zombie>& z) { return z && z->state != ZombieState::Dying; }));
}

void ServerGame::clear_zombies() {
    for (auto& zombie : zombies_)
        zombie.reset();
    // The cached steps stay until collision changes.
    flow_.clear();
    acid_.clear();
    bursts_.clear();
    zombie_retries_.clear();
    zombie_ordinal_ = 0;
    zombie_round_team_ = 0;
    zombie_self_revive_spent_ = false;
    zombie_queue_ = 0;
    zombie_serial_ = 0;
    next_zombie_tick_ = 0;
}

bool ServerGame::add_zombie(glm::vec3 feet, ZombieKind kind) {
    const auto free = std::find_if(zombies_.begin(), zombies_.end(),
                                   [](const std::optional<Zombie>& z) { return !z.has_value(); });
    if (free == zombies_.end())
        return false;
    auto zombie = make_zombie(nav_, ++zombie_serial_, std::max<std::uint16_t>(survival_.wave, 1),
                              feet, kind, zombie_team());
    if (!zombie)
        return false;
    zombie->counted = false;
    zombie->history.push(tick_, zombie_body(*zombie));
    *free = std::move(*zombie);
    return true;
}

void ServerGame::start_zombie_round(eng::IServerTransport& net) {
    survival_.wave =
        survival_.wave == 0 ? zombie_start_round_ : static_cast<std::uint16_t>(survival_.wave + 1);
    balance_objective("round_started", kNoPlayer, Team::A, survival_.wave);
    // Measurement crowds and operator-selected starting rounds skip
    // normal progression. Neither can pay a round achievement.
    if (!zombie_crowd_ && zombie_start_round_ == 1) {
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            if (players_[id] && players_[id]->alive)
                challenge_event(id, net, {{Metric::ZombieRound, survival_.wave}});
    }
    // Sample once, after the break's purchases. Simultaneous arrivals
    // cannot lower each other's grant or earn credit for the previous round.
    std::uint32_t poorest = kMaxZombiePoints;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (players_[id] && !players_[id]->observing)
            poorest = std::min(poorest, economy_.points[id]);
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || !players_[id]->observing)
            continue;
        players_[id]->observing = false;
        reset_zombie_wallet(id, poorest);
        respawn_player(id, net);
        eng::log::info("Late join player {} entered Zombies round {} with {} points", id,
                       survival_.wave, poorest);
    }
    zombie_round_team_ = zombie_team();
    zombie_ordinal_ = 0;
    zombie_retries_.clear();
    survival_.remaining = std::max<std::uint16_t>(
        zombie_round_total(survival_.wave, zombie_round_team_), zombie_crowd_);
    paid_repairs_ = {};
    zombie_queue_ = survival_.remaining;
    // A breath before the first one rises.
    next_zombie_tick_ = tick_ + 60;
    eng::log::info("Zombies round {}: {} zombies, {:.0f} health, {:.1f}-{:.1f} m/s", survival_.wave,
                   survival_.remaining, zombie_health(survival_.wave),
                   zombie_min_speed(survival_.wave), zombie_max_speed(survival_.wave));
    broadcast_reliable(reliable_bytes(match_state()), net);
}

void ServerGame::zombie_round_cleared(eng::IServerTransport& net) {
    balance_objective("round_cleared", kNoPlayer, Team::A, survival_.wave);
    if (survival_.wave >= kMaxZombieRound) {
        end_match(net);
        return;
    }
    survival_.break_ticks = kZombieBreakTicks;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        // Whoever bled out comes back for the next round, a reconnecting
        // player included.
        if (held_[id].saved && !held_[id].saved->observing) {
            auto& saved = *held_[id].saved;
            saved.down = {};
            saved.cooking = false;
            saved.blind_ticks = 0;
            if (!saved.alive) {
                saved.alive = true;
                saved.health = {};
                saved.state = {};
                saved.state.position = pick_spawn(Team::A);
                set_spawn_loadout(saved, id);
            }
        }
        if (players_[id] && !players_[id]->alive && !players_[id]->observing)
            respawn_player(id, net);
    }
    eng::log::info("Zombies round {} cleared", survival_.wave);
    broadcast_reliable(reliable_bytes(match_state()), net);
}

bool ServerGame::spawn_zombie() {
    const auto free = std::find_if(zombies_.begin(), zombies_.end(),
                                   [](const std::optional<Zombie>& z) { return !z.has_value(); });
    if (free == zombies_.end())
        return false;
    const auto& spawns = markers_.zombie_spawns;
    if (spawns.empty())
        return false;
    // Serials only need to be unique among the living. After 65535 zombies
    // in one run they wrap, skipping zero and any still standing.
    std::uint16_t serial = zombie_serial_;
    do {
        serial = static_cast<std::uint16_t>(serial + 1u);
    } while (serial == 0 || std::any_of(zombies_.begin(), zombies_.end(),
                                        [serial](const std::optional<Zombie>& z) {
                                            return z && z->serial == serial;
                                        }));
    const auto kind = zombie_retries_.empty()
                          ? zombie_round_kind(survival_.wave, zombie_round_team_, zombie_ordinal_)
                          : zombie_retries_.back();
    const auto first = hash_combine(hash_combine(survival_.wave, tick_), serial) % spawns.size();
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        const auto& spawn = spawns[(first + i) % spawns.size()];
        if (spawn.window >= markers_.windows.size() || spawn.window >= economy_.boards.size() ||
            spawn.area > 16 || (spawn.area && !(economy_.opened & (1u << (spawn.area - 1u)))))
            continue;
        if (std::any_of(zombies_.begin(), zombies_.end(), [&](const auto& z) {
                return z && glm::distance(z->position, spawn.position) <
                                zombie_radius(z->kind) + zombie_radius(kind);
            }))
            continue;
        // Each exterior lane has its own screen. Don't let a player who
        // has found an angle on the lane see a new zombie appear there.
        const auto chest = spawn.position + glm::vec3{0, 1, 0};
        if (std::any_of(players_.begin(), players_.end(), [&](const auto& p) {
                if (!p || (!p->alive && !p->down.bleed_ticks))
                    return false;
                const auto eye = p->state.position + glm::vec3{0, eye_height_for(p->state), 0};
                const auto ray = chest - eye;
                const auto distance = glm::length(ray);
                return distance < 0.01f || !world_.raycast(eye, ray / distance, distance);
            }))
            continue;
        const auto& window = markers_.windows[spawn.window];
        auto zombie =
            make_zombie(nav_, serial, survival_.wave, window.position + 1.25f * window.inward, kind,
                        zombie_round_team_);
        if (!zombie || glm::dot(zombie->position - window.position, window.inward) <= 0.0f)
            continue;
        zombie->window = spawn.window;
        zombie->landing = zombie->position;
        zombie->position = spawn.position;
        zombie_serial_ = serial;
        zombie->history.push(tick_, zombie_body(*zombie));
        *free = std::move(*zombie);
        if (zombie_retries_.empty())
            ++zombie_ordinal_;
        else
            zombie_retries_.pop_back();
        --zombie_queue_;
        return true;
    }
    return false;
}

void ServerGame::damage_zombie(std::size_t index, std::uint8_t attacker, float amount, HitZone zone,
                               eng::IServerTransport& net, bool knife) {
    auto& slot = zombies_[index];
    if (!slot || slot->state == ZombieState::Dying || !(amount > 0.0f))
        return;
    auto& zombie = *slot;
    amount *= rules_.damage_scale;
    const float before = zombie.health;
    zombie.health -= amount;
    zombie.flash = kZombieFlashTicks;
    const bool died = zombie.health <= 0.0f;
    Player* shooter = attacker < kMaxPlayers && players_[attacker] ? &*players_[attacker] : nullptr;
    if (shooter && phase_ == MatchPhase::Playing) {
        shooter->damage_dealt += std::min(before, amount);
        give_points(attacker, zombie_award(died, zone == HitZone::Head, knife));
    }
    if (shooter && !shooter->is_bot) {
        const auto kind = died                    ? HitKind::Kill
                          : zone == HitZone::Head ? HitKind::Headshot
                                                  : HitKind::Body;
        net.send(shooter->peer, reliable_bytes(HitConfirmMsg{kind, kZombieTarget}),
                 eng::NetChannel::Reliable, true);
    }
    if (died)
        kill_zombie(index, attacker, net);
}

void ServerGame::kill_zombie(std::size_t index, std::uint8_t attacker, eng::IServerTransport& net) {
    auto& zombie = *zombies_[index];
    const auto origin = zombie_body(zombie) + glm::vec3{0, 0.6f * zombie_height(zombie.kind), 0};
    zombie.health = 0.0f;
    zombie.state = ZombieState::Dying;
    zombie.state_ticks = kZombieDyingTicks;
    if (zombie.counted && survival_.remaining)
        --survival_.remaining;
    if (attacker < kMaxPlayers && players_[attacker] && phase_ == MatchPhase::Playing) {
        auto* shooter = &*players_[attacker];
        ++shooter->stats.kills;
        broadcast_reliable(
            reliable_bytes(ScoreUpdateMsg{attacker, shooter->stats.kills, shooter->stats.deaths}),
            net);
    }
    if (zombie.kind == ZombieKind::Bloater)
        burst_bloater(origin, attacker, net);
}

std::vector<ZombieView> ServerGame::zombie_views(std::uint8_t viewer) const {
    struct Candidate {
        float distance = 0.0f;
        std::uint16_t serial = 0;
        std::size_t index = 0;
    };
    std::array<Candidate, kMaxZombies> candidates{};
    std::size_t count = 0;
    const Player* eye = viewer < kMaxPlayers && players_[viewer] ? &*players_[viewer] : nullptr;
    const glm::vec2 ahead =
        eye ? glm::vec2{std::sin(eye->view_yaw), -std::cos(eye->view_yaw)} : glm::vec2{0.0f};
    for (std::size_t i = 0; i < kMaxZombies; ++i) {
        if (!zombies_[i])
            continue;
        const auto& zombie = *zombies_[i];
        float distance = 0.0f;
        if (zombie.kind == ZombieKind::Boss && zombie.state != ZombieState::Dying) {
            // The team-wide bar always has a matching pose and attack heading.
            distance = -1.0f;
        } else if (eye) {
            const auto gap = zombie.position - eye->state.position;
            distance = glm::length(gap);
            const glm::vec2 flat{gap.x, gap.z};
            const float across = glm::length(flat);
            const bool ahead_of = across < 1e-3f || glm::dot(flat / across, ahead) >= kZombieCone;
            if (distance > kZombieNear && (distance > kZombieFar || !ahead_of))
                continue;
        }
        candidates[count++] = {distance, zombie.serial, i};
    }
    // Nearest first. Serials break ties, so the choice never depends on
    // which pool slot a zombie happened to land in.
    std::sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(count),
              [](const Candidate& a, const Candidate& b) {
                  return a.distance != b.distance ? a.distance < b.distance : a.serial < b.serial;
              });
    count = std::min(count, kMaxZombieViews);
    std::vector<ZombieView> views;
    views.reserve(count);
    for (std::size_t k = 0; k < count; ++k)
        views.push_back(zombie_view(*zombies_[candidates[k].index]));
    std::sort(views.begin(), views.end(),
              [](const ZombieView& a, const ZombieView& b) { return a.serial < b.serial; });
    return views;
}

bool ServerGame::zombie_team_down(eng::IServerTransport& net) {
    for (const auto& p : players_)
        if (p && p->team == Team::A && p->alive)
            return false;
    if (!survival_.wave)
        return true;

    // A solo run gets one automatic rescue. Count the team at round
    // start too, so disconnecting cannot turn a team wipe into a revive.
    // Freeze the horde while the ordinary downed progress bar fills.
    if (zombie_round_team_ == 1 && zombie_team() == 1) {
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            auto& p = players_[id];
            if (!p || p->is_bot || p->observing || !p->down.bleed_ticks)
                continue;
            if (!zombie_self_revive_spent_) {
                zombie_self_revive_spent_ = true;
                p->down.reviver = id;
            }
            if (p->down.reviver != id)
                break;
            if (p->down_tick != tick_) {
                --p->down.bleed_ticks;
                if (++p->down.revive_ticks == kReviveTicks) {
                    revive(id, net);
                    balance_objective("self_revive", id, Team::A, survival_.wave);
                }
            }
            return true;
        }
    }
    economy_.exfil_ticks = 0;
    end_match(net);
    return true;
}

void ServerGame::call_zombie_exfil(std::uint8_t id, eng::IServerTransport& net) {
    if (!markers_.exfil || survival_.wave < kZombieExfilRound || economy_.exfil_ticks ||
        economy_.exfil_complete || economy_.points[id] < kZombieBeaconPrice)
        return;
    economy_.points[id] -= kZombieBeaconPrice;
    economy_.exfil_ticks = kZombieExfilTicks;
    // A call during a break resumes the same round, with its existing
    // schedule. Do not spawn a second boss or count another round.
    survival_.break_ticks = 0;
    next_zombie_tick_ = tick_;
    balance_objective("beacon", id, Team::A, survival_.wave);
    broadcast_reliable(reliable_bytes(ChatMessageMsg{
                           kNoPlayer, "Escape called! Reach the landing zone in 90 seconds."}),
                       net);
    broadcast_reliable(reliable_bytes(match_state()), net);
    eng::log::info("Player {} called for escape in Zombies round {}", id, survival_.wave);
}

void ServerGame::land_zombie_exfil(eng::IServerTransport& net) {
    const auto& zone = *markers_.exfil;
    economy_.exfil_complete = true;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        // A downed survivor can be carried out. A corpse, watcher or
        // disconnected player's reserved slot cannot win from a stale pose.
        const auto& p = players_[id];
        if (!p || p->team != Team::A || p->observing || (!p->alive && !p->down.bleed_ticks) ||
            !zombie_inside(p->state.position, zone.center, zone.size))
            continue;
        economy_.escaped_mask |= static_cast<std::uint16_t>(1u << id);
        balance_objective("escaped", id, Team::A, survival_.wave);
    }
    eng::log::info("Zombies landing in round {}: {} escaped", survival_.wave,
                   std::popcount(economy_.escaped_mask));
    end_match(net);
}

void ServerGame::step_zombies(eng::IServerTransport& net) {
    // Count from the tick after the purchase, even during a solo rescue.
    // The landing samples this tick's player movement before the next attack.
    if (economy_.exfil_ticks && --economy_.exfil_ticks == 0) {
        land_zombie_exfil(net);
        return;
    }
    step_zombie_traps(net);
    if (zombie_team_down(net))
        return;
    if (survival_.wave == 0) {
        start_zombie_round(net);
    } else if (survival_.break_ticks && --survival_.break_ticks == 0) {
        start_zombie_round(net);
    }

    auto inputs = hold_inputs();
    const auto roster = contestants();
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || !players_[id]->down.bleed_ticks || players_[id]->down_tick == tick_)
            continue;
        auto& casualty = *players_[id];
        const auto helper = casualty.down.reviver;
        if (advance_revive(casualty.down, casualty.state.position, roster, inputs,
                           economy_.perks) == ReviveResult::Revived) {
            if (helper < kMaxPlayers && players_[helper])
                ++players_[helper]->stats.objectives;
            if (helper != id && !zombie_crowd_)
                challenge_event(helper, net, {{Metric::ZombieRevive}});
            balance_objective("revive", helper, Team::A, survival_.wave);
            revive(id, net);
        }
    }
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        auto& p = players_[id];
        if (!p)
            continue;
        // Revives consume Use first. An input can never pay for a wall
        // weapon and start a revive at the same time.
        zombie_use(id, inputs[id].use, net);
        if (p->alive)
            p->health.current =
                zombie_regen(p->health.current, p->health.max, tick_ - p->hurt_tick);
    }

    step_acid(net);
    // The horde moves every tick, between rounds too, so the last few
    // finish falling before the next round's first rise.
    std::vector<ZombiePrey> prey;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& p = players_[id];
        if (p && p->team == Team::A && p->alive)
            prey.push_back(
                {id, p->state.position, has_zombie_perk(economy_.perks[id], ZombiePerk::Hush)});
    }
    if ((tick_ % kZombieFlowTicks == 0 || flow_.empty()) && !nav_.empty()) {
        // The search ends once every zombie's cell is settled, so a horde
        // close to the players costs a small patch of the map, not all of it.
        std::vector<NavCell> needed;
        for (const auto& zombie : zombies_)
            if (zombie && zombie->state != ZombieState::Dying)
                needed.push_back(zombie->cell);
        if (!needed.empty()) {
            std::vector<NavCell> goals;
            for (const auto& p : prey)
                if (const auto cell = nearest_walkable(nav_, p.feet))
                    goals.push_back(*cell);
            flow_.build(nav_, goals, needed);
        }
    }
    const auto horde =
        step_horde(zombies_, nav_, flow_, prey, kTickSeconds, markers_.windows, economy_.boards);
    for (const auto index : horde.bursts) {
        if (zombies_[index] && zombies_[index]->state != ZombieState::Dying)
            kill_zombie(index, kNoPlayer, net);
    }
    for (const auto index : horde.spits) {
        if (zombies_[index] && zombies_[index]->state != ZombieState::Dying)
            launch_acid(*zombies_[index]);
    }
    for (const auto& strike : horde.strikes) {
        const auto& zombie = zombies_[strike.zombie];
        if (!zombie || zombie->state == ZombieState::Dying || strike.player >= kMaxPlayers ||
            !players_[strike.player] || !players_[strike.player]->alive)
            continue;
        const auto chest = glm::vec3{0, 0.9f, 0};
        if (blast_visible(world_, zombie->position + chest,
                          players_[strike.player]->state.position + chest))
            damage_player(strike.player, kNoPlayer, strike.damage, HitZone::Torso, net,
                          KillSource::Zombie);
    }
    for (const auto index : horde.lost) {
        // Stranded on a ledge or behind a closed route: try again elsewhere.
        if (zombies_[index] && zombies_[index]->state != ZombieState::Dying) {
            if (zombies_[index]->counted) {
                ++zombie_queue_;
                zombie_retries_.push_back(zombies_[index]->kind);
            }
            zombies_[index].reset();
        }
    }
    for (auto& zombie : zombies_)
        if (zombie)
            zombie->history.push(tick_, zombie_body(*zombie));

    // The last swing can also trigger a solo rescue or a team wipe.
    if (zombie_team_down(net))
        return;
    if (!survival_.break_ticks) {
        const bool surge = economy_.exfil_ticks != 0;
        // Keep one replacement queued once the normal wave runs out.
        // Remaining then counts at most the live pool and one waiting.
        if (surge && !zombie_queue_) {
            ++zombie_queue_;
            ++survival_.remaining;
        }
        auto cap = zombie_crowd_ ? zombie_crowd_ : zombie_live_cap(zombie_team());
        auto gap = zombie_crowd_ ? 1u : zombie_spawn_gap(survival_.wave);
        if (surge && !zombie_crowd_) {
            cap = std::min(kMaxZombies, cap + 8u);
            gap = gap * 2u / 3u;
        }
        if (zombie_queue_ && tick_ >= next_zombie_tick_ && live_zombies() < cap) {
            // A failed attempt (every spawn in sight) retries soon.
            next_zombie_tick_ = tick_ + (spawn_zombie() ? gap : 12u);
        }
        if (survival_.remaining == 0)
            zombie_round_cleared(net);
    }
    if (tick_ % 300 == 0)
        eng::log::info("Zombies: round {}, {} up, {} queued, {} left", survival_.wave,
                       live_zombies(), zombie_queue_, survival_.remaining);
}

}  // namespace game
