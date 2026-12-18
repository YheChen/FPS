#include "game/server/server_game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <glm/glm.hpp>

#include "engine/core/log.h"
#include "engine/core/sha1.h"
#include "game/server/status.h"
#include "game/shared/objectives.h"
#include "game/shared/party.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {
namespace {
// The archive limits retained files. Bound the live buffer as well, even for
// an endless Survival session. A partial log must never count as a result.
constexpr std::size_t kMaxEventBytes = 16u * 1024u * 1024u;

std::string position(const glm::vec3& p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
        return "null";
    return std::format("[{:.3f},{:.3f},{:.3f}]", p.x, p.y, p.z);
}

std::string_view weapon_name(KillSource source, std::uint8_t weapon) {
    switch (source) {
        case KillSource::Weapon:
            return weapon < kWeaponNames.size() ? kWeaponNames[weapon] : "world";
        case KillSource::Grenade:
            return "grenade";
        case KillSource::Airstrike:
            return "airstrike";
        case KillSource::Sentry:
            return "sentry";
        case KillSource::Rocket:
            return "rocket";
        case KillSource::Zombie:
            return "zombie";
    }
    return "world";
}
}  // namespace

void ServerGame::set_balance_sink(BalanceSink sink) {
    flush_balance();
    balance_sink_ = std::move(sink);
}

void ServerGame::balance_tick() {
    if (!balance_sink_ || replaying_ || phase_ != MatchPhase::Playing)
        return;
    if (!balance_) {
        balance_ = std::make_unique<Balance>();
        balance_->start = tick_ - 1;
        for (auto& player : players_)
            if (player)
                player->balance_alias.clear();
    }
    std::size_t humans = 0;
    std::size_t bots = 0;
    for (const auto& player : players_) {
        if (!player)
            continue;
        if (player->is_bot)
            ++bots;
        else
            ++humans;
    }
    balance_->humans = std::max(balance_->humans, humans);
    balance_->bots = std::max(balance_->bots, bots);
}

void ServerGame::balance_depart(std::uint8_t id) {
    if (!balance_)
        return;
    balance_->first[id] = {};
    for (auto& victim : balance_->first)
        victim[id] = 0;
}

std::string ServerGame::balance_identity(std::uint8_t id) {
    if (id >= kMaxPlayers || !players_[id])
        return "null";
    auto& player = *players_[id];
    if (!player.profile.empty())
        return json_string(player.profile);
    // Assign a new opaque token for each anonymous occupant. Do not use
    // the peer, player name or remote endpoint, even as hash input.
    if (player.balance_alias.empty())
        player.balance_alias = eng::sha1_hex(
            std::format("anonymous/{}/{}/{}", map_name_, balance_->start, ++balance_->aliases));
    return json_string(player.balance_alias);
}

void ServerGame::balance_append(std::string line) {
    if (line.size() > kMaxEventBytes - balance_->events.size()) {
        balance_->truncated = true;
        eng::log::warn("Balance event limit reached, keeping a partial match");
        return;
    }
    balance_->events += line;
}

void ServerGame::balance_combat(std::uint8_t victim, std::uint8_t attacker, KillSource source,
                                std::uint8_t weapon, bool headshot, std::optional<float> damage,
                                float absorbed) {
    if (!balance_ || balance_->truncated)
        return;
    const auto& target = *players_[victim];
    const auto* actor =
        attacker < kMaxPlayers && players_[attacker] ? &*players_[attacker] : nullptr;
    const auto now = tick_ - balance_->start;
    const auto& pos = target.state.position;
    const auto dist = actor ? glm::distance(actor->state.position, pos) : 0.0f;
    const auto distance = actor && std::isfinite(dist) ? std::format("{:.3f}", dist) : "null";
    auto& hits = balance_->first[victim];
    // Time from this killer's first hit on this life, including damage
    // delivered with a different weapon. Assists do not lengthen their TTK.
    if (actor && damage && !hits[attacker])
        hits[attacker] = now;
    const auto ttk = actor && hits[attacker] ? now - hits[attacker] : 0u;
    const auto role = damage ? "attacker" : "killer";
    const auto who = balance_identity(attacker);
    const auto whom = balance_identity(victim);
    auto line = std::format(
        R"({{"type":"{}","tick":{},"{}":{},"{}_bot":{},"{}_pos":{},"victim":{},"victim_bot":{},"victim_pos":{},"weapon":"{}","distance":{},"headshot":{},)",
        damage ? "damage" : "kill", now, role, who, role, actor && actor->is_bot, role,
        actor ? position(actor->state.position) : "null", whom, target.is_bot, position(pos),
        weapon_name(source, weapon), distance, headshot);
    if (damage) {
        line += std::format("\"amount\":{},\"absorbed\":{}}}\n", *damage, absorbed);
    } else {
        line += std::format("\"ttk_ticks\":{}}}\n", ttk);
        hits = {};
    }
    balance_append(std::move(line));
}

