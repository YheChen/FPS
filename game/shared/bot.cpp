#include "game/shared/bot.h"
#include "game/shared/player_movement.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>

#include "game/shared/grenade.h"
#include "game/shared/hitscan.h"
#include "game/shared/rng.h"
#include "game/shared/weapon.h"

namespace game {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// Bots use the gameplay RNG deliberately, unlike particles: their decisions
// feed advance_player, so they are part of the simulation and must be
// reproducible for replays to work.
float unit_random(std::uint32_t seed, std::uint32_t salt) {
    return hash_float01(hash_combine(seed, salt));
}

float horizontal_distance(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

std::uint8_t available_weapon(const BotSenses& senses,
                              std::initializer_list<std::uint8_t> preferences) {
    const auto available = [&](std::uint8_t slot) {
        // Blasts cannot score a headshot, even with a direct hit.
        return (!senses.target_head_height || slot != kRocketSlot) && slot < senses.weapon_count &&
               owns_weapon(senses.owned, slot);
    };
    for (const auto slot : preferences) {
        if (available(slot))
            return slot;
    }
    return available(kKnifeSlot) ? kKnifeSlot : senses.held_slot;
}

// Rank what the bot can actually carry. Even a class with only one primary
// can draw its pistol when caught close with a sniper or far with a shotgun.
// Keep rockets in the short flight band with room for a closing enemy.
std::uint8_t preferred_weapon(const BotSenses& senses, float distance) {
    if (distance < 4.0f)
        return available_weapon(
            senses, {kShotgunSlot, kSmgSlot, kRifleSlot, kLmgSlot, kPistolSlot, kSniperSlot});
    if (distance < 7.0f)
        return available_weapon(
            senses, {kSmgSlot, kShotgunSlot, kRifleSlot, kLmgSlot, kPistolSlot, kSniperSlot});
    if (distance < 11.0f)
        return available_weapon(senses, {kRocketSlot, kRifleSlot, kSmgSlot, kShotgunSlot, kLmgSlot,
                                         kPistolSlot, kSniperSlot});
    if (distance < 20.0f)
        return available_weapon(
            senses, {kRifleSlot, kSmgSlot, kLmgSlot, kSniperSlot, kPistolSlot, kShotgunSlot});
    if (distance < 30.0f)
        return available_weapon(
            senses, {kLmgSlot, kRifleSlot, kSniperSlot, kSmgSlot, kPistolSlot, kShotgunSlot});
    return available_weapon(
        senses, {kSniperSlot, kLmgSlot, kRifleSlot, kSmgSlot, kPistolSlot, kShotgunSlot});
}

// Apply the same personality to different guns without backing away from
// a good shotgun shot or sprinting into a fight with a scoped rifle.
float combat_range_scale(std::uint8_t slot) {
    switch (slot) {
        case kShotgunSlot:
            return 0.3f;
        case kSmgSlot:
            return 0.7f;
        case kSniperSlot:
            return 1.5f;
        default:
            return 1.0f;
    }
}

}  // namespace

// Presses the movement buttons that carry the bot toward `direction` (a
// unit vector in the ground plane) while it keeps looking along `yaw`. The
// route is in world space and the buttons are in the view's frame, so the
// direction is split into forward and sideways parts and each is pressed
// past a threshold: cos(67.5 degrees), which quantizes the plane into the
// eight headings the buttons can express. A bot walking a route at 20
// degrees off its gaze alternates between two of them tick to tick, which
// is what a player does.
void press_toward(InputCommand& command, const glm::vec2& direction, float yaw) {
    const glm::vec2 forward{std::sin(yaw), -std::cos(yaw)};  // (x, z), as wish_direction()
    const glm::vec2 right{std::cos(yaw), std::sin(yaw)};
    const float ahead = glm::dot(direction, forward);
    const float sideways = glm::dot(direction, right);
    constexpr float kSector = 0.3827f;
    set_button(command, Button::Forward, ahead > kSector);
    set_button(command, Button::Back, ahead < -kSector);
    set_button(command, Button::Right, sideways > kSector);
    set_button(command, Button::Left, sideways < -kSector);
}

std::optional<std::size_t> nearest_enemy(const glm::vec3& from, Team team,
                                         std::span<const BotTarget> candidates) {
    std::optional<std::size_t> best;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const BotTarget& candidate = candidates[i];
        // Dead players and teammates are both invisible to targeting. A
        // teammate is not "a target worth less" -- it is not a target, and a
        // bot that ranks one at all will pick it whenever it is closer.
        if (!candidate.alive || candidate.team == team) {
            continue;
        }
        const float distance = glm::length(candidate.position - from);
        if (distance < nearest) {
            nearest = distance;
            best = i;
        }
    }
    return best;
}

