#include "game/server/server_game.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/core/sha1.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/rng.h"

namespace game {
namespace {
template <class T>
std::vector<std::uint8_t> packet(const T& message) {
    eng::ByteWriter w;
    write(w, message);
    return {w.data().begin(), w.data().end()};
}
}  // namespace

void ServerGame::set_bot_config(const BotConfig& config) {
    bot_config_ = config;
    if (recording_ && tick_ == recording_->start_tick)
        recording_->bots = config;
}

void ServerGame::set_replay_sink(std::function<void(const Replay&)> sink) {
    replay_sink_ = std::move(sink);
    // Long empty warmups cost nothing. Start afresh at the first
    // competitive tick, preserving the server's absolute tick number.
    if (replay_sink_ && phase_ == MatchPhase::Playing && !recording_)
        begin_replay(false);
}

void ServerGame::start_recording(std::filesystem::path path) {
    replay_path_ = std::move(path);
    begin_replay(false);
}

std::string ServerGame::replay_alias(const std::string& profile) {
    if (profile.empty())
        return {};
    // Preserve equality across reconnects, without publishing either the
    // bearer token or its persistent lookup hash.
    auto [it, inserted] = aliases_.try_emplace(profile);
    if (inserted)
        it->second = std::format("{:032x}", aliases_.size());
    return it->second;
}

void ServerGame::begin_replay(bool restarted) {
    auto& replay = recording_.emplace();
    aliases_.clear();
    replay_bytes_ = 8192;  // Reserve room for the largest arsenal and roster.
    replay_complete_ = false;
    checksum_ = 0;
    replay.map_path = map_name_;
    replay.mode = mode();
    replay.warmup = phase_ == MatchPhase::Warmup;
    replay.restarted = restarted;
    replay.overtime = overtime_;
    paused_elapsed_ = 0;
    replay.start_tick = restarted ? tick_ - 1 : tick_;
    replay.open_doors = open_doors_;
    replay.end_tick = replay.start_tick;
    replay.arsenal = arsenal_;
    replay.bots = bot_config_;
    replay.rules = rules_;
    replay.next_spawn = next_spawn_;
    if (mode() == MatchMode::Zombies) {
        replay.zombie_round = zombie_start_round_;
        replay.zombie_crowd = zombie_crowd_;
    }
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        const auto& p = *players_[id];
        replay.players.push_back({id, p.name, p.state.position, p.is_bot, p.peer, p.team,
                                  p.selected, p.last_processed_input, replay_alias(p.profile)});
        // A command already received during the countdown may be consumed
        // on the first live tick. Preserve that input window in slot order.
        for (const auto& [sequence, command] : p.pending) {
            const InputPacket input{sequence, 0, p.view_tick, {command}};
            record_event(
                {replay.start_tick,
                 {eng::NetEvent::Type::Message, p.peer, eng::NetChannel::Sequenced, packet(input)},
                 {}});
        }
    }
}

void ServerGame::record_event(ReplayEvent event) {
    if (!recording_ || replay_complete_)
        return;
    event.tick += paused_elapsed_;
    replay_bytes_ += 16 + event.event.data.size() + event.add_bot.size();
    if (replay_bytes_ > kMaxReplayBytes || recording_->events.size() >= kMaxReplayEvents) {
        eng::log::warn("Replay exceeded its event budget");
        recording_.reset();
        return;
    }
    recording_->events.push_back(std::move(event));
}

