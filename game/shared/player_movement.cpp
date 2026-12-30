#include "game/shared/player_movement.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include "game/shared/house_rules.h"
#include "game/shared/lift_motion.h"
#include "game/shared/weapon.h"

namespace game {

MoveConfig move_config(const HouseRules& rules) {
    MoveConfig movement;
    movement.gravity *= rules.gravity_scale;
    movement.max_speed *= rules.speed_scale;
    movement.max_air_speed *= rules.speed_scale;
    movement.max_slide_speed *= rules.speed_scale;
    // Jump height is proportional to the square of the takeoff speed.
    // Gravity remains independent so a low-gravity match also raises the apex.
    movement.jump_speed *= std::sqrt(rules.jump_scale);
    return movement;
}

namespace {

glm::vec2 wish_direction(const InputCommand& command) {
    glm::vec2 axis{0.0f};
    if (has_button(command, Button::Forward)) {
        axis.y += 1.0f;
    }
    if (has_button(command, Button::Back)) {
        axis.y -= 1.0f;
    }
    if (has_button(command, Button::Right)) {
        axis.x += 1.0f;
    }
    if (has_button(command, Button::Left)) {
        axis.x -= 1.0f;
    }
    if (glm::dot(axis, axis) > 0.0f) {
        axis = glm::normalize(axis);
    }
    // Rotate into world space by yaw. Camera convention: yaw=0 faces -Z.
    const float s = std::sin(command.yaw);
    const float c = std::cos(command.yaw);
    const glm::vec2 forward{s, -c};  // (x, z)
    const glm::vec2 right{c, s};
    return forward * axis.y + right * axis.x;
}

// Local forward component of the wish direction, in [-1, 1]. Sprinting is
// only allowed when actually pushing forward.
float forward_input(const InputCommand& command) {
    float axis = 0.0f;
    if (has_button(command, Button::Forward)) {
        axis += 1.0f;
    }
    if (has_button(command, Button::Back)) {
        axis -= 1.0f;
    }
    return axis;
}

constexpr float kMantleHeight = 1.3f;

bool clear_mantle(const glm::vec3& feet, const eng::RayHit& top,
                  const eng::CharacterController& controller, eng::PhysicsWorld& world) {
    if (top.normal.y < std::cos(glm::radians(controller.config().max_slope_degrees)) ||
        top.position.y - feet.y > kMantleHeight + 0.001f) {
        return false;
    }
    const glm::vec3 raised{feet.x, top.position.y, feet.z};
    return controller.standing_path_clear(world, feet, raised) &&
           controller.standing_path_clear(world, raised, top.position);
}

// Find a face above step height, then a walkable top far enough behind the
// face for the capsule. A ray alone would happily climb into a low ceiling
// or through an overhang touching only the player's shoulder.
std::optional<glm::vec3> mantle_landing(const glm::vec3& feet, float yaw,
                                        const eng::CharacterController& controller,
                                        eng::PhysicsWorld& world) {
    constexpr glm::vec3 up{0.0f, 1.0f, 0.0f};
    const glm::vec3 forward{std::sin(yaw), 0.0f, -std::cos(yaw)};
    const float step = controller.config().step_height;
    const auto face = world.raycast(feet + up * (step + 0.01f), forward, 0.9f);
    if (!face || glm::dot(face->normal, forward) > -0.5f) {
        return std::nullopt;
    }
    const glm::vec3 above = feet + forward * (face->distance + controller.config().radius + 0.05f) +
                            up * (kMantleHeight + 0.1f);
    const auto top = world.raycast(above, -up, kMantleHeight + 0.1f - step);
    if (!top || !clear_mantle(feet, *top, controller, world)) {
        return std::nullopt;
    }
    return top->position;
}

const Ladder* ladder_at(const PlayerState& state, const InputCommand& command,
                        const Traversal& traversal) {
    if (traversal.ladders.empty() || (state.on_ground && forward_input(command) <= 0.0f)) {
        return nullptr;
    }
    const glm::vec3 look{std::sin(command.yaw), 0.0f, -std::cos(command.yaw)};
    for (const Ladder& ladder : traversal.ladders) {
        const auto offset = glm::abs(state.position - ladder.center);
        const auto half = ladder.size * 0.5f;
        if (offset.x > half.x || offset.z > half.z || offset.y > half.y + 0.01f ||
            glm::dot(look, -ladder.outward) < 0.7f) {
            continue;
        }
        // Let a jump carry the player clear, even after the button is
        // released. Back explicitly takes hold to descend from above.
        if (glm::dot(state.velocity, ladder.outward) <= 0.1f || forward_input(command) < 0.0f) {
            return &ladder;
        }
    }
    return nullptr;
}

// A ladder may end on the lip of a thin deck with no wall below it.
// Probe just inside the upper floor, then use the same two sweeps and
// snapshot-backed mantle as a player vaulting an ordinary ledge.
std::optional<glm::vec3> ladder_landing(glm::vec3 feet, const Ladder& ladder,
                                        const eng::CharacterController& controller,
                                        eng::PhysicsWorld& world) {
    const float height = ladder.center.y + ladder.size.y * 0.5f;
    if (height - feet.y > kMantleHeight)
        return std::nullopt;
    const float depth = glm::dot(glm::abs(ladder.outward), ladder.size) * 0.5f;
    const float gap = glm::dot(feet - ladder.center, ladder.outward) + depth;
    glm::vec3 above = feet - ladder.outward * (gap + controller.config().radius + 0.35f);
    above.y = height + 0.1f;
    const auto top = world.raycast(above, {0.0f, -1.0f, 0.0f}, 0.2f);
    if (!top || !clear_mantle(feet, *top, controller, world))
        return std::nullopt;
    return top->position;
}

void advance_mantle(PlayerState& state, eng::CharacterController& controller,
                    eng::PhysicsWorld& world) {
    // Both segments were swept against the static world on activation.
    // Move a fraction of the remaining distance so replay needs no origin.
    MovementTech& tech = state.tech;
    constexpr int across_ticks = kMantleTicks / 2;
    const int up_ticks = static_cast<int>(tech.mantle_ticks) - across_ticks;
    if (up_ticks > 0) {
        state.position.y +=
            (tech.mantle_target.y - state.position.y) / static_cast<float>(up_ticks);
    } else {
        state.position +=
            (tech.mantle_target - state.position) / static_cast<float>(tech.mantle_ticks);
    }
    --tech.mantle_ticks;
    state.on_ground = tech.mantle_ticks == 0;
    if (state.on_ground) {
        state.position = tech.mantle_target;
        tech.mantle_target = {};
    }
    state.velocity = {};
    state.sprinting = false;
    state.crouching = false;
    controller.set_position(state.position);
    controller.set_velocity(state.velocity);
    controller.set_crouched(world, false);
    controller.refresh_ground(world);
}

void slide(glm::vec2& horizontal, const glm::vec3& feet, float dt, const MoveConfig& config,
           eng::PhysicsWorld& world) {
    horizontal *= std::max(0.0f, 1.0f - 1.9f * dt);
    // The horizontal part of gravity projected onto the support plane.
    // Query at this tick's feet, never the controller's last contact (which
    // might be from a future tick during reconciliation).
    if (const auto floor = world.movement_raycast(feet + glm::vec3{0.0f, 0.15f, 0.0f},
                                                  {0.0f, -1.0f, 0.0f}, 0.5f)) {
        const glm::vec3 n = floor->normal;
        horizontal += glm::vec2{n.x, n.z} * (config.gravity * n.y * dt);
    }
}

// Gravity can turn a long fall into horizontal speed at the next bank.
// Bound the entire incoming velocity before the collision redirects it.
glm::vec3 surf_velocity(glm::vec3 velocity, float limit) {
    const float speed = glm::length(velocity);
    return speed > limit ? velocity * (limit / speed) : velocity;
}

// Test the feet after moving, including the tick we land. Apply at most
// one trigger, even if one exit sits directly on another entrance.
TraversalEvent traverse(PlayerState& state, const Traversal& traversal,
                        eng::CharacterController& controller, eng::PhysicsWorld& world) {
    if (state.on_ground) {
        for (const JumpPad& pad : traversal.pads) {
            if (!in_traversal_trigger(state.position, pad.position, true)) {
                continue;
            }
            // Keep the solved flight time and compensate for stepping on
            // the rim without snapping the player to the centre.
            state.velocity = pad.velocity + (pad.position - state.position) / pad.flight_seconds;
            state.on_ground = false;
            state.sprinting = false;
            state.tech.slide_ticks = 0;
            controller.set_velocity(state.velocity);
            return {true, std::nullopt};
        }
    }
    if (state.tech.teleport_cooldown == 0) {
        for (const Teleporter& gate : traversal.teleporters) {
            if (!in_traversal_trigger(state.position, gate.entry, false)) {
                continue;
            }
            const float speed = std::hypot(state.velocity.x, state.velocity.z);
            state.velocity.x = speed * std::sin(gate.yaw);
            state.velocity.z = -speed * std::cos(gate.yaw);
            state.position = gate.exit;
            state.tech.teleport_cooldown = kTeleportCooldownTicks;
            controller.set_position(state.position);
            controller.set_velocity(state.velocity);
            controller.refresh_ground(world);
            state.on_ground = controller.on_ground() && state.velocity.y <= 0.0f;
            return {false, gate.yaw};
        }
    }
    return {};
}

}  // namespace

bool has_standing_headroom(const glm::vec3& feet, eng::PhysicsWorld& world,
                           const MoveConfig& config) {
    // Cast from just above the crouched head up to standing height. Anything
    // hit means a ceiling is in the way.
    const float start = config.crouch_height * 0.9f;
    const float needed = config.stand_height + config.stand_clearance_epsilon - start;
    const glm::vec3 origin = feet + glm::vec3{0.0f, start, 0.0f};
    return !world.movement_raycast(origin, {0.0f, 1.0f, 0.0f}, needed).has_value();
}

TraversalEvent advance_player(PlayerState& state, const InputCommand& command, float dt,
                              eng::CharacterController& controller, eng::PhysicsWorld& world,
                              const MoveConfig& config, const Traversal& traversal,
                              std::uint32_t server_tick) {
    sync_lifts(world, traversal, server_tick);
    if (state.on_ground) {
        state.position += lift_displacement(traversal, server_tick, state.position);
    }
    MovementTech& tech = state.tech;
    const bool jump = has_button(command, Button::Jump);
    const bool pressed_jump = jump && !tech.jump_held;
    tech.jump_held = jump;
    if (tech.slide_cooldown > 0) {
        --tech.slide_cooldown;
    }
    if (tech.teleport_cooldown > 0) {
        --tech.teleport_cooldown;
    }
    // --- stance -------------------------------------------------------
    // Crouching is immediate; standing back up requires headroom, so a player
    // cannot stand inside geometry they crouched under.
    const bool wants_crouch = has_button(command, Button::Crouch);
    if (!wants_crouch || !state.on_ground || jump) {
        tech.slide_ticks = 0;
    }
    const Ladder* ladder = !wants_crouch && !state.crouching && tech.mantle_ticks == 0
                               ? ladder_at(state, command, traversal)
                               : nullptr;
    if (ladder && !jump && forward_input(command) > 0.0f) {
        if (auto landing = ladder_landing(state.position, *ladder, controller, world)) {
            tech.mantle_target = *landing;
            tech.mantle_ticks = kMantleTicks;
        }
    } else if (!ladder && tech.mantle_ticks == 0 && pressed_jump && state.on_ground &&
               !wants_crouch && !state.crouching) {
        if (auto landing = mantle_landing(state.position, command.yaw, controller, world)) {
            tech.mantle_target = *landing;
            tech.mantle_ticks = kMantleTicks;
        }
    }
    if (tech.mantle_ticks > 0) {
        advance_mantle(state, controller, world);
        return state.on_ground ? traverse(state, traversal, controller, world) : TraversalEvent{};
    }

    if (ladder && !jump) {
        state.sprinting = false;
        tech.slide_ticks = 0;
        // A blocked or missing landing leaves the climber at the last rung.
        const float remaining = ladder->center.y + 0.5f * ladder->size.y - state.position.y;
        const float speed =
            std::min(kLadderSpeed * forward_input(command), std::max(remaining, 0.0f) / dt);
        controller.set_position(state.position);
        controller.set_crouched(world, false);
        controller.set_velocity({0.0f, speed, 0.0f});
        controller.refresh_ground(world);
        controller.update(world, dt, {});
        state.position = controller.position();
        state.velocity = controller.velocity();
        state.on_ground = controller.on_ground() && speed <= 0.0f;
        return traverse(state, traversal, controller, world);
    }
    if (ladder && pressed_jump) {
        state.velocity = ladder->outward * (config.max_speed * 0.75f);
        state.velocity.y = config.jump_speed;
    }

    glm::vec2 horizontal{state.velocity.x, state.velocity.z};
    if (state.sprinting && state.on_ground && wants_crouch && !jump && tech.slide_cooldown == 0 &&
        glm::length(horizontal) >= config.max_speed) {
        tech.slide_ticks = kSlideTicks;
        tech.slide_cooldown = kSlideCooldownTicks;
        horizontal *= 1.35f;
    }
    if (wants_crouch) {
        state.crouching = true;
    } else if (state.crouching && has_standing_headroom(state.position, world, config)) {
        state.crouching = false;
    }
    controller.set_crouched(world, state.crouching);

    // Sprint: grounded, not crouching, and pushing forward.
    state.sprinting = has_button(command, Button::Sprint) && state.on_ground && !state.crouching &&
                      forward_input(command) > 0.0f;

    // Weapon switches take effect on the requested tick. Prediction and
    // replay see the same slot, including the Search ownership correction.
    const float carry = state.infected ? 1.15f : (command.weapon_slot == kLmgSlot ? 0.9f : 1.0f);
    float max_speed = config.max_speed * carry;
    if (state.crouching) {
        max_speed *= config.crouch_multiplier;
    } else if (state.sprinting) {
        max_speed *= config.sprint_multiplier;
    }

    // Jumping on the landing tick carries momentum into the next hop.
    // Air acceleration caps only the component along the desired direction.
    // A perpendicular strafe can still add speed up to the absolute limit.
    const bool airborne = !state.on_ground || jump;
    float speed_limit = airborne ? config.max_air_speed * carry : max_speed;
    if (tech.slide_ticks > 0) {
        --tech.slide_ticks;
        slide(horizontal, state.position, dt, config, world);
        speed_limit = config.max_slide_speed * carry;
    } else {
        if (!airborne) {
            horizontal *= std::max(0.0f, 1.0f - config.friction * dt);
        }
        const glm::vec2 wish = wish_direction(command);
        const float accel = airborne ? config.air_accel : config.ground_accel;
        const float gap = max_speed - glm::dot(horizontal, wish);
        if (gap > 0.0f) {
            horizontal += wish * std::min(accel * max_speed * dt, gap);
        }
    }

    // Hard ceiling as well, in case an external impulse overshot it.
    const float speed = glm::length(horizontal);
    if (speed > speed_limit) {
        horizontal *= speed_limit / speed;
    }

    // Vertical: jump / gravity. A small downward bias while grounded keeps
    // the character glued to ramps and stairs.
    float vertical = state.velocity.y;
    if (state.on_ground) {
        vertical = jump ? config.jump_speed : -0.5f;
    } else {
        vertical -= config.gravity * dt;
    }

    const glm::vec3 velocity{horizontal.x, vertical, horizontal.y};
    const glm::vec3 gravity{0.0f, -config.gravity, 0.0f};

    // Sync the collision proxy to the authoritative state, then step it.
    // refresh_ground makes the step a pure function of (position, velocity):
    // without it, prediction replay would see stale internal contact state.
    controller.set_position(state.position);
    if (config.surf && airborne) {
        controller.set_velocity(surf_velocity(velocity, speed_limit));
        controller.update_sliding(world, dt, gravity);
    } else {
        controller.set_velocity(velocity);
        controller.refresh_ground(world);
        controller.update(world, dt, gravity);
    }

    state.position = controller.position();
    state.velocity = controller.velocity();
    state.on_ground = controller.on_ground();
    return traverse(state, traversal, controller, world);
}

}  // namespace game
