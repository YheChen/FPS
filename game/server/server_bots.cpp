#include "game/server/server_game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "game/shared/footsteps.h"
#include "game/shared/hitscan.h"
#include "game/shared/player_movement.h"
#include "game/shared/rng.h"
#include "game/shared/zombie_bot.h"
#include "game/shared/zombie_economy.h"

namespace game {

std::uint16_t ServerGame::bot_noise(std::uint8_t source, float radius, bool suppressed) {
    const auto& speaker = *players_[source];
    // Compare ear heights for the short-range shot, as with human listeners.
    // Footsteps keep the existing ground-to-ground distance.
    const auto point = [suppressed](const Player& player) {
        return player.state.position +
               glm::vec3{0, suppressed ? eye_height_for(player.state) : 0.0f, 0};
    };
    std::uint16_t heard = 0;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        auto& listener = players_[id];
        if (!listener || !listener->is_bot || !listener->alive || &*listener == &speaker ||
            (!free_for_all(mode()) && speaker.team == listener->team) ||
            glm::distance(point(speaker), point(*listener)) > radius)
            continue;
        listener->memory.noise = speaker.state.position;
        listener->memory.heard_at = tick_;
        heard |= static_cast<std::uint16_t>(1u << id);
    }
    return heard;
}

void ServerGame::bot_step(std::uint8_t source, glm::vec3 from) {
    auto& player = *players_[source];
    const auto& state = player.state;
    const auto delta = state.position - from;
    const auto distance = glm::length(glm::vec2{delta.x, delta.z});
    if (!state.on_ground || distance > kFootsteps.teleport_meters) {
        player.stride = 0;
        return;
    }
    player.stride += distance;
    if (player.stride >= kFootsteps.stride_meters) {
        player.stride -= kFootsteps.stride_meters;
        const float speed = glm::length(glm::vec2{state.velocity.x, state.velocity.z});
        bot_noise(source, footstep_hearing_range(speed, state.crouching,
                                                 player.perk == Perk::LightStep, move_));
    }
}

std::vector<glm::vec3> ServerGame::teammate_paths(std::uint8_t id) const {
    std::vector<glm::vec3> points;
    if (free_for_all(mode()) || (mode() == MatchMode::Infected && players_[id]->team == Team::A))
        return points;
    // Spread out at the next fork. Ignore the distant, often shared end
    // of the route so the final approach to a flag stays cheap.
    const auto& self = *players_[id];
    for (const auto& mate : players_) {
        if (!mate || !mate->is_bot || !mate->alive || &*mate == &self || mate->team != self.team)
            continue;
        if (mate->bot_state.pad_flight)
            continue;
        const auto& path = mate->bot_state.route;
        auto from = mate->state.position;
        int remaining = 12;
        for (std::size_t i = path.next; i < path.points.size() && remaining > 0; ++i) {
            // A shortcut does not occupy a walking lane between its ends.
            if (i > path.next && nav_.is_link(from, path.points[i])) {
                from = path.points[i];
                continue;
            }
            const auto delta = path.points[i] - from;
            const float length = glm::length(delta);
            for (float d = 1.0f; d <= length && remaining > 0; d += 1.0f, --remaining)
                points.push_back(from + delta * (d / length));
            from = path.points[i];
        }
    }
    return points;
}