std::optional<glm::vec3> objective_goal(const ObjectiveState& objectives,
                                        const std::array<glm::vec3, 2>& bases, glm::vec3 position,
                                        Team team, std::uint8_t id, bool defend) {
    if (objectives.mode == MatchMode::Ctf) {
        const auto side = static_cast<std::size_t>(team);
        const FlagState& ours = objectives.flags[side];
        const FlagState& theirs = objectives.flags[static_cast<std::size_t>(other_team(team))];
        // Even the carrier can return a dropped flag. Chasing the thief
        // also breaks a 1v1 stalemate when both flags are away.
        if (ours.status != FlagStatus::Home) {
            return ours.position;
        }
        if (theirs.carrier == id || defend) {
            return bases[side];
        }
        // Escort a teammate carrying the flag, or go pick it up ourselves.
        return theirs.position;
    }
    if (objectives.mode == MatchMode::Hardpoint)
        return objectives.hill.position;
    std::optional<glm::vec3> best;
    if (objectives.mode == MatchMode::KillConfirmed) {
        // Take nearby confirms and denials, leaving distant tags to
        // teammates already fighting on that side of the map.
        float nearest = 15.0f;
        for (const KillTag& tag : objectives.tags) {
            const float distance = glm::distance(position, tag.position);
            if (distance < nearest) {
                nearest = distance;
                best = tag.position;
            }
        }
    } else if (objectives.mode == MatchMode::Domination) {
        float nearest = std::numeric_limits<float>::max();
        for (const PointState& point : objectives.points) {
            if (point.owner == static_cast<std::uint8_t>(team)) {
                continue;
            }
            const float distance = glm::distance(position, point.position);
            if (distance < nearest) {
                nearest = distance;
                best = point.position;
            }
        }
    }
    return best;
}

BotConfig bot_config_for(BotSkill skill) {
    BotConfig config;  // the Normal defaults
    switch (skill) {
        case BotSkill::Easy:
            config.turn_speed = 2.2f;
            config.reaction_seconds = 0.70f;
            config.aim_error_radians = 0.140f;
            config.aim_drift_hz = 0.40f;
            config.burst_seconds = 0.18f;
            config.burst_pause_seconds = 1.40f;
            break;
        case BotSkill::Normal:
            break;
        case BotSkill::Hard:
            config.turn_speed = 5.5f;
            config.reaction_seconds = 0.16f;
            config.aim_error_radians = 0.030f;
            config.aim_drift_hz = 0.85f;
            config.burst_seconds = 0.40f;
            config.burst_pause_seconds = 0.40f;
            break;
        case BotSkill::Deadly:
            // The old behaviour exactly: instant reaction, perfect aim, and a
            // trigger that is never released.
            config.turn_speed = 8.0f;
            config.reaction_seconds = 0.0f;
            config.aim_error_radians = 0.0f;
            config.fire_cone_radians = 0.10f;
            config.burst_seconds = 1e9f;
            config.burst_pause_seconds = 0.0f;
            break;
    }
    return config;
}

BotConfig bot_personality(const BotConfig& config, std::uint8_t id) {
    // A separate salt keeps the choice independent of the class hash.
    const bool aggressive = unit_random(id, 0x243f6a88u) < 0.5f;
    const float scale = aggressive ? 0.85f : 1.15f;
    BotConfig result = config;
    result.preferred_range *= scale;
    result.engage_range *= scale;
    return result;
}

const char* bot_skill_name(BotSkill skill) {
    switch (skill) {
        case BotSkill::Easy:
            return "easy";
        case BotSkill::Normal:
            return "normal";
        case BotSkill::Hard:
            return "hard";
        case BotSkill::Deadly:
            return "deadly";
    }
    return "normal";
}

std::optional<BotSkill> bot_skill_from_name(std::string_view name) {
    if (name == "easy") {
        return BotSkill::Easy;
    }
    if (name == "normal") {
        return BotSkill::Normal;
    }
    if (name == "hard") {
        return BotSkill::Hard;
    }
    if (name == "deadly") {
        return BotSkill::Deadly;
    }
    return std::nullopt;
}

float bot_head_height(bool crouching, const MoveConfig& movement) {
    const float height = crouching ? movement.crouch_height : movement.stand_height;
    return height * (1.0f + kHitZoneShape.head_fraction) * 0.5f;
}