void ServerGame::record_input(const eng::NetEvent& event) {
    const auto remember_sides = [&](ReplayEvent& record) {
        if (stats_ && !free_for_all(mode()) && !coop_mode(mode()) && !party_mode(mode())) {
            auto& sides = record.team_a.emplace(0);
            for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
                if (players_[id] && players_[id]->team == Team::A)
                    sides |= static_cast<std::uint16_t>(1u << id);
        }
    };
    if (event.type != eng::NetEvent::Type::Message) {
        ReplayEvent record{tick_, {event.type, event.peer, event.channel, {}}, {}};
        if (event.type == eng::NetEvent::Type::Disconnected && phase_ == MatchPhase::Warmup)
            remember_sides(record);
        record_event(std::move(record));
        return;
    }
    // Whitelist simulation traffic. Never persist voice, chat, connection
    // details, malformed packets or arbitrary data appended to a hello.
    if (!valid_replay_message(event.data))
        return;
    eng::ByteReader r{event.data};
    if (read_message_type(r) == MessageType::ClientHello) {
        auto hello = read_client_hello(r);
        if (!hello)
            return;
        if (!hello->secret.empty())
            hello->secret = replay_alias(eng::sha1_hex(hello->secret));
        hello->room.clear();
        hello->create_private = false;
        ReplayEvent join{tick_, {event.type, event.peer, event.channel, packet(*hello)}, {}};
        remember_sides(join);
        record_event(std::move(join));
    } else
        record_event({tick_, event, {}});
}

void ServerGame::record_mark(bool kill, std::uint8_t id) {
    if ((kill && id == kNoPlayer) || !recording_ || replay_complete_ ||
        recording_->marks.size() >= kMaxReplayMarks)
        return;
    if (replay_bytes_ + 6 <= kMaxReplayBytes) {
        recording_->marks.push_back({timeline_tick(), kill, id});
        replay_bytes_ += 6;
    }
}

void ServerGame::record_broadcast(const std::vector<std::uint8_t>& bytes) {
    if (replay_complete_)
        return;
    eng::ByteReader r{bytes};
    const auto type = read_message_type(r);
    if (type == MessageType::PlayerDied) {
        if (auto death = read_player_died(r))
            record_mark(true, death->killer);
    } else if (type == MessageType::ObjectiveEvent) {
        if (auto event = read_objective_event(r))
            record_mark(false, event->player);
    } else if (type != MessageType::FireEvent && type != MessageType::RocketExploded &&
               type != MessageType::GrenadeExploded)
        return;
    for (const auto byte : bytes)
        checksum_ = hash_combine(checksum_, byte);
}

