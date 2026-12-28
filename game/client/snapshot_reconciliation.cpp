#include "game/client/snapshot_reconciliation.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

#include "engine/core/log.h"
#include "game/client/hotbar.h"
#include "game/client/net_client.h"
#include "game/shared/input_command.h"
#include "game/shared/interpolation.h"
#include "game/shared/player_movement.h"
#include "game/shared/prediction.h"
#include "game/shared/protocol.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/traversal.h"
#include "game/shared/weapon.h"

namespace game {

void WeaponSnapshots::apply(NetClient& net, std::uint32_t client_tick,
                            std::optional<std::uint8_t> starting_weapon) const {
    // How long the LAST prediction of a burst waits for its echo before it is
    // written off (every earlier one is settled by the echo after it).
    // Generous, because a late echo discarded early is drawn TWICE -- once
    // predicted, once as an unpredicted echo.
    constexpr std::uint32_t kPredictedShotExpiryTicks = 240;
    const auto status = net.take_weapon_status();
    // Reliable status can precede the first snapshot after spawning.
    // Always reconcile its magazine against the class in that message.
    equip_class(status ? status->active_class : net.active_class());
    loadout.owned = net.owned();
    loadout.quickdraw = net.quickdraw();
    loadout.zombie_perks = net.zombie_perks();
    loadout.upgrades = net.upgrades();
    if (net.match_mode() == MatchMode::Survival && net.buy_phase()) {
        // The wave refill supersedes shots sent in flight when the
        // last enemy fell. No combat commands run during the break.
        weapon_history.clear();
        shot_ledger.clear();
    }
    if (net.take_loadout_reset()) {
        reset_controls();
        // Welcome or respawn: a fresh loadout on the server, and the
        // shots predicted in the previous life answer to nothing.
        // The input history is NOT cleared: the commands sent since
        // the server respawned us -- while this side still thought
        // it was dead -- are ones the server is running, and the
        // respawn's own WeaponStatus (sent with it) says exactly
        // which commands its fresh loadout already includes.
        reset_loadout(loadout, arsenal);
        previous_weapon = {};
        loadout.slot = arsenal.clamp_slot(net.self_weapon_slot());
        desired_slot =
            starting_weapon && net.owns_slot(*starting_weapon) ? *starting_weapon : loadout.slot;
        shot_ledger.clear();
    }
    // MatchState and WeaponStatus share the reliable channel. Restore
    // the no-reload rule before replaying any unacknowledged shots.
    loadout.chamber = net.match_mode() == MatchMode::Oitc;
    if (status) {
        const std::uint8_t slot = arsenal.clamp_slot(status->slot);
        if (net.combat_frozen() || !net.owns_slot(desired_slot)) {
            desired_slot = slot;
        }
        // A map change can deliver its new inventory just before
        // MatchState. One in the Chamber overrides the stock capacity.
        const bool single =
            slot == kPistolSlot && status->owned == kChamberWeapons && status->magazine == 1;
        const int expected_magazine =
            weapon_capacity(arsenal.at(slot), owns_weapon(status->upgrades, slot));
        if (shot_prediction_enabled && !single && status->magazine != 0 &&
            status->magazine != expected_magazine) {
            eng::log::warn(
                "Server magazine for slot {} is {}, this build's is {}: shots will not "
                "be predicted (weapon configs differ)",
                slot, status->magazine, expected_magazine);
            shot_prediction_enabled = false;
        }
        weapon_history.acknowledge(status->input_sequence);
        const int ammo_before = loadout.weapons[loadout.slot].ammo;
        const std::size_t replayed = reconcile_loadout(loadout, arsenal, *status, weapon_history);
        eng::log::debug("weapon: status at seq {} (slot {} ammo {}), replayed {}: ammo {} -> {}",
                        status->input_sequence, status->slot, status->ammo, replayed, ammo_before,
                        loadout.weapons[loadout.slot].ammo);
    }
    if (const std::size_t expired = shot_ledger.expire(client_tick, kPredictedShotExpiryTicks)) {
        eng::log::debug("shot: {} prediction(s) expired with no echo", expired);
    }
}

void PredictionErrors::record(float meters) {
    last = meters;
    history[cursor] = meters;
    cursor = (cursor + 1) % history.size();
}

bool PlayerSnapshots::reset_on_pause(NetClient& net, Prediction& prediction,
                                     const WeaponSnapshots& weapons,
                                     std::deque<InputCommand>& recent_commands,
                                     BuyItem& pending_buy) const {
    if (!net.take_pause_reset())
        return false;
    // Neither movement nor predicted fire can cross a timeout boundary.
    if (net.paused() || !prediction.pending().empty())
        prediction.reset(player.position, net.infected(), net.server_tick());
    recent_commands.clear();
    weapons.weapon_history.clear();
    weapons.shot_ledger.clear();
    pending_buy = BuyItem::None;
    remote_render_tick = -1.0;
    return true;
}

void PlayerSnapshots::apply(NetClient& net, Prediction& prediction, double dt, Trace trace) const {
    if (const auto ack = net.take_self_ack()) {
        const auto result =
            prediction.reconcile(ack->state, ack->last_processed_input, ack->yaw, ack->server_tick);
        if (trace.doors) {
            eng::log::info("door: tick={} ack={} open={} pred_err={:.4f}m server_z={:.3f}m",
                           ack->server_tick, ack->last_processed_input, net.open_doors(),
                           result.error_meters, ack->state.position.z);
        }
        if (result.exit_yaw)
            crossed({false, result.exit_yaw}, prediction.state());
        if (trace.rocket && player.on_ground && ack->state.velocity.y > 0.0f) {
            eng::log::debug(
                "rocket: launch correction on tick {} (server tick {}, "
                "velocity {:.2f} m/s, rise {:.2f} m over {} inputs)",
                trace.client_tick, ack->server_tick, ack->state.velocity.y,
                prediction.state().position.y - player.position.y, result.replayed);
        }
        errors.record(result.error_meters);
        player = prediction.state();
        previous_player = prediction.previous_state();
        if (trace.cover) {
            eng::log::debug(
                "cover: tick={} ack={} broken={} pred_err={:.4f}m "
                "predicted_z={:.3f}m server_z={:.3f}m",
                ack->server_tick, ack->last_processed_input, net.broken().value_or(0),
                result.error_meters, player.position.z, ack->state.position.z);
        }
        if (net.server_tick() % 300 < kSnapshotDivisor) {
            eng::log::debug("net: rtt={}ms pred_err={:.4f}m pending={} interp_buffer_tick={:.1f}",
                            net.rtt_ms(), result.error_meters, prediction.pending().size(),
                            remote_render_tick);
        }
    }
    prediction.update_smoothing(static_cast<float>(dt));
    sync_scenery(net.self_alive() ? prediction.open_doors() : net.open_doors(),
                 net.self_alive() ? prediction.predicted_tick() : net.server_tick(), false);

    // Remote render time trails the newest snapshot; advance at tick
    // rate and gently slew toward the target to absorb jitter.
    const double target_tick = static_cast<double>(net.server_tick()) - kInterpolationDelayTicks;
    if (net.paused()) {
        remote_render_tick = net.server_tick();
    } else if (remote_render_tick < 0.0) {
        remote_render_tick = target_tick;
    } else {
        remote_render_tick += dt * kTickRate;
        remote_render_tick += (target_tick - remote_render_tick) * std::min(1.0, dt * 4.0);
    }
}

}  // namespace game