float yaw_towards(const glm::vec3& from, const glm::vec3& to) {
    const glm::vec3 delta = to - from;
    // Matches view_direction(): x = sin(yaw), z = -cos(yaw).
    return std::atan2(delta.x, -delta.z);
}

float shortest_angle_delta(float current, float target) {
    float delta = std::fmod(target - current + kPi, 2.0f * kPi);
    if (delta < 0.0f) {
        delta += 2.0f * kPi;
    }
    return delta - kPi;
}

InputCommand decide(BotState& state, const BotSenses& senses, const BotConfig& config, float dt,
                    std::uint32_t seed, const MoveConfig& movement) {
    if (senses.on_ground) {
        state.pad_flight = false;
    }
    if (!state.initialized) {
        state.aim_yaw = senses.yaw;
        state.wander_yaw = senses.yaw;
        // Fixed for this bot's lifetime, so bots sharing a config sway out of
        // phase with each other.
        state.aim_phase = unit_random(seed, 0xc2b2ae35u) * 2.0f * kPi;
        state.initialized = true;
    }
    state.aim_time += dt;

    InputCommand command;
    const auto requested = senses.equipped.value_or(config.weapon_slot.value_or(senses.held_slot));
    command.weapon_slot = available_weapon(senses, {requested, kRifleSlot, kSmgSlot, kShotgunSlot,
                                                    kSniperSlot, kLmgSlot, kPistolSlot});
    if (senses.blind_ticks > 0) {
        // Drop lock immediately. Once sight returns the usual reaction
        // delay applies even if the old target never moved.
        state.target_seen_seconds = 0.0f;
        state.heard_seconds = 0.0f;
        state.bursting = false;
        state.burst_timer = 0.0f;
        state.grenade_hold_seconds = -1.0f;
        command.yaw = state.aim_yaw;
        command.pitch = state.aim_pitch;
        return command;
    }
    if (senses.purchase != BuyItem::None || senses.interact) {
        command.yaw = senses.yaw;
        set_buy_item(command, senses.purchase);
        set_button(command, Button::Use, senses.interact);
        return command;
    }
    set_button(command, Button::Streak, senses.use_reward);
    if (senses.mark_strike && senses.target_visible) {
        // Mark the floor at the target, before any weapon or throw aim.
        const auto offset = senses.target_position - senses.position;
        command.yaw = yaw_towards(senses.position, senses.target_position);
        command.pitch = std::clamp(
            std::atan2(offset.y - movement.eye_height, glm::length(glm::vec2{offset.x, offset.z})),
            -1.55f, 1.55f);
        return command;
    }

    const float distance =
        senses.has_target ? glm::length(senses.target_position - senses.position) : 0.0f;
    const bool listening = senses.heard && !senses.target_visible;
    state.heard_seconds = listening ? state.heard_seconds + dt : 0.0f;
    const bool investigate = listening && state.heard_seconds >= config.reaction_seconds;
    const bool engaging = !listening && senses.has_target && distance <= config.sight_range &&
                          (!senses.objective || senses.target_visible);
    // Finish the last half-cell to the actual flag even after the route
    // runs out. Without a grid the same rule steers straight at it.
    const auto goal = senses.objective || !investigate ? senses.objective : senses.heard;
    const glm::vec3 destination =
        senses.has_waypoint ? senses.waypoint : goal.value_or(senses.position);
    const bool holding = goal && std::abs(goal->y - senses.position.y) < movement.stand_height &&
                         horizontal_distance(senses.position, *goal) <= senses.objective_radius;

    // A route with nothing to shoot at is walked facing where it goes. The
    // timer is topped up so the idle heading change below never fires over
    // it: a bot does not glance at a random wall mid-route.
    if (!engaging && !listening && !holding && (senses.has_waypoint || senses.objective)) {
        state.wander_yaw = yaw_towards(senses.position, destination);
        state.wander_timer = config.wander_seconds;
    }

    // --- reaction ----------------------------------------------------------
    // A target has to be seen for a while before the bot does anything about
    // it. Held rather than reset while a known target is merely occluded, so
    // ducking behind a pillar for a moment does not buy a fresh reaction
    // delay every time.
    if (!senses.has_target || listening) {
        state.target_seen_seconds = 0.0f;
    } else if (senses.target_visible) {
        state.target_seen_seconds += dt;
    }
    const bool reacted = state.target_seen_seconds >= config.reaction_seconds;

    if (engaging && senses.target_visible && reacted && !senses.equipped && !config.weapon_slot) {
        // Keep the current gun for one extra metre on either side of its
        // band. Strafing across a threshold must not restart the raise timer.
        if (preferred_weapon(senses, distance - 1.0f) != senses.held_slot &&
            preferred_weapon(senses, distance + 1.0f) != senses.held_slot) {
            command.weapon_slot = preferred_weapon(senses, distance);
        }
    }
    const bool launcher = command.weapon_slot == kRocketSlot;
    const bool knife = command.weapon_slot == kKnifeSlot;

    // --- aim ---------------------------------------------------------------
    // `true_*` is where the target actually is; the bot aims at that plus an
    // error, and its fire gate is judged against the true value. That split is
    // the whole mechanism: the fire cone finally means something, because the
    // aim no longer sits exactly on the target by construction.
    float true_yaw = state.wander_yaw;
    float true_pitch = 0.0f;
    if (listening) {
        // Look toward the sound even while rounding a corner or carrying
        // a flag. Turning runs through the normal speed limit below.
        true_yaw = investigate && horizontal_distance(senses.position, *senses.heard) > 0.5f
                       ? yaw_towards(senses.position, *senses.heard)
                       : state.aim_yaw;
    } else if (engaging) {
        true_yaw = yaw_towards(senses.position, senses.target_position);
        // A rocket that misses low still explodes beside the target.
        const float height = senses.target_head_height.value_or(launcher ? 0.0f : 1.1f);
        const glm::vec3 aim_point = senses.target_position + glm::vec3{0.0f, height, 0.0f};
        const glm::vec3 eye = senses.position + glm::vec3{0.0f, senses.eye_height, 0.0f};
        const float horizontal = glm::length(glm::vec2{aim_point.x - eye.x, aim_point.z - eye.z});
        true_pitch = horizontal > 0.01f ? std::atan2(aim_point.y - eye.y, horizontal) : 0.0f;
    }

    // Two incommensurate frequencies, so the sway neither looks like a sine
    // wave nor repeats on a period a player could learn. Weights sum to 1, so
    // the error stays inside +-aim_error_radians.
    float desired_yaw = true_yaw;
    float desired_pitch = true_pitch;
    if (engaging && reacted && config.aim_error_radians > 0.0f) {
        const float w = 2.0f * kPi * config.aim_drift_hz * state.aim_time;
        const float p = state.aim_phase;
        const float sway_yaw = 0.62f * std::sin(w + p) + 0.38f * std::sin(1.73f * w + 2.1f * p);
        const float sway_pitch =
            0.62f * std::sin(0.87f * w + 1.4f * p) + 0.38f * std::sin(1.31f * w + 0.6f * p);
        desired_yaw = true_yaw + config.aim_error_radians * sway_yaw;
        // Vertically a player is a much smaller target than horizontally, so
        // the same angular error here would make bots miss high or low almost
        // always. Halved to keep the sway a challenge rather than a wall.
        desired_pitch = true_pitch + 0.5f * config.aim_error_radians * sway_pitch;
    }

    // Before reacting the bot keeps whatever it was already doing rather than
    // freezing: a target appearing must not stop it mid-stride.
    if (engaging && !reacted) {
        desired_yaw = state.aim_yaw;
        desired_pitch = state.aim_pitch;
    }

    // Turn toward the aim point at a bounded rate. Snapping instantly would
    // make bots inhumanly accurate and would also skip the whole point of
    // having a fire cone.
    const float yaw_delta = shortest_angle_delta(state.aim_yaw, desired_yaw);
    const float max_turn = config.turn_speed * dt;
    state.aim_yaw += std::clamp(yaw_delta, -max_turn, max_turn);
    state.aim_pitch += std::clamp(desired_pitch - state.aim_pitch, -max_turn, max_turn);
    state.aim_pitch = std::clamp(state.aim_pitch, -1.5f, 1.5f);

    command.yaw = state.aim_yaw;
    command.pitch = state.aim_pitch;

    // --- movement ----------------------------------------------------------
    state.strafe_timer -= dt;
    if (state.strafe_timer <= 0.0f) {
        state.strafe_timer = config.strafe_seconds;
        state.strafe_sign = unit_random(seed, 0x51ed270bu) < 0.5f ? -1.0f : 1.0f;
    }

    // An objective takes precedence over circle-strafing. The gaze, trigger
    // and grenade decisions still follow the enemy throughout the approach.
    const float range_scale = combat_range_scale(command.weapon_slot);
    const float engage_range = config.engage_range * range_scale;
    const float preferred_range = config.preferred_range * range_scale;
    const bool fighting = senses.has_target && senses.target_visible && distance <= engage_range;
    const glm::vec2 to_waypoint{destination.x - senses.position.x,
                                destination.z - senses.position.z};
    const bool following = glm::dot(to_waypoint, to_waypoint) > 1e-6f;
    if (state.pad_flight) {
        // Keep aiming and firing, but leave the solved trajectory alone.
    } else if (goal) {
        if (following && !holding) {
            press_toward(command, glm::normalize(to_waypoint), command.yaw);
            set_button(command, Button::Sprint, has_button(command, Button::Forward));
        }
    } else if (listening) {
        // Keep walking straight until the sound registers, even if the
        // server already found a route to it.
        set_button(command, Button::Forward, true);
    } else if (fighting && knife) {
        // A visible torso across low cover can still require a detour.
        // Commit to the target itself inside reach, leaving enough room
        // for two charging players to brake before crossing each other.
        if (distance > 1.6f) {
            const auto aim =
                senses.has_waypoint && distance > 2.0f ? senses.waypoint : senses.target_position;
            const auto delta = aim - senses.position;
            const glm::vec2 approach{delta.x, delta.z};
            if (glm::dot(approach, approach) > 1e-6f)
                press_toward(command, glm::normalize(approach), command.yaw);
            set_button(command, Button::Sprint,
                       distance > 2.0f && has_button(command, Button::Forward));
        }
    } else if (fighting) {
        // Circle-strafe, backing off to hold a working range.
        set_button(command, state.strafe_sign > 0.0f ? Button::Right : Button::Left, true);
        if (distance < preferred_range) {
            set_button(command, Button::Back, true);
        }
        if (senses.on_ground && unit_random(seed, 0x9e3779b9u) < config.jump_chance) {
            set_button(command, Button::Jump, true);
        }
    } else if (following) {
        const glm::vec2 direction = glm::normalize(to_waypoint);
        if (senses.has_target) {
            // Looking at (or for) the enemy while the feet follow the route.
            press_toward(command, direction, state.aim_yaw);
            // Sprint only works pushing forward, and a route leg that runs
            // mostly away from the gaze is walked rather than fumbled.
            const glm::vec2 forward{std::sin(state.aim_yaw), -std::cos(state.aim_yaw)};
            set_button(command, Button::Sprint, glm::dot(direction, forward) > 0.7f);
            if (!state.route.entering_link && senses.on_ground &&
                unit_random(seed, 0x9e3779b9u) < config.jump_chance) {
                set_button(command, Button::Jump, true);
            }
        } else if (state.route.entering_link) {
            // A sharp turn on the last leg can put the entrance behind
            // the bot. Walk into it even while the gaze catches up.
            press_toward(command, direction, state.aim_yaw);
        } else {
            // Nothing to face: the gaze was already turned down the route.
            set_button(command, Button::Forward, true);
        }
    } else if (senses.has_target) {
        // No route -- off the grid, or none exists -- so the pursuit this
        // shipped with: strafe, close, hold.
        set_button(command, state.strafe_sign > 0.0f ? Button::Right : Button::Left, true);
        if (distance > engage_range) {
            set_button(command, Button::Forward, true);
            set_button(command, Button::Sprint, true);
        } else if (distance < preferred_range) {
            set_button(command, Button::Back, true);
        }
        if (senses.on_ground && unit_random(seed, 0x9e3779b9u) < config.jump_chance) {
            set_button(command, Button::Jump, true);
        }
    } else {
        // Idle with no route: pick a heading every so often and walk it.
        state.wander_timer -= dt;
        if (state.wander_timer <= 0.0f) {
            state.wander_timer = config.wander_seconds;
            state.wander_yaw = (unit_random(seed, 0x85ebca6bu) * 2.0f - 1.0f) * kPi;
        }
        set_button(command, Button::Forward, true);
    }

    // Walls win over whatever the plan was: a bot grinding into a corner for
    // the rest of the match is the most obvious way this can look broken.
    // Only when steering blind, though. A route already knows where the walls
    // are, and backing away from one it is walking beside -- which the ray
    // sees whenever the gaze crosses it -- would undo the route a tick at a
    // time. A route that really is wrong is caught by navigate()'s stuck rule.
    if (!state.pad_flight && !holding && !senses.has_waypoint && !(fighting && knife) &&
        senses.forward_clearance < config.wall_avoid_distance) {
        set_button(command, Button::Forward, false);
        set_button(command, Button::Back, true);
        state.wander_yaw = state.aim_yaw + (state.strafe_sign > 0.0f ? 1.2f : -1.2f);
        state.wander_timer = config.wander_seconds;
    }

    // Only commit to a slide on a long, straight chase. Stay upright to
    // negotiate the last corner or hold a point.
    if (!senses.objective && !listening && senses.on_ground && !fighting && senses.has_target &&
        senses.forward_clearance > 6.0f && glm::length(to_waypoint) > 6.0f &&
        has_button(command, Button::Sprint) && !has_button(command, Button::Jump) &&
        (senses.sliding || senses.ready_to_slide)) {
        set_button(command, Button::Crouch, true);
    }

    // --- shooting ----------------------------------------------------------
    // Gated on the aim having caught up with where the bot is TRYING to point
    // -- `desired_*`, which includes its error -- not on where the target
    // actually is.
    //
    // That distinction is the whole difference between an aim-error knob that
    // works and one that does nothing. Gating on the true bearing means the
    // bot only pulls the trigger during the instants its sway happens to be
    // near zero, so every shot it takes is still a good one and more error
    // just means fewer, equally deadly bursts. Gating on its own intent makes
    // it shoot confidently while pointing slightly wrong, which is what
    // missing actually is.
    //
    // Pitch counts too. It never used to, and with a vertical error now in
    // play a bot would otherwise fire over a target's head whenever its yaw
    // was good.
    const bool on_target =
        std::abs(shortest_angle_delta(state.aim_yaw, desired_yaw)) < config.fire_cone_radians &&
        std::abs(state.aim_pitch - desired_pitch) < config.fire_cone_radians;
    const bool wants_to_shoot =
        engaging && senses.target_visible && reacted && on_target && (!knife || distance <= 2.0f);

    // Trigger discipline. The cycle only advances while the bot wants to
    // shoot, so a pause is not burned through while it is hunting -- and it
    // resets between engagements, so re-acquiring a target does not start
    // mid-pause.
    if (!wants_to_shoot) {
        state.bursting = false;
        state.burst_timer = 0.0f;
    } else {
        state.burst_timer -= dt;
        if (state.burst_timer <= 0.0f) {
            state.bursting = !state.bursting;
            state.burst_timer = state.bursting ? config.burst_seconds : config.burst_pause_seconds;
        }
    }
    // Also protect a launcher pinned by --bot-weapon, and withhold fire on
    // the tick we put it away if the target has closed into the blast.
    const bool unsafe_rocket = (launcher || senses.held_slot == kRocketSlot) && distance <= 5.0f;
    if (wants_to_shoot && (knife || state.bursting) && !unsafe_rocket && !senses.release_trigger) {
        set_button(command, Button::Fire, true);
    }

    // --- grenades -----------------------------------------------------------
    //
    // Committed to ONCE and then held, rather than re-decided every tick. The
    // cook duration IS the decision: rolling it again each tick would average
    // every bot to the same fuse and erase the variety this exists for.
    if (state.grenade_hold_seconds >= 0.0f) {
        state.grenade_hold_seconds -= dt;
        if (state.grenade_hold_seconds >= 0.0f) {
            set_button(command, Button::Grenade, true);
            // A grenade is thrown along the LOOK direction, and a bot aiming
            // at a chest puts it on the floor in front of itself. While the
            // pin is out it aims along the arc instead -- which also means it
            // is visibly not shooting at you, and that is a fair trade to
            // give away.
            if (const auto pitch = grenade_launch_pitch(distance)) {
                command.pitch = *pitch;
            }
            set_button(command, Button::Fire, false);
        }
        // Falling below zero releases the button, and the release is the
        // throw: the server reads the two edges, so nothing here has to say
        // "throw" at all.
        return command;
    }

    const bool can_throw = engaging && senses.target_visible && reacted && senses.has_grenade &&
                           !senses.target_head_height && distance >= config.grenade_min_range &&
                           grenade_launch_pitch(distance).has_value();
    if (can_throw && unit_random(seed, 0x2545f491u) < config.grenade_chance_per_second * dt) {
        // Half the throws are not cooked at all -- the pin comes out and it
        // leaves immediately. The rest are held for a roll up to the cap,
        // which stays well short of the fuse: a bot that kills itself is funny
        // once and then just hands over a free kill.
        const bool cook = unit_random(seed, 0x9e3779b1u) < config.grenade_cook_chance;
        const float held =
            cook ? unit_random(seed, 0x27d4eb2fu) * config.grenade_cook_max_seconds : 0.0f;
        // At least one tick either way, or the button never goes down and the
        // server never sees a pin pulled.
        state.grenade_hold_seconds = std::max(held, dt);
        set_button(command, Button::Grenade, true);
        set_button(command, Button::Fire, false);
    }

    follow_moving_route(command, state, senses);
    return command;
}

