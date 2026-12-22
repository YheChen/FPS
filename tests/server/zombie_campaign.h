#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "game/shared/input_command.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/weapon.h"
#include "game/shared/zombie_economy.h"
#include "game/shared/zombies.h"
#include "tests/server/fake_transport.h"

namespace test {

// Two input streams in the server harness. Only decoded network messages
// and the authored map guide the route, aiming and loadout simulation.
struct CampaignSurvivor {
    std::uint8_t id;
    std::size_t delay;
    game::Snapshot view{};
    game::Loadout predicted{};
    game::WeaponInputHistory pending;
    std::deque<std::vector<std::uint8_t>> commands;
    std::deque<std::vector<Sent>> replies;
    std::size_t waypoint = 0;
    unsigned confirmed = 0;
    unsigned corrections = 0;
    bool staggered = false;

    CampaignSurvivor(std::uint8_t slot, std::size_t latency)
        : id(slot), delay(latency), commands(latency), replies(latency) {}

    void status(const game::WeaponStatusMsg& update, const game::Arsenal& arsenal) {
        const auto before = predicted;
        pending.acknowledge(update.input_sequence);
        game::reconcile_loadout(predicted, arsenal, update, pending);
        if (!game::owns_weapon(before.upgrades, update.slot) ||
            !game::owns_weapon(update.upgrades, update.slot))
            return;
        ++confirmed;
        const auto& a = before.weapons[update.slot];
        const auto& b = predicted.weapons[update.slot];
        if (a.ammo != b.ammo || std::abs(a.cooldown_seconds - b.cooldown_seconds) > 0.0001f ||
            std::abs(a.reload_remaining_seconds - b.reload_remaining_seconds) > 0.0001f)
            ++corrections;
    }

    void predict(const game::InputCommand& cmd, const game::Arsenal& arsenal, std::uint32_t tick) {
        const bool fire = game::has_button(cmd, game::Button::Fire);
        const bool reload = game::has_button(cmd, game::Button::Reload);
        const bool aim = game::has_button(cmd, game::Button::Aim);
        pending.record({tick, cmd.weapon_slot, fire, reload, aim});
        game::update_loadout(predicted, arsenal, cmd.weapon_slot, fire, reload, game::kTickSeconds,
                             aim);
    }

    void input(FakeTransport& net, const game::Arsenal& arsenal, const game::MapMarkers& markers,
               const eng::PhysicsWorld& world, std::uint32_t tick, bool escape = false) {
        const auto cmd = decide(markers, world, tick, escape);
        predict(cmd, arsenal, tick);
        commands.push_back(input_bytes(tick, cmd, view.server_tick));
        if (!commands.front().empty())
            net.queue_message(id + 1u, std::move(commands.front()), eng::NetChannel::Sequenced);
        commands.pop_front();
    }