// Zombie teammates use the same input path as everyone else. Keeping their
// senses here lets them inspect the nav grid, smoke and line of sight while
// the combat and shopping choices remain testable without a server.
InputCommand ServerGame::zombie_bot_command(std::uint8_t id) {
    auto& bot = *players_[id];
    InputCommand cmd;
    cmd.weapon_slot = bot.loadout.slot;
    cmd.yaw = bot.view_yaw;
    cmd.pitch = bot.view_pitch;
    if (bot.arsenal.empty() || !bot.alive || bot.blind_ticks || phase_ != MatchPhase::Playing)
        return cmd;
    const auto feet = bot.state.position;
    const auto eye_height = eye_height_for(bot.state, move_);
    const auto eye = feet + glm::vec3{0, eye_height, 0};
    const auto& config = bot_config_;
    auto& state = bot.bot_state;

    // Choose the closest standing human. Give an uninterrupted rescue
    // priority, then a downed human, then another downed bot.
    glm::vec3 anchor = feet;
    float nearest = std::numeric_limits<float>::max();
    const Player* rescue = nullptr;
    float rescue_score = std::numeric_limits<float>::max();
    for (const auto& teammate : players_) {
        if (!teammate || teammate->team != Team::A)
            continue;
        const auto gap = glm::distance(feet, teammate->state.position);
        if (!teammate->is_bot && teammate->alive && gap < nearest) {
            anchor = teammate->state.position;
            nearest = gap;
        }
        const auto helper = teammate->down.reviver;
        if (!teammate->down.bleed_ticks || (helper != kNoPlayer && helper != id))
            continue;
        const float score = helper == id ? -1.0f : gap + (teammate->is_bot ? 10.0f : 0.0f);
        if (score < rescue_score) {
            rescue = &*teammate;
            rescue_score = score;
        }
    }

    // During the final approach defend the landing zone. Keep firing on
    // the way in and help downed teammates there, without running back
    // across the map for repairs or a rescue just before takeoff.
    const bool boarding = economy_.exfil_ticks && economy_.exfil_ticks <= 30 * 60;
    const auto& pad = markers_.exfil;
    const bool landing = pad && survival_.wave >= kZombieExfilRound &&
                         (boarding || (nearest < std::numeric_limits<float>::max() &&
                                       zombie_inside(anchor, pad->center, pad->size)));
    if (landing) {
        anchor = zombie_landing_goal(*pad, markers_, nav_, economy_.opened);
        if (boarding && rescue && !zombie_inside(rescue->state.position, pad->center, pad->size))
            rescue = nullptr;
    }
    const bool holding = landing && zombie_inside(feet, pad->center, pad->size) &&
                         glm::distance(feet, anchor) <= 0.85f;

    // Use ordinary pathfinding for the approach. Keep the view on the
    // current threat when regrouping while firing.
    const auto approach = [&](glm::vec3 goal, bool fighting = false) {
        state.pad_flight = state.pad_flight && !bot.state.on_ground;
        nav_.set_lift_tick(tick_);
        const auto step = navigate(state, nav_, feet, goal, config, kTickSeconds,
                                   hash_combine(tick_, id), {}, move_)
                              .value_or(goal);
        const auto heading = glm::vec2{step.x - feet.x, step.z - feet.z};
        if (glm::length(heading) >= 0.05f) {
            if (!fighting) {
                cmd.yaw = yaw_towards(feet, step);
                cmd.pitch = 0;
                set_button(cmd, Button::Sprint, glm::distance(feet, goal) > 4.0f);
            }
            press_toward(cmd, glm::normalize(heading), cmd.yaw);
        }
        BotSenses senses;
        senses.position = feet;
        senses.eye_height = eye_height;
        senses.waypoint = step;
        senses.has_waypoint = true;
        senses.navigation = &nav_;
        senses.used_last_tick = has_button(bot.last_command, Button::Use);
        follow_moving_route(cmd, state, senses);
    };

    std::optional<glm::vec3> hazard;
    for (const auto& drop : acid_) {
        if (drop.view.landed && std::abs(drop.view.position.y - feet.y) < 0.6f &&
            glm::distance(feet, drop.view.position) < kAcidRadius + 0.5f) {
            hazard = drop.view.position;
            break;
        }
    }

    for (std::size_t i = 0; i < markers_.traps.size(); ++i) {
        const auto& trap = markers_.traps[i];
        if (economy_.traps[i].active_ticks && zombie_inside(feet, trap.center, trap.size)) {
            hazard = trap.center;
            break;
        }
    }

    const Zombie* target = nullptr;
    glm::vec3 aim{};
    float best = std::numeric_limits<float>::max();
    for (const auto& enemy : zombies_) {
        if (!enemy || enemy->state == ZombieState::Dying)
            continue;
        if (rescue && zombie_blocks_revive(*enemy, feet, rescue->state.position))
            rescue = nullptr;
        if (enemy->state == ZombieState::Rising)
            continue;
        const auto position = zombie_body(*enemy);
        const auto distance = glm::distance(feet, position);
        if (distance > config.sight_range)
            continue;
        const auto score = zombie_threat(*enemy, distance, glm::distance(position, anchor));
        if (score > best || (target && score == best && enemy->serial >= target->serial))
            continue;
        const auto head = position + glm::vec3{0, zombie_height(enemy->kind) * 0.91f, 0};
        const auto ray = head - eye;
        const float length = glm::length(ray);
        if (length < 0.01f || world_.raycast(eye, ray / length, length) ||
            smoke_blocks(smoke_, eye, head, tick_))
            continue;
        aim = ray;
        best = score;
        target = &*enemy;
    }

    state.target_seen_seconds = target ? state.target_seen_seconds + kTickSeconds : 0.0f;
    if (rescue && !hazard) {
        const auto goal = rescue->state.position;
        if (glm::distance(feet, goal) <= kReviveRadius - 0.25f) {
            cmd.yaw = yaw_towards(feet, goal);
            cmd.pitch = -0.6f;
            set_button(cmd, Button::Use, true);
        } else {
            approach(goal);
        }
        return cmd;
    }

    cmd.weapon_slot = zombie_bot_weapon(bot.loadout, target != nullptr);
    if (config.weapon_slot && owns_weapon(bot.loadout.owned, *config.weapon_slot))
        cmd.weapon_slot = *config.weapon_slot;
    const auto& weapon = bot.arsenal.at(cmd.weapon_slot);
    const auto& held = bot.loadout.weapons[cmd.weapon_slot];
    if (target) {
        // Keep strafing through the reload. The ordinary weapon simulation
        // still handles cadence, ADS, spread, recoil and the trigger edge.
        const bool aligned = aim_zombie_bot(cmd, config, bot.loadout, aim, tick_, id);
        const bool ready = state.target_seen_seconds >= 0.25f * config.reaction_seconds;
        set_button(cmd, Button::Aim, !weapon.melee);
        set_button(cmd, Button::Fire,
                   ready && aligned && (weapon.automatic || !held.trigger_was_held));
        set_button(cmd, Button::Reload, !weapon.melee && held.ammo == 0);
        if (landing) {
            if ((!boarding || economy_.exfil_ticks > 2 * 60) &&
                (hazard || glm::distance(feet, target->position) < 4.0f))
                evade_zombie(cmd, nav_, feet, hazard.value_or(target->position), anchor, tick_, id);
            else if (!holding)
                approach(anchor, true);
        } else if (!hazard && nearest > 7.0f && nearest < std::numeric_limits<float>::max() &&
                   glm::distance(target->position, feet) > 4.0f) {
            approach(anchor, true);
        } else {
            evade_zombie(cmd, nav_, feet, hazard.value_or(target->position), anchor, tick_, id);
        }
        return cmd;
    }
    if (landing) {
        if (hazard && (!boarding || economy_.exfil_ticks > 2 * 60))
            evade_zombie(cmd, nav_, feet, *hazard, anchor, tick_, id);
        else if (!holding)
            approach(anchor);
        set_button(cmd, Button::Reload, !weapon.melee && held.ammo <= weapon.magazine_size / 2);
        return cmd;
    }
    if (hazard) {
        evade_zombie(cmd, nav_, feet, *hazard, anchor, tick_, id);
        return cmd;
    }

    // Between contacts, only take a short reachable detour on the human's
    // side of any closed gate. The normal Use resolver still checks reach,
    // line of sight, prices and the server wallet after movement.
    std::optional<ZombieTarget> job;
    glm::vec3 destination{};
    const auto here = nearest_walkable(nav_, feet);
    const auto consider = [&](ZombieUse kind, std::size_t index, glm::vec3 point, glm::vec3 inward,
                              float height) {
        const auto spot = point + inward * 1.6f - glm::vec3{0, height, 0};
        if (glm::distance(spot, anchor) > 9.0f)
            return;
        const auto distance = glm::distance(spot, feet);
        if (job && distance >= glm::distance(destination, feet))
            return;
        if (here) {
            const auto there = nav_.cell_of(spot);
            if (!there || !nav_.walkable(*there) || nav_.region(*there) != nav_.region(*here))
                return;
        }
        job = ZombieTarget{kind, index, point, eye_height};
        destination = spot;
    };
    for (std::size_t i = 0; i < markers_.wallguns.size(); ++i) {
        const auto& gun = markers_.wallguns[i];
        if (zombie_bot_wants_gun(gun, bot.loadout, bot.arsenal, rules_.weapons,
                                 economy_.points[id]))
            consider(ZombieUse::WallGun, i, gun.position, gun.inward, 1.3f);
    }
    if (!job) {
        for (std::size_t i = 0; i < std::min(markers_.windows.size(), economy_.boards.size());
             ++i) {
            // A repair takes less time than tearing a board. Never trap
            // the last attacker outside by continuously rebuilding under it.
            if (economy_.boards[i] == kWindowBoards ||
                std::any_of(zombies_.begin(), zombies_.end(), [i](const auto& enemy) {
                    return enemy && enemy->window == i && enemy->state == ZombieState::Tear;
                }))
                continue;
            const auto& window = markers_.windows[i];
            consider(ZombieUse::Window, i, window.position + glm::vec3{0, 1.3f, 0}, window.inward,
                     1.3f);
        }
    }
    if (job) {
        const auto ray = job->point - eye;
        const auto actual = zombie_target(markers_, economy_, feet, ray, eye_height);
        if (actual.kind == job->kind && actual.index == job->index &&
            zombie_sight(world_, feet, actual)) {
            cmd.yaw = yaw_towards(eye, job->point);
            cmd.pitch = std::clamp(std::atan2(ray.y, std::hypot(ray.x, ray.z)),
                                   -glm::radians(89.0f), glm::radians(89.0f));
            set_button(
                cmd, Button::Use,
                job->kind == ZombieUse::Window || !has_button(bot.last_command, Button::Use));
            return cmd;
        }
        approach(destination);
    } else if (nearest > 3.5f && nearest < std::numeric_limits<float>::max()) {
        approach(anchor);
    }
    set_button(cmd, Button::Reload, !weapon.melee && held.ammo <= weapon.magazine_size / 2);
    return cmd;
}