std::optional<glm::vec3> pursuit_goal(BotState& state, const BotSenses& senses,
                                      const BotConfig& config) {
    if (!senses.has_target) {
        state.last_seen_id = kNoPlayer;
        return senses.objective ? senses.objective : senses.heard;
    }
    if (senses.target_visible) {
        state.last_seen_id = senses.target_id;
        state.last_seen_position = senses.target_position;
    } else if (senses.target_id != state.last_seen_id ||
               glm::distance(senses.position, state.last_seen_position) <=
                   config.route_waypoint_radius) {
        state.last_seen_id = kNoPlayer;
    }
    if (senses.objective) {
        return senses.objective;
    }
    if (senses.heard && !senses.target_visible)
        return senses.heard;
    // The server only supplies a visible target or a recent sighting.
    // Never query a hidden player's current position here.
    return state.last_seen_id == kNoPlayer ? senses.target_position : state.last_seen_position;
}

std::optional<glm::vec3> navigate(BotState& state, const NavGrid& grid, const glm::vec3& position,
                                  const std::optional<glm::vec3>& chase, const BotConfig& config,
                                  float dt, std::uint32_t seed,
                                  std::span<const glm::vec3> teammates,
                                  const MoveConfig& movement) {
    BotRoute& route = state.route;
    if (state.pad_flight) {
        // While aloft there may be no walkable cell under the bot.
        return std::nullopt;
    }
    if (grid.empty()) {
        route = BotRoute{};
        return std::nullopt;
    }
    route.repath_timer -= dt;
    const auto done = [&] { return route.next >= route.points.size(); };
    // Planning leaves the stuck clock alone: a chase replans every half
    // second, and a clock that restarted with each plan would never reach
    // the limit. Only progress resets it.
    const auto plan = [&](const glm::vec3& goal, bool roaming) {
        route.points = find_path(grid, position, goal, teammates);
        route.next = 0;
        route.goal = goal;
        route.roaming = roaming;
        route.repath_timer = config.route_repath_seconds;
    };

    if (chase && !route.crossing) {
        // Stacked destinations can have identical X/Z. A storey has at
        // least standing clearance, so an ordinary jump keeps the route.
        const bool stale = route.roaming || route.repath_timer <= 0.0f ||
                           std::abs(chase->y - route.goal.y) >= movement.stand_height ||
                           horizontal_distance(*chase, route.goal) > 3.0f;
        if (stale) {
            plan(*chase, /*roaming=*/false);
        }
    } else if (!route.crossing && (!route.roaming || done())) {
        // Nowhere to be. Somewhere reachable, and a real walk away; a few
        // rolls, and the last one stands if none is far enough -- a small
        // map's longest walk is still a walk.
        glm::vec3 goal = position;
        for (std::uint32_t attempt = 0; attempt < 8; ++attempt) {
            const auto candidate =
                random_walkable_point(grid, hash_combine(seed, 0x6a09e667u + attempt), position);
            if (!candidate) {
                break;
            }
            goal = *candidate;
            if (horizontal_distance(goal, position) >= config.route_roam_min_distance) {
                break;
            }
        }
        plan(goal, /*roaming=*/true);
    }

    // Waypoints reached fall away. Several can go at once: a bot pushed
    // sideways by a fight may find itself past the next two corners.
    route.entering_link = false;
    float patience = config.route_stuck_seconds;
    while (!done()) {
        const auto& point = route.points[route.next];
        const auto* link = route.next + 1 < route.points.size()
                               ? grid.link_between(point, route.points[route.next + 1])
                               : nullptr;
        if (link) {
            // Near the entrance is not through it. A teleport can fire
            // before a tick ever sees the bot inside the waypoint radius.
            if (glm::distance(position, link->exit) <= config.route_waypoint_radius &&
                (link->kind == NavLinkKind::Trigger ||
                 std::abs(position.y - link->exit.y) < 0.1f)) {
                route.crossing = false;
                route.boarding = false;
                route.next += 2;
                continue;
            }
            if (link->kind != NavLinkKind::Trigger &&
                glm::distance(position, point) <= config.route_waypoint_radius)
                route.crossing = true;
            if (route.crossing && link->kind == NavLinkKind::Lift)
                patience += kLiftCycleTicks * kTickSeconds;
            route.entering_link = true;
            break;
        }
        if (std::abs(position.y - point.y) >= movement.stand_height ||
            horizontal_distance(position, point) > config.route_waypoint_radius) {
            break;
        }
        ++route.next;
    }
    if (done()) {
        return std::nullopt;
    }

    // Stuck: somewhere to go and no progress toward it. The route is dropped
    // outright. A chase replans at once next tick, a roam picks somewhere
    // else, and either beats leaning on the same lip for the rest of the
    // match.
    if (horizontal_distance(position, route.progress_anchor) >= config.route_stuck_distance ||
        (route.crossing &&
         std::abs(position.y - route.progress_anchor.y) >= config.route_stuck_distance)) {
        route.progress_anchor = position;
        route.stuck_timer = 0.0f;
    } else {
        route.stuck_timer += dt;
        if (route.stuck_timer >= patience) {
            route = BotRoute{};
            route.progress_anchor = position;
            return std::nullopt;
        }
    }
    return route.points[route.next];
}