    game::InputCommand decide(const game::MapMarkers& map, const eng::PhysicsWorld& world,
                              std::uint32_t tick, bool escape = false) {
        using namespace game;
        InputCommand cmd;
        cmd.weapon_slot = kLmgSlot;
        const auto self = std::find_if(view.players.begin(), view.players.end(),
                                       [&](const auto& p) { return p.player_id == id; });
        if (self == view.players.end() || !(self->flags & kFlagAlive))
            return cmd;
        const auto feet = self->position;
        const auto eye = feet + glm::vec3{0, kMove.eye_height, 0};
        const auto aim_at = [&](glm::vec3 dir) {
            cmd.yaw = std::atan2(dir.x, -dir.z);
            cmd.pitch = std::atan2(dir.y, std::hypot(dir.x, dir.z));
        };
        const auto& economy = view.economy;
        if (escape) {
            // Both cover Dispatch. The first to fund the call walks to the shutter,
            // then rejoins the other shooter in the marked square.
            if (waypoint == 0 && !economy.exfil_ticks && view.survival.wave >= kZombieExfilRound &&
                economy.points[id] >= kZombieBeaconPrice &&
                (id == 0 || economy.points[0] < kZombieBeaconPrice))
                waypoint = 1;
            const bool call = waypoint == 1 && !economy.exfil_ticks;
            const auto target = call ? glm::vec3{-10.5f, 0, 6.5f}
                                     : map.exfil->center + glm::vec3{id ? 2.0f : 1.0f, 0, -1.95f};
            const auto offset = (target - feet) * glm::vec3{1, 0, 1};
            if (glm::length(offset) > (call ? 0.35f : 0.85f)) {
                aim_at(offset);
                set_button(cmd, Button::Forward, true);
                set_button(cmd, Button::Sprint, glm::length(offset) > 2.0f);
                return cmd;
            }
            if (call) {
                aim_at(*map.beacon - eye);
                set_button(cmd, Button::Use, tick % 6 == 0);
                return cmd;
            }
        } else {
            // Bank enough for the three gates on the route to the loft and two upgrades.
            if (waypoint == 0 && view.survival.break_ticks > 0 && economy.points[0] >= 6100 &&
                economy.points[1] >= 2600)
                ++waypoint;
            struct Stop {
                float x, z;
                int gate = -1;
            };
            constexpr Stop route[] = {{-14, 7},         {-9.8f, 10, 0}, {-5, 10},
                                      {-5, 3},          {-2, 1.7f, 2},  {-2, -2},
                                      {-6.3f, -2, 3},   {-14, -2},      {-14, -13.5f},
                                      {-10.5f, -13.5f}, {-10.5f, -10},  {-10.5f, -6}};
            if (waypoint < std::size(route)) {
                const auto stop = route[waypoint];
                glm::vec3 offset{stop.x - feet.x, 0, stop.z - feet.z};
                if (!waypoint)
                    offset.x += id ? 1.0f : -1.0f;
                // Extrapolate the walk to delivery of this command.
                offset -= glm::vec3{self->velocity.x, 0, self->velocity.z} *
                          (static_cast<float>(delay * 2) * kTickSeconds);
                if (glm::length(offset) > 0.85f) {
                    aim_at(offset);
                    set_button(cmd, Button::Forward, true);
                    set_button(cmd, Button::Sprint, glm::length(offset) > 3.5f);
                    return cmd;
                }
                if (waypoint) {
                    const bool press = tick % 6 == 0;
                    if (stop.gate >= 0 && !(economy.opened & (1u << stop.gate))) {
                        aim_at(map.barriers[static_cast<std::size_t>(stop.gate)].center - eye);
                        set_button(cmd, Button::Use, !id && press);
                    } else if (waypoint == 10 && !economy.power) {
                        aim_at(*map.power - eye);
                        set_button(cmd, Button::Use, press);
                    } else if (waypoint == 11 && !economy.upgrades[id]) {
                        aim_at(*map.bench - eye);
                        set_button(cmd, Button::Use, press);
                    } else {
                        ++waypoint;
                    }
                    return cmd;
                }
            }
        }
        float best = 100.0f;
        for (const auto& z : view.zombies) {
            if (z.state == ZombieState::Dying || z.state == ZombieState::Rising)
                continue;
            const auto ray = zombie_feet(z) + glm::vec3{0, zombie_height(z.kind) * 0.92f, 0} - eye;
            const auto distance = glm::length(ray);
            // Divide the two Dispatch windows between the shooters while
            // still responding to anyone who gets through.
            const bool west = zombie_feet(z).x < -17.0f;
            const auto score =
                distance + (escape && (id == 0) != west && distance > 3.0f ? 8.0f : 0.0f);
            if (distance < 0.05f || score >= best ||
                world.raycast(eye, ray / distance, distance - 0.02f))
                continue;
            best = score;
            aim_at(ray);
        }
        cmd.yaw -= predicted.recoil.yaw;
        cmd.pitch = std::clamp(cmd.pitch - predicted.recoil.pitch, -1.54f, 1.54f);
        set_button(cmd, Button::Use, view.survival.down_mask != 0);
        set_button(cmd, Button::Aim, true);
        set_button(cmd, Button::Fire, best < 100.0f);
        const int ammo = predicted.weapons[kLmgSlot].ammo;
        // Stagger the first reload to keep at least one belt firing.
        if (escape && id == 1 && !staggered && ammo > 0 && ammo <= 50) {
            staggered = true;
            set_button(cmd, Button::Fire, false);
            set_button(cmd, Button::Reload, true);
            return cmd;
        }
        set_button(cmd, Button::Reload, ammo == 0 || (view.survival.break_ticks > 90 && ammo < 90));
        return cmd;
    }
};

}  // namespace test