// Gathers what a bot can perceive: the nearest living enemy, whether it has
// line of sight, and how much room is ahead. Kept here rather than in
// decide() so the decision layer stays pure and testable.
BotSenses ServerGame::sense_for_bot(std::uint8_t bot_id, const BotConfig& config) {
    Player& bot = *players_[bot_id];
    BotSenses senses;
    const auto previous_sight = bot.visible_since;
    bot.visible_since = {};
    senses.position = bot.state.position;
    senses.weapon_count = bot.arsenal.size();
    senses.held_slot = bot.loadout.slot;
    senses.owned = bot.wallet.owned;
    senses.equipped = forced_bot_weapon(mode(), bot.loadout);
    senses.release_trigger = !bot.arsenal.at(senses.held_slot).automatic &&
                             bot.loadout.weapons[senses.held_slot].trigger_was_held;
    senses.blind_ticks = bot.blind_ticks;
    if (!bot.alive || senses.blind_ticks > 0)
        return senses;
    senses.navigation = &nav_;
    nav_.set_lift_tick(tick_);
    senses.used_last_tick = has_button(bot.last_command, Button::Use);
    senses.yaw = bot.view_yaw;
    senses.on_ground = bot.state.on_ground;
    senses.sliding = bot.state.tech.slide_ticks > 0;
    senses.ready_to_slide =
        bot.state.sprinting && bot.state.tech.slide_cooldown == 0 &&
        glm::length(glm::vec2{bot.state.velocity.x, bot.state.velocity.z}) >= move_.max_speed;
    // Without this a bot pulls a pin it does not have: decide() would commit
    // to a throw, hold the button, and wait forever for a grenade the server
    // already refused to give it.
    senses.has_grenade = bot.grenades > 0 && !bot.cooking;

    if (rules_.headshots_only)
        senses.eye_height = eye_height_for(bot.state, move_);
    const glm::vec3 eye = bot.state.position + glm::vec3{0.0f, senses.eye_height, 0.0f};

    const auto forward = view_direction(bot.view_yaw, 0.0f);
    const auto probe = bot.state.position + glm::vec3{0.0f, 0.6f, 0.0f};
    if (const auto hit = world_.raycast(probe, forward, 8.0f))
        senses.forward_clearance = hit->distance;
    const auto blocked = [&](glm::vec3 from, glm::vec3 to) {
        const auto delta = to - from;
        const float distance = glm::length(delta);
        return distance > 0.01f && world_.raycast(from, delta / distance, distance).has_value();
    };

    std::array<BotTarget, kMaxPlayers> candidates{};
    std::optional<glm::vec3> friendly;
    const bool infected = mode() == MatchMode::Infected && bot.team == Team::B;
    const bool survivor = mode() == MatchMode::Infected && bot.team == Team::A;
    auto leader = bot_id;
    float nearest = std::numeric_limits<float>::max();
    int threats = 0;
    const bool search = mode() == MatchMode::Search && phase_ == MatchPhase::Playing;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (id == bot_id || !players_[id] || !players_[id]->alive)
            continue;
        const auto& other = *players_[id];
        const auto position = other.state.position;
        const float distance = glm::distance(position, senses.position);
        if (!free_for_all(mode()) && other.team == bot.team) {
            // Rally on the same living human, or let the first surviving
            // bot lead. Following the nearest friend would split into pairs.
            if (survivor && players_[leader]->is_bot && (!other.is_bot || id < leader))
                leader = id;
            if (distance < nearest) {
                nearest = distance;
                friendly = position;
            }
            continue;
        }
        if (infected && bot.streak.uav_ticks > 0) {
            // The last-survivor pulse supplies a destination through
            // cover. Only the visibility test below can permit a swing.
            bot.memory.last_seen = position;
            bot.memory.seen_at = tick_;
            bot.memory.noise.reset();
        }
        if (distance > config.sight_range ||
            (distance > 2.0f && glm::dot(position - senses.position, forward) < -0.2f * distance))
            continue;
        const float height =
            rules_.headshots_only ? bot_head_height(other.state.crouching, move_) : 1.1f;
        const auto aim_point = position + glm::vec3{0, height, 0};
        if (smoke_blocks(smoke_, eye, aim_point, tick_) || blocked(eye, aim_point))
            continue;
        // Remember a sighting of the bomb, never its unseen movement.
        if (search && round_.phase == RoundPhase::Live && round_.carrier == id) {
            spotted_at_ = tick_;
            spotted_bomb_ = position;
            bomb_spotted_ = true;
        }
        bot.visible_since[id] = previous_sight[id] ? previous_sight[id] : tick_;
        candidates[id] = {position, other_team(bot.team), true};
        ++threats;
    }
    auto& memory = bot.memory;
    if (const auto target = nearest_enemy(senses.position, bot.team, candidates)) {
        senses.has_target = true;
        senses.target_visible = true;
        senses.target_id = static_cast<std::uint8_t>(*target);
        senses.target_position = candidates[*target].position;
        if (rules_.headshots_only)
            senses.target_head_height = bot_head_height(players_[*target]->state.crouching, move_);
        memory.last_seen = senses.target_position;
        memory.seen_at = tick_;
        memory.noise.reset();
    } else if (memory.noise && tick_ - memory.heard_at <= 150) {
        senses.heard = memory.noise;
    } else if (memory.last_seen && tick_ - memory.seen_at <= 120) {
        senses.has_target = true;
        senses.target_id = bot.bot_state.last_seen_id;
        senses.target_position = *memory.last_seen;
    }
    if (party_mode(mode())) {
        // Stay with the group while firing. Only stop a little short
        // when the leader is on our side of the wall.
        if (survivor && leader != bot_id) {
            senses.objective = players_[leader]->state.position;
            if (!blocked(eye, *senses.objective + glm::vec3{0, 1.1f, 0}))
                senses.objective_radius = 3.0f;
        } else if (infected && !senses.target_visible && !senses.heard && memory.last_seen &&
                   tick_ - memory.seen_at < 10 * 60) {
            // Search the last contact until we reach it, then roam.
            if (glm::distance(senses.position, *memory.last_seen) > 1.0f) {
                senses.objective = memory.last_seen;
            } else {
                memory.last_seen.reset();
                senses.has_target = false;
            }
        }
        // No detours to pick up ammo or hide in cover during a knife chase.
        return senses;
    }
    if (search && round_.phase == RoundPhase::Live && round_.carrier == kNoPlayer &&
        bot.team != round_.attackers && glm::distance(eye, round_.bomb) <= config.sight_range &&
        !smoke_blocks(smoke_, eye, round_.bomb, tick_) &&
        !blocked(eye, round_.bomb + glm::vec3{0, 0.15f, 0})) {
        spotted_at_ = tick_;
        spotted_bomb_ = round_.bomb;
        bomb_spotted_ = true;
    }

    int earlier_bots = 0;
    int team_bots = 0;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (players_[id] && players_[id]->is_bot && players_[id]->team == bot.team) {
            ++team_bots;
            if (id < bot_id)
                ++earlier_bots;
        }
    }
    senses.objective = objective_goal(objectives_.state, objectives_.layout.bases, senses.position,
                                      bot.team, bot_id, earlier_bots == 1);
    const auto& enemy_flag =
        objectives_.state.flags[static_cast<std::size_t>(other_team(bot.team))];
    if (phase_ == MatchPhase::Warmup) {
        senses.objective.reset();
    } else if (mode() == MatchMode::Search) {
        const auto& sites = markers_.sites;
        const bool attacking = bot.team == round_.attackers;
        if (round_.phase == RoundPhase::Buy) {
            senses.equipped = bot.loadout.slot;
            if ((bot.wallet.owned & 0x6fu) == 0) {
                for (const auto item : {BuyItem::Rifle, BuyItem::Smg, BuyItem::Pistol,
                                        BuyItem::Shotgun, BuyItem::Sniper, BuyItem::Lmg}) {
                    if (allowed_purchase(item, rules_) && bot.wallet.money >= price(item)) {
                        senses.purchase = item;
                        break;
                    }
                }
            } else if (bot.health.armor < 100 && bot.wallet.money >= price(BuyItem::Armor)) {
                senses.purchase = BuyItem::Armor;
            } else if (rules_.grenades && !rules_.headshots_only && bot.grenades == 0 &&
                       bot.wallet.money >= price(BuyItem::Grenade)) {
                senses.purchase = BuyItem::Grenade;
            } else if (allowed_purchase(BuyItem::Sniper, rules_) &&
                       !owns_weapon(senses.owned, kSniperSlot) &&
                       bot.wallet.money >= price(BuyItem::Sniper)) {
                senses.purchase = BuyItem::Sniper;
            } else if (allowed_purchase(BuyItem::Shotgun, rules_) &&
                       !owns_weapon(senses.owned, kShotgunSlot) &&
                       bot.wallet.money >= price(BuyItem::Shotgun)) {
                senses.purchase = BuyItem::Shotgun;
            }
        } else if (round_.phase == RoundPhase::Planted) {
            senses.objective = round_.bomb;
            senses.interact = !attacking && (round_.progress == 0 || round_.actor == bot_id) &&
                              glm::distance(senses.position, round_.bomb) < 1.7f;
        } else if (attacking) {
            senses.objective =
                round_.carrier == kNoPlayer ? round_.bomb : sites[round_.number % 2u];
            senses.interact = round_.carrier == bot_id &&
                              glm::distance(senses.position, *senses.objective) < 2.5f;
        } else {
            std::size_t site = static_cast<std::size_t>(earlier_bots) % 2u;
            // A sighting in mid can lead to either site. Keep one guard per
            // site when the team has reserves. Send the reserves to support
            // an approach within two plant radii. All bots rotate on a plant.
            const bool reserve = team_bots <= 2 || earlier_bots >= 2;
            if (reserve && bomb_spotted_ && tick_ - spotted_at_ < 300) {
                const float a = glm::distance(sites[0], spotted_bomb_);
                const float b = glm::distance(sites[1], spotted_bomb_);
                if (std::min(a, b) < 6.0f)
                    site = a <= b ? 0u : 1u;
            }
            senses.objective = sites[site];
        }
    } else if (mode() == MatchMode::Survival) {
        // Raid the known home base. Only hearing or seeing an opponent
        // gives away a survivor's actual location.
        if (bot.invader && markers_.flags_present.all() &&
            glm::distance(senses.position, objectives_.layout.bases[0]) > 5.0f)
            senses.objective = objectives_.layout.bases[0];
    } else if (mode() == MatchMode::Ctf) {
        auto bots = contestants();
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            if (players_[id] && !players_[id]->is_bot)
                bots[id].alive = false;
        const auto side = static_cast<std::size_t>(bot.team);
        const auto& ours = objectives_.state.flags[side];
        const auto roles = flag_duties(objectives_.state, bots, bot.team);
        switch (roles[bot_id]) {
            case FlagDuty::Carry:
                // With no recovery runner available, break a double steal ourselves.
                if (ours.status == FlagStatus::Home ||
                    std::find(roles.begin(), roles.end(), FlagDuty::Recover) != roles.end())
                    senses.objective = objectives_.layout.bases[side];
                break;
            case FlagDuty::Guard:
                senses.objective = objectives_.layout.bases[side];
                break;
            case FlagDuty::Escort:
                // Stay with the carrier even when a supply detour is available.
                senses.objective = enemy_flag.position;
                memory.cover.reset();
                return senses;
            case FlagDuty::Recover:
                senses.objective = ours.position;
                break;
            case FlagDuty::Attack:
                senses.objective = enemy_flag.position;
                break;
        }
    } else if (mode() != MatchMode::GunGame &&
               (mode() == MatchMode::Domination || !senses.objective)) {
        if (const auto supply = pickup_goal(senses.position, bot.health, bot.loadout, bot.arsenal,
                                            markers_.pickups, pickup_ticks_)) {
            senses.objective = supply;
        }
    }
    const bool reloading = bot.loadout.weapons[bot.loadout.slot].reloading();
    // Finish interacting and carry the flag home before making a detour.
    if (senses.interact || (search && round_.phase != RoundPhase::Live) ||
        (mode() == MatchMode::Ctf && enemy_flag.carrier == bot_id)) {
        memory.cover.reset();
        return senses;
    }
    // The latest human location remains a team goal even after the marker
    // fades. Finishing an interaction, returning a flag and urgent cover
    // take priority. Sightings never become moving tracking targets.
    const auto& rally = rally_[static_cast<std::size_t>(bot.team)];
    if (rally && tick_ - rally->tick < 15 * 60)
        senses.objective = rally->position;
    if (!senses.target_visible && bot.health.current < 35.0f) {
        // Search and Survival disable map pickups. Regroup on an ally instead.
        const auto goal =
            (search || coop_mode(mode()))
                ? friendly
                : retreat_goal(senses.position, markers_.pickups, pickup_ticks_, friendly);
        if (goal) {
            memory.cover.reset();
            senses.objective = *goal;
            return senses;
        }
    }
    // Hold cover through the reload, then step back to the previous
    // firing position. A short cooldown prevents endless in-out cycling.
    if (!memory.cover && tick_ >= memory.next_cover_check &&
        needs_cover(bot.health.current, reloading, threats)) {
        memory.next_cover_check = tick_ + 15;
        const auto threat_eye = senses.target_position + glm::vec3{0, 1.6f, 0};
        if (const auto safe = find_cover(nav_, senses.position, threat_eye, blocked)) {
            memory.cover = *safe;
            memory.peek = senses.position;
            memory.hid_at = tick_;
            memory.peek_at = tick_ + 60;
            memory.next_cover_check = tick_ + 180;
        }
    }
    if (memory.cover) {
        const auto elapsed = tick_ - memory.hid_at;
        if (reloading)
            memory.peek_at = std::max(memory.peek_at, tick_ + 1);
        if (elapsed > 240 || tick_ >= memory.peek_at + 30) {
            memory.cover.reset();
            bot.bot_state.route = {};
        } else if (tick_ < memory.peek_at) {
            senses.objective = memory.cover;
        } else {
            memory.cover = memory.peek;
            senses.objective = memory.peek;
        }
    }
    return senses;
}

}  // namespace game
