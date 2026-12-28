#include "game/server/server_game.h"

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "game/shared/hitscan.h"
#include "game/shared/interaction.h"

namespace game {

ServerGame::ModeTick ServerGame::begin_mode_tick(eng::IServerTransport& net) {
    if (party_mode(mode()) && phase_ == MatchPhase::Playing && !party_started_)
        start_party(net);
    const bool search = mode() == MatchMode::Search && phase_ != MatchPhase::Warmup;
    const bool duel = mode() == MatchMode::Duel && phase_ != MatchPhase::Warmup;
    const bool survival = mode() == MatchMode::Survival && phase_ != MatchPhase::Warmup;
    const bool shopping =
        (search && round_.phase == RoundPhase::Buy) || (survival && survival_.break_ticks > 0);
    // A duel freezes like a Search buy phase, but there is no shop.
    const bool frozen = shopping || (search && round_.phase == RoundPhase::Result) ||
                        (duel && phase_ == MatchPhase::Playing &&
                         (round_.phase == RoundPhase::Buy || round_.phase == RoundPhase::Result)) ||
                        (phase_ == MatchPhase::Playing && party_mode(mode()) && !party_started_);
    const bool round_or_wave =
        phase_ != MatchPhase::Warmup && (round_mode(mode()) || coop_mode(mode()));
    return {round_or_wave, shopping, frozen};
}

void ServerGame::apply_mode_input(Player& player, InputCommand& command, const ModeTick& gates,
                                  eng::IServerTransport& net) {
    if (!gates.round_or_wave)
        return;
    // Allow ordinary packet jitter, but a single sample cannot
    // keep planting or defusing after input stops arriving.
    if (command.sequence != player.last_command.sequence) {
        player.last_input_tick = tick_;
    } else if (tick_ - player.last_input_tick >= kStarvationJumpTicks) {
        set_button(command, Button::Use, false);
    }
    if (gates.shopping && player.alive && phase_ == MatchPhase::Playing &&
        buy_item(command) != BuyItem::None && buy_item(command) != buy_item(player.last_command)) {
        purchase(player, buy_item(command), net);
    }
    if (gates.frozen) {
        // Preserve the request edge but zero all simulation inputs.
        const auto item = buy_item(command);
        command.buttons = 0;
        set_buy_item(command, item);
        command.weapon_slot = player.loadout.slot;
    }
}

bool ServerGame::mode_uses_action(std::uint8_t id, const InputCommand& command) const {
    if (phase_ != MatchPhase::Playing)
        return false;
    const auto& player = *players_[id];
    // The bomb can be planted at the edge of its site, near a doorway.
    const auto feet = player.state.position;
    if (mode() == MatchMode::Search) {
        if (round_.phase == RoundPhase::Planted && player.team != round_.attackers)
            return glm::distance(feet, round_.bomb) <= kDefuseRadius;
        return round_.phase == RoundPhase::Live && round_.carrier == id &&
               plant_site(feet, markers_.sites) != kNoPlayer;
    }
    if (coop_mode(mode()) && player.team == Team::A) {
        for (const auto& casualty : players_)
            if (casualty && casualty->down.bleed_ticks &&
                glm::distance(feet, casualty->state.position) <= kReviveRadius)
                return true;
        if (mode() == MatchMode::Zombies) {
            const auto target =
                zombie_target(markers_, economy_, feet, view_direction(command.yaw, command.pitch),
                              eye_height_for(player.state));
            if (target.kind != ZombieUse::None && zombie_sight(world_, feet, target))
                return true;
        }
    }
    return false;
}

std::array<Interaction, kMaxPlayers> ServerGame::hold_inputs() const {
    std::array<Interaction, kMaxPlayers> inputs{};
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        const auto& p = *players_[id];
        const auto& cmd = p.last_command;
        const bool moving = moving_for_interaction(p.state, cmd);
        inputs[id] = {has_button(cmd, Button::Use), moving, p.damaged};
    }
    return inputs;
}

void ServerGame::finish_mode_tick(eng::IServerTransport& net) {
    if (mode() == MatchMode::Search)
        step_search(net);
    else if (mode() == MatchMode::Duel)
        step_duel(net);
    else if (mode() == MatchMode::Survival)
        step_survival(net);
    else if (mode() == MatchMode::Zombies)
        step_zombies(net);
    else if (party_mode(mode()))
        step_party(net);
    else
        step_pickups(net);
    step_objectives(net);
}

void ServerGame::mode_death(std::uint8_t victim_id, eng::IServerTransport& net) {
    auto& victim = *players_[victim_id];
    if (mode() == MatchMode::Infected && victim.team == Team::A)
        infect(victim_id, net);
    if (coop_mode(mode()) && victim.team == Team::A) {
        victim.down = Downed{kBleedTicks};
        victim.down_tick = tick_;
        if (mode() == MatchMode::Zombies)
            lose_latest_perk(victim_id, net);
    }
    if (mode() == MatchMode::KillConfirmed)
        objectives_.drop_tag(victim.team, victim.state.position);
}

void ServerGame::mode_kill(std::uint8_t killer_id, std::uint8_t victim_id, KillSource source,
                           std::uint8_t weapon, eng::IServerTransport& net) {
    if (mode() == MatchMode::GunGame)
        ladder_kill(killer_id, victim_id, source == KillSource::Rocket ? kRocketSlot : weapon, net);
    else if (mode() == MatchMode::Oitc)
        players_[killer_id]->loadout.weapons[kPistolSlot].ammo = 1;
    else if (rules_.killstreaks && mode() != MatchMode::Infected && mode() != MatchMode::Duel &&
             players_[killer_id]->alive)
        earn_kill(players_[killer_id]->streak, players_[killer_id]->perk == Perk::Hardline);
    if (mode() == MatchMode::Search ||
        (mode() == MatchMode::Survival && players_[killer_id]->team == Team::A))
        pay(players_[killer_id]->wallet, 300);
}

void ServerGame::mode_leave(std::uint8_t player_id, eng::IServerTransport& net) {
    if (auto dropped = objectives_.drop(player_id, players_[player_id]->state.position)) {
        balance_objective(*dropped);
        broadcast_reliable(encode(*dropped), net);
    }
    release_bomb(player_id);
    strikes_[player_id].reset();
    sentries_[player_id].reset();
}

}  // namespace game