void ServerGame::balance_objective(const ObjectiveEventMsg& event) {
    constexpr std::array kinds{"flag_taken",     "flag_dropped",  "flag_returned", "flag_captured",
                               "point_captured", "tag_confirmed", "tag_denied",    "hill_changed",
                               "promoted",       "demoted"};
    static_assert(kinds.size() == static_cast<std::size_t>(ObjectiveKind::Demoted) + 1);
    balance_objective(kinds[static_cast<std::size_t>(event.kind)], event.player, event.team,
                      event.index);
}

void ServerGame::balance_objective(std::string_view kind, std::uint8_t id, Team team,
                                   std::uint16_t index) {
    if (!balance_ || balance_->truncated)
        return;
    const bool bot = id < kMaxPlayers && players_[id] && players_[id]->is_bot;
    balance_append(std::format(
        R"({{"type":"objective","tick":{},"kind":"{}","player":{},"bot":{},"team":{},"index":{}}})"
        "\n",
        tick_ - balance_->start, kind, balance_identity(id), bot,
        kind == "hill_changed" ? "null" : json_string(team_name(team)), index));
}

std::string ServerGame::balance_result() {
    const auto state = match_state();
    const auto winner = summary_.winner;
    const bool individual = free_for_all(mode());
    std::string margin;
    if (coop_mode(mode())) {
        margin = "null";  // Cooperative, no opposing score.
    } else if (winner == kNoPlayer) {
        margin = "0";
    } else if (individual) {
        int winning = 0;
        int runner_up = 0;
        for (const auto& row : summary_.rows) {
            int score = row.kills;
            if (mode() == MatchMode::Oitc)
                score = lives_left(row.deaths);
            if (mode() == MatchMode::GunGame)
                score = row.id == winner ? static_cast<int>(kGunLadder.size())
                                         : objectives_.state.rungs[row.id];
            if (row.id == winner)
                winning = score;
            else
                runner_up = std::max(runner_up, score);
        }
        margin = std::to_string(winning - runner_up);
    } else if (mode() == MatchMode::Infected) {
        // On timeout even a single remaining survivor wins.
        margin = std::to_string(winner == 0 ? state.score_a : state.score_b);
    } else {
        margin = std::to_string(std::abs(static_cast<int>(state.score_a) - state.score_b));
    }
    return std::format(
        R"({{"type":"end","tick":{},"winner":{},"winner_profile":{},"margin":{},"score_a":{},"score_b":{}}})"
        "\n",
        tick_ - balance_->start, individual && winner != kNoPlayer ? 0 : winner,
        individual ? balance_identity(winner) : "null", margin, state.score_a, state.score_b);
}

void ServerGame::flush_balance() {
    if (!balance_)
        return;
    auto document = std::format(
        R"({{"type":"header","version":1,"map":{},"mode":"{}","humans":{},"bots":{},"tick_rate":{},"truncated":{}}})"
        "\n",
        json_string(map_name_), match_mode_name(mode()), balance_->humans, balance_->bots,
        static_cast<int>(kTickRate), balance_->truncated);
    document += balance_->events;
    if (phase_ == MatchPhase::Ended && !balance_->truncated)
        document += balance_result();
    balance_.reset();
    balance_sink_(document);
}
}  // namespace game