void ServerGame::finish_replay_tick() {
    if (replay_complete_)
        return;
    const auto mix = [&](std::uint32_t value) { checksum_ = hash_combine(checksum_, value); };
    const auto scalar = [&](float value) { mix(std::bit_cast<std::uint32_t>(value)); };
    const auto state = match_state();
    mix(tick_);
    mix(open_doors_);
    for (const auto& lift : markers_.traversal.lifts) {
        const auto position = lift_position(lift, tick_);
        scalar(position.x);
        scalar(position.y);
        scalar(position.z);
    }
    mix(static_cast<std::uint32_t>(cover_.broken));
    mix(static_cast<std::uint32_t>(cover_.broken >> 32));
    mix(state.score_a);
    mix(state.score_b);
    mix(static_cast<std::uint32_t>(state.phase));
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        const auto& p = *players_[id];
        mix(id);
        mix(p.pose_flags());
        mix(p.stats.kills);
        mix(p.stats.deaths);
        mix(p.stats.objectives);
        mix(p.loadout.slot);
        if (mode() == MatchMode::Zombies) {
            mix(p.is_bot ? 1u : 0u);
            mix(p.observing ? 1u : 0u);
            mix(p.down.bleed_ticks);
            mix(p.down.revive_ticks);
            mix(p.down.reviver);
            mix(p.loadout.owned);
            for (const auto& weapon : p.loadout.weapons)
                mix(static_cast<std::uint32_t>(weapon.ammo));
            mix(static_cast<std::uint32_t>(p.repairing.value_or(economy_.boards.size())));
            mix(p.repair_ticks);
        }
        scalar(p.health.current);
        scalar(p.health.armor);
        scalar(p.state.position.x);
        scalar(p.state.position.y);
        scalar(p.state.position.z);
        scalar(p.state.velocity.x);
        scalar(p.state.velocity.y);
        scalar(p.state.velocity.z);
    }
    if (mode() == MatchMode::Zombies) {
        mix(zombie_self_revive_spent_ ? 1u : 0u);
        mix(static_cast<std::uint32_t>(zombie_round_team_));
        mix(static_cast<std::uint32_t>(zombie_ordinal_));
        mix(static_cast<std::uint32_t>(zombie_retries_.size()));
        for (const auto kind : zombie_retries_)
            mix(static_cast<std::uint32_t>(kind));
        mix(static_cast<std::uint32_t>(acid_.size()));
        for (const auto& drop : acid_) {
            scalar(drop.view.position.x);
            scalar(drop.view.position.y);
            scalar(drop.view.position.z);
            scalar(drop.velocity.x);
            scalar(drop.velocity.y);
            scalar(drop.velocity.z);
            mix(drop.view.ticks);
            mix(drop.view.landed ? 1u : 0u);
        }
        mix(economy_.opened);
        mix(economy_.power ? 1u : 0u);
        mix(economy_.crate);
        mix(economy_.crate_uses);
        for (const auto& trap : economy_.traps) {
            mix(trap.active_ticks);
            mix(trap.cooldown_ticks);
            mix(trap.buyer);
        }
        mix(economy_.exfil_ticks);
        mix(economy_.exfil_complete ? 1u : 0u);
        mix(economy_.escaped_mask);
        mix(next_zombie_tick_);
        mix(survival_.break_ticks);
        for (std::size_t id = 0; id < perk_order_.size(); ++id) {
            mix(economy_.perks[id]);
            mix(economy_.upgrades[id]);
            // Equal perk masks can produce different losses on a down.
            mix(static_cast<std::uint32_t>(perk_order_[id].size()));
            for (const auto perk : perk_order_[id])
                mix(static_cast<std::uint32_t>(perk));
        }
        for (const auto& rocket : rockets_)
            scalar(rocket.damage_scale);
        for (const auto points : economy_.points)
            mix(points);
        for (const auto boards : economy_.boards)
            mix(boards);
        for (const auto count : paid_repairs_)
            mix(count);
    }
    // The horde is simulated, never recorded, so it must replay exactly.
    for (const auto& zombie : zombies_) {
        if (!zombie)
            continue;
        mix(zombie->serial);
        mix(static_cast<std::uint32_t>(zombie->state) |
            (static_cast<std::uint32_t>(zombie->state_ticks) << 8u));
        mix(static_cast<std::uint32_t>(zombie->kind));
        mix(static_cast<std::uint32_t>(zombie->boss_action));
        scalar(zombie->aim.x);
        scalar(zombie->aim.y);
        scalar(zombie->aim.z);
        scalar(zombie->health_max);
        mix(zombie->target);
        mix(zombie->notice_ticks);
        mix(zombie->window.value_or(kNoPlayer));
        scalar(zombie->health);
        scalar(zombie->position.x);
        scalar(zombie->position.y);
        scalar(zombie->position.z);
        scalar(zombie->yaw);
    }
    mix(zombie_queue_);
    mix(survival_.remaining);
    if (!recording_)
        return;
    auto& r = *recording_;
    if (timeline_tick() - r.start_tick > kMaxReplayTicks) {
        eng::log::warn("Replay exceeded its duration budget");
        recording_.reset();
        return;
    }
    r.end_tick = timeline_tick();
    r.checksum = checksum_;
    if (phase_ == MatchPhase::Ended) {
        replay_complete_ = true;
        flush_review();
        // The public replay format references installed assets by name. A
        // withdrawn library file could no longer be resolved by viewers.
        // Moderation reviews above keep their own copy of its geometry.
        if (replay_sink_ && !shared_json_)
            replay_sink_(r);
        if (replay_path_.empty())
            recording_.reset();
    }
}

bool ServerGame::write_replay() const {
    if (replay_path_.empty())
        return true;
    if (!recording_)
        return false;
    return write_replay_file(replay_path_, *recording_);
}
}  // namespace game