void follow_moving_route(InputCommand& command, BotState& state, const BotSenses& senses) {
    if (!senses.navigation || !senses.has_waypoint || senses.blind_ticks || senses.interact ||
        senses.purchase != BuyItem::None || has_button(command, Button::Use) ||
        has_button(command, Button::Grenade) || senses.mark_strike)
        return;

    const auto& grid = *senses.navigation;
    const auto tick = grid.lift_tick();
    auto& route = state.route;
    const auto& map = grid.traversal();
    const auto feet = senses.position;
    // The ordinary combat strafe and random jumps can throw us off an
    // edge. Keep the held weapon, and align the view with the crossing.
    const auto face = [&](glm::vec3 target) {
        command.buttons = 0;
        command.pitch = state.aim_pitch = 0.0f;
        command.yaw = state.aim_yaw = yaw_towards(feet, target);
    };
    if (!map.doors.empty() && !senses.used_last_tick) {
        const auto cell = grid.cell_of(senses.waypoint);
        const auto id = cell ? grid.closed_door(*cell) : 0;
        if (id != 0) {
            const auto& door = map.doors[static_cast<std::size_t>(id - 1)];
            const auto half = 0.5f * door.size;
            // Aim at the near side of a wide double leaf. The centre can
            // be beyond reach even when a bot is pressed against the door.
            const auto eye = feet + glm::vec3{0, senses.eye_height, 0};
            const auto nearest = glm::clamp(eye, door.center - half, door.center + half);
            const auto target = glm::mix(nearest, door.center, 0.05f);
            const auto hit =
                door_in_reach(map.doors, eye, view_direction(yaw_towards(eye, target), 0));
            if (hit && *hit == static_cast<std::size_t>(id - 1)) {
                face(target);
                set_button(command, Button::Use, true);
                return;
            }
        }
    }
    if (!route.crossing || route.next + 1 >= route.points.size())
        return;
    const auto* link = grid.link_between(route.points[route.next], route.points[route.next + 1]);
    if (!link)
        return;
    if (link->kind == NavLinkKind::Ladder) {
        const auto& ladder = map.ladders[link->marker];
        const auto delta = glm::abs(feet - ladder.center);
        const bool inside = delta.x <= 0.5f * ladder.size.x && delta.z <= 0.5f * ladder.size.z;
        face(inside ? feet - ladder.outward : link->entry);
        set_button(command, Button::Forward, true);
    } else if (link->kind == NavLinkKind::Lift) {
        const auto& lift = map.lifts[link->marker];
        const auto platform = lift_position(lift, tick);
        const auto half = lift.size * 0.5f;
        const auto delta = glm::abs(feet - platform);
        const bool aboard =
            delta.x <= half.x && delta.z <= half.z && std::abs(feet.y - platform.y - half.y) < 0.1f;
        if (std::abs(feet.y - link->exit.y) < 0.05f) {
            face(link->exit);
            set_button(command, Button::Forward, true);
            return;
        }
        // Only set off if there is time to board before the next trip.
        // Brake before the centre and coast to a stop while riding.
        const bool docked = std::abs(platform.y + half.y - link->entry.y) < 0.05f;
        route.boarding =
            docked && (route.boarding || lift_position(lift, tick + kLiftBoardTicks) == platform);
        face(platform);
        set_button(command, Button::Forward,
                   (aboard || route.boarding) && horizontal_distance(feet, platform) > 0.45f);
    }
}

}  // namespace game
