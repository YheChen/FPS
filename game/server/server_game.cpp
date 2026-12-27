#include "game/server/server_game.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

#include "engine/core/log.h"
#include "engine/core/sha1.h"
#include "game/shared/attachments.h"
#include "game/shared/box_map.h"
#include "game/shared/break_damage.h"
#include "game/shared/duel.h"
#include "game/shared/hitscan.h"
#include "game/shared/interaction.h"
#include "game/shared/interpolation.h"
#include "game/shared/lift_motion.h"
#include "game/shared/penetration.h"
#include "game/shared/rng.h"
#include "game/shared/shot_prediction.h"
#include "game/shared/visibility.h"

namespace game {

namespace {

void require_markers(const std::string& name, const MapMarkers& markers, MatchMode mode) {
    if (const auto error = marker_error(markers, mode)) {
        throw std::invalid_argument(name + ": " + *error);
    }
}

constexpr int kMaxInputPacketsPerSecond = 200;
constexpr int kMaxBadMessages = 10;
constexpr std::size_t kVoiceBytesPerTick = 64;
constexpr std::size_t kVoiceMinCharge = 48;
constexpr int kMaxTalkers = 3;
constexpr std::uint8_t kVoiceHoldTicks = 12;
constexpr float kVoiceRange = 20.0f;
constexpr int kStarvationJumpTicks = 6;

// One shot reports one zone, but a shotgun's pellets can land in several.
// Head beats body beats limb, so a spray that catches a head still reads as
// a headshot -- which is what the shooter saw and what the damage reflects.
int zone_rank(HitZone zone) {
    switch (zone) {
        case HitZone::Head:
            return 2;
        case HitZone::Torso:
            return 1;
        case HitZone::Arm:
        case HitZone::Leg:
            break;
    }
    return 0;
}

template <typename Message>
std::vector<std::uint8_t> encode(const Message& message) {
    eng::ByteWriter writer;
    write(writer, message);
    return {writer.data().begin(), writer.data().end()};
}

// The grid describes what the character controller can stand on and climb,
// so its parameters come from the controller's own, not from numbers typed
// here that would drift the first time either changed.
NavParams nav_params(const MoveConfig& movement) {
    const eng::CharacterConfig character;
    NavParams params;
    params.walk_speed = movement.max_speed;
    params.agent_radius = character.radius;
    params.agent_height = character.height;
    params.step_height = character.step_height;
    params.max_slope_degrees = character.max_slope_degrees;
    return params;
}

NavGrid build_nav(const MapMeshes& meshes, std::string_view map_name, const Traversal& traversal,
                  const MoveConfig& movement) {
    NavGrid grid = build_nav_grid(meshes, nav_params(movement));
    add_traversal_links(grid, traversal);
    eng::log::info("Nav grid for '{}': {}x{} cells, {} walkable", map_name, grid.width(),
                   grid.depth(), grid.walkable_count());
    return grid;
}

}  // namespace

bool ServerGame::supports_rules(const HouseRules& rules, MatchMode mode, std::size_t weapon_count) {
    // Empty arsenals get the built-in rifle. A host cannot request a loadout
    // containing only weapons missing from this server.
    const auto first_allowed = static_cast<std::size_t>(std::countr_zero(rules.weapons));
    return valid_rules(rules, mode) && first_allowed < std::max<std::size_t>(1, weapon_count);
}

ServerGame::ServerGame(const MapGeometry& map, Arsenal arsenal, bool warmup, HouseRules rules)
    : rules_(rules),
      markers_(map.markers),
      map_name_(map.name),
      shared_json_(map.shared_json),
      arsenal_(std::move(arsenal)),
      warmup_enabled_(warmup),
      phase_(warmup ? MatchPhase::Warmup : MatchPhase::Playing) {
    if (!supports_rules(rules_, map.mode, arsenal_.size()))
        throw std::invalid_argument("Invalid house rules for this mode or arsenal");
    require_markers(map_name_, markers_, map.mode);
    if ((map.mode == MatchMode::GunGame || map.mode == MatchMode::Duel || party_mode(map.mode)) &&
        arsenal_.size() < kMaxWeapons)
        throw std::invalid_argument("Gun Game, Duel and party modes need the complete arsenal");
    cover_collision_.install(world_, markers_.breakables);
    if (map.mode == MatchMode::Zombies)
        barrier_collision_.install(world_, markers_);
    if (map.custom)
        add_box_collision(world_, *map.custom);
    else
        game::add_map_collision(world_, map.meshes);
    door_collision_.install(world_, markers_.traversal.doors);
    install_lifts(world_, markers_.traversal);
    configure_jump_pads(markers_.traversal, move_);
    nav_ = build_nav(map.meshes, map_name_, markers_.traversal, move_);
    objectives_.reset(map.mode, markers_.objectives, rules_.score_limit);
    if (map.mode == MatchMode::Zombies)
        reset_zombie_economy();
    else
        nav_.block_breakables(markers_.breakables, 0);
    if (map.mode == MatchMode::Duel)
        start_duel_round(round_, 1);
    pickup_ticks_.resize(markers_.pickups.size());
    if (arsenal_.empty()) {
        arsenal_.weapons.push_back(WeaponConfig{});  // built-in rifle fallback
    }
    eng::log::info("ServerGame: {} static bodies, {} spawns, {} weapons, map '{}'",
                   world_.body_count(), markers_.spawns.size(), arsenal_.size(), map_name_);
    if (warmup_enabled_)
        eng::log::info("Warmup: waiting for players");
}

std::size_t ServerGame::player_count() const {
    std::size_t count = 0;
    for (const auto& player : players_) {
        if (player) {
            ++count;
        }
    }
    return count;
}

std::optional<std::uint8_t> ServerGame::find_player_by_peer(std::uint32_t peer) const {
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players_[i] && players_[i]->peer == peer) {
            return i;
        }
    }
    return std::nullopt;
}

void ServerGame::handle_event(const eng::NetEvent& event, eng::IServerTransport& net) {
    // A hello records its authoritative team assignment after admission.
    if (recording_ && !replay_complete_ &&
        (event.type == eng::NetEvent::Type::Connected ||
         (event.type == eng::NetEvent::Type::Message && !pause_ticks_ && !event.data.empty() &&
          event.data.front() != static_cast<std::uint8_t>(MessageType::ClientHello))))
        record_input(event);
    switch (event.type) {
        case eng::NetEvent::Type::Connected:
            eng::log::info("Peer {} connected (awaiting hello)", event.peer);
            break;
        case eng::NetEvent::Type::Disconnected: {
            if (const auto id = find_player_by_peer(event.peer)) {
                eng::log::info("Player {} '{}' disconnected", *id, players_[*id]->name);
                drop_player(*id, net);
            }
            if (recording_ && !replay_complete_)
                record_input(event);
            break;
        }
        case eng::NetEvent::Type::Message: {
            eng::ByteReader reader{{event.data.data(), event.data.size()}};
            const auto type = read_message_type(reader);
            const auto player_id = find_player_by_peer(event.peer);

            if (!type) {
                if (player_id) {
                    if (++players_[*player_id]->bad_messages > kMaxBadMessages) {
                        eng::log::warn("Player {}: too many bad messages, kicking", *player_id);
                        net.disconnect(event.peer);
                    }
                }
                return;
            }

            if (pause_ticks_ && *type != MessageType::ClientHello && *type != MessageType::ChatSend)
                return;
            if (*type == MessageType::ClientHello) {
                handle_hello(event.peer, reader, net);
                if (recording_ && !replay_complete_)
                    record_input(event);
            } else if (*type == MessageType::Input && player_id) {
                handle_input(*players_[*player_id], reader, net);
            } else if (*type == MessageType::ClassChoice && player_id) {
                handle_class_choice(*players_[*player_id], reader, net);
            } else if (*type == MessageType::PingRequest && player_id) {
                if (const auto request = read_ping_request(reader))
                    handle_ping(*player_id, request->callout, net);
                else if (++players_[*player_id]->bad_messages > kMaxBadMessages)
                    net.disconnect(event.peer);
            } else if (*type == MessageType::EquipCosmetics && player_id) {
                if (const auto request = read_equip_cosmetics(reader);
                    event.channel == eng::NetChannel::Reliable && request)
                    handle_equip(*player_id, request->equipped, net);
                else if (++players_[*player_id]->bad_messages > kMaxBadMessages)
                    net.disconnect(event.peer);
            } else if (*type == MessageType::SprayRequest && player_id) {
                if (event.channel == eng::NetChannel::Reliable && read_spray_request(reader))
                    handle_spray(*player_id, net);
                else if (++players_[*player_id]->bad_messages > kMaxBadMessages)
                    net.disconnect(event.peer);
            } else if (*type == MessageType::ChatSend && player_id) {
                handle_chat(*player_id, reader, net);
            } else if (*type == MessageType::VoteCast && player_id) {
                handle_vote(*player_id, reader, net);
            } else if (player_id &&
                       (*type == MessageType::VoiceFrame || *type == MessageType::VoiceMute)) {
                handle_voice(*player_id, *type, reader, net);
            }
            // Anything else from a client is ignored (and counted).
            break;
        }
    }
}

void ServerGame::handle_hello(std::uint32_t peer, eng::ByteReader& reader,
                              eng::IServerTransport& net) {
    RejectReason reason = RejectReason::VersionMismatch;
    const auto hello = read_client_hello(reader, &reason);
    if (!hello) {
        eng::log::warn("Peer {} rejected: {}", peer, reject_reason_name(reason));
        const auto reject = encode(ServerReject{reason});
        net.send(peer, reject, eng::NetChannel::Reliable, true);
        net.disconnect(peer);
        return;
    }
    if (find_player_by_peer(peer)) {
        return;  // duplicate hello; ignore
    }

    const auto profile = hello->secret.empty() ? std::string{} : eng::sha1_hex(hello->secret);
    if (has_profile(profile)) {
        net.send(peer, encode(ServerReject{RejectReason::ProfileInUse}), eng::NetChannel::Reliable,
                 true);
        net.disconnect(peer);
        return;
    }
    join_player(peer, hello->name, 0, net, profile, hello->player_class);
}

void ServerGame::resume_players(const ServerGame& previous, eng::IServerTransport& net) {
    // Clients discard snapshots older than their latest tick. Likewise,
    // resetting the input window rejects all subsequent commands past 64.
    tick_ = previous.tick_;
    sync_lifts(world_, markers_.traversal, tick_);
    const auto bot_count = [](const auto& roster) {
        return std::count_if(roster.begin(), roster.end(),
                             [](const auto& player) { return player && player->is_bot; });
    };
    const bool keep_sides =
        series_ && previous.series_ && bot_count(players_) == bot_count(previous.players_);
    for (const auto& player : previous.players_) {
        if (player && !player->is_bot)
            join_player(player->peer, player->name, player->last_processed_input, net,
                        player->profile, player->selected,
                        keep_sides ? std::optional{player->team} : std::nullopt);
    }
    if (recording_)
        begin_replay(false);
}

void ServerGame::send_identity(std::uint32_t peer, eng::IServerTransport& net) const {
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players_[i] && !players_[i]->is_bot && players_[i]->peer == peer) {
            net.send(peer,
                     encode(PlayerJoined{i, players_[i]->name, players_[i]->team, false, peer}),
                     eng::NetChannel::Reliable, true);
            return;
        }
    }
}

void ServerGame::join_player(std::uint32_t peer, const std::string& name, std::uint32_t sequence,
                             eng::IServerTransport& net, const std::string& profile,
                             const PlayerClass& choice, std::optional<Team> preserved_team) {
    const auto slot = next_slot(profile);
    if (slot == kNoPlayer) {
        const auto reject = encode(ServerReject{RejectReason::ServerFull});
        net.send(peer, reject, eng::NetChannel::Reliable, true);
        net.disconnect(peer);
        return;
    }

    Player player;
    player.peer = peer;
    player.last_processed_input = sequence;
    player.weapon_sequence = sequence;
    player.name = name;
    player.profile = profile;
    player.selected = choice;
    if (player.selected.primary >= arsenal_.size()) {
        player.selected.primary = kRifleSlot;
        player.selected.primary_parts = {};
    }
    const bool returning = held_[slot].saved != nullptr;
    if (returning) {
        if (coop_mode(mode())) {
            const auto left = held_[slot].saved->down.bleed_ticks;
            const auto elapsed = tick_ - held_[slot].since;
            if (left > elapsed)
                player.down.bleed_ticks = static_cast<std::uint16_t>(left - elapsed);
        }
        restore_player(player, held_[slot], slot);
    } else {
        if (mode() == MatchMode::Infected && party_started_)
            player.team = Team::B;
        else if (preserved_team)
            player.team = *preserved_team;
        else if (replay_sides_ ||
                 (stats_ && !free_for_all(mode()) && !coop_mode(mode()) && !party_mode(mode())))
            player.team = split_teams(net, slot, profile);
        else
            player.team = assign_team();
        const glm::vec3 spawn = pick_spawn(player.team);
        player.state.position = spawn;
        objectives_.state.rungs[slot] = 0;
        const bool waiting =
            mode() == MatchMode::Zombies && phase_ == MatchPhase::Playing && survival_.wave != 0;
        if (mode() == MatchMode::Zombies)
            reset_zombie_wallet(slot, waiting ? 0u : kZombieStartPoints);
        set_spawn_loadout(player, slot);
        party_join(player);
        if (mode() == MatchMode::Search && phase_ != MatchPhase::Warmup)
            prepare_search_player(player, false);
        // A new arrival watches a teammate until the next round starts.
        if (waiting || (round_mode(mode()) && phase_ != MatchPhase::Warmup &&
                        (round_.phase != RoundPhase::Buy || phase_ != MatchPhase::Playing))) {
            player.observing = true;
            player.alive = false;
            player.health.current = 0.0f;
        }
    }
    player.controller = std::make_unique<eng::CharacterController>(world_, player.state.position);
    players_[slot] = std::move(player);
    reset_aim(slot, !returning);
    track_entrants();

    eng::log::info("Player {} '{}' joined (peer {})", slot, name, peer);

    // Welcome the new player.
    ServerWelcome welcome;
    welcome.player_id = slot;
    welcome.server_tick = tick_;
    welcome.map = map_name_;
    welcome.mode = mode();
    welcome.rules = rules_;
    welcome.team = players_[slot]->team;
    net.send(peer, encode(welcome), eng::NetChannel::Reliable, true);
    send_leaderboard(peer, net);

    // Tell them about everyone already here, and everyone about them.
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players_[i] && i != slot) {
            net.send(peer,
                     encode(PlayerJoined{i, players_[i]->name, players_[i]->team,
                                         players_[i]->is_bot, players_[i]->peer}),
                     eng::NetChannel::Reliable, true);
        }
    }
    const auto joined = encode(PlayerJoined{slot, name, players_[slot]->team, false, peer});
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players_[i] && i != slot && !players_[i]->is_bot) {
            net.send(players_[i]->peer, joined, eng::NetChannel::Reliable, true);
        }
    }

    // Bring the newcomer up to date: match state, all scores, their weapon.
    send_profiles(slot, net);
    net.send(peer, encode(match_state()), eng::NetChannel::Reliable, true);
    if (phase_ == MatchPhase::Ended) {
        net.send(peer, encode(summary_), eng::NetChannel::Reliable, true);
        if (!series_)
            net.send(peer, encode(tally_), eng::NetChannel::Reliable, true);
    }
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (players_[i]) {
            net.send(peer,
                     encode(ScoreUpdateMsg{i, players_[i]->stats.kills, players_[i]->stats.deaths}),
                     eng::NetChannel::Reliable, true);
        }
    }
    if (mode() == MatchMode::Oitc && players_[slot]->stats.deaths)
        broadcast_reliable(
            encode(ScoreUpdateMsg{slot, players_[slot]->stats.kills, players_[slot]->stats.deaths}),
            net);
    send_weapon_status(*players_[slot], net);
    // Preserve the original burst tick. A late join sees only what remains.
    for (const auto& cloud : smoke_)
        net.send(peer,
                 encode(GrenadeExplodedMsg{0, kNoPlayer, cloud.position, GrenadeKind::Smoke,
                                           cloud.tick}),
                 eng::NetChannel::Reliable, true);
}

// Relays one player's chat to everyone, INCLUDING the sender -- seeing your
// own line appear is how you know it was delivered rather than dropped.
//
// Bots never reach here: they have no peer and no inbound messages at all.
void ServerGame::handle_chat(std::uint8_t sender, eng::ByteReader& reader,
                             eng::IServerTransport& net) {
    Player& player = *players_[sender];
    const auto message = read_chat_send(reader);
    if (!message) {
        if (++player.bad_messages > kMaxBadMessages) {
            eng::log::warn("Player {}: too many bad messages, kicking", sender);
            net.disconnect(player.peer);
        }
        return;
    }

    // Rate limit BEFORE sanitizing: the cost of a dropped message should not
    // depend on how long it was.
    if (player.has_chatted && tick_ - player.last_chat_tick < kChatCooldownTicks) {
        return;
    }

    // The client sanitizes too, for its own echo. This is the copy that
    // matters: the client is not the only thing that can send a ChatSend.
    const std::string text = sanitize_chat(message->text);
    if (text.empty()) {
        return;  // nothing printable survived; not worth a line in the log
    }
    player.has_chatted = true;
    player.last_chat_tick = tick_;

    eng::log::info("[chat] {}: {}", player.name, text);

    eng::ByteWriter writer;
    write(writer, ChatMessageMsg{sender, text});
    const std::vector<std::uint8_t> bytes{writer.data().begin(), writer.data().end()};
    for (std::size_t id = 0; id < players_.size(); ++id) {
        if (players_[id] && !players_[id]->is_bot) {
            net.send(players_[id]->peer, bytes, eng::NetChannel::Reliable, true);
        }
    }
}

void ServerGame::VoiceState::advance() {
    bytes = std::min(kBurst, bytes + kVoiceBytesPerTick);
    for (auto& ticks : active_ticks)
        if (ticks > 0)
            --ticks;
}

bool ServerGame::VoiceState::listen(std::uint8_t sender) {
    if (muted[sender])
        return false;
    // Keep a talker's place through a few missing frames. Only a new
    // voice needs a free slot, and each listener has their own mix.
    if (!active_ticks[sender] &&
        std::count_if(active_ticks.begin(), active_ticks.end(),
                      [](std::uint8_t ticks) { return ticks > 0; }) >= kMaxTalkers)
        return false;
    active_ticks[sender] = kVoiceHoldTicks;
    return true;
}

void ServerGame::handle_voice(std::uint8_t sender, MessageType type, eng::ByteReader& reader,
                              eng::IServerTransport& net) {
    auto& player = *players_[sender];
    if (player.is_bot)
        return;
    if (type == MessageType::VoiceMute) {
        if (const auto mute = read_voice_mute(reader)) {
            const auto id = mute->player_id;
            if (id != sender && players_[id] && !players_[id]->is_bot) {
                player.voice.muted.set(id, mute->muted);
                if (mute->muted)
                    player.voice.active_ticks[id] = 0;
            }
        } else if (++player.bad_messages > kMaxBadMessages) {
            net.disconnect(player.peer);
        }
        return;
    }

    // Include the type byte already consumed. A floor bounds packet rate
    // even for tiny payloads. Charge before allocating or fanning out.
    const auto cost = std::max(kVoiceMinCharge, reader.remaining() + 1);
    if (cost > player.voice.bytes)
        return;
    player.voice.bytes -= cost;
    auto frame = read_voice_frame(reader);
    if (!frame || frame->player_id != kNoPlayer) {
        if (++player.bad_messages > kMaxBadMessages)
            net.disconnect(player.peer);
        return;
    }
    frame->player_id = sender;
    eng::ByteWriter writer;
    write(writer, *frame);
    for (auto& listener : players_) {
        if (!listener || listener->is_bot || listener->peer == player.peer)
            continue;
        const bool teammate = !free_for_all(mode()) && player.team == listener->team;
        const bool nearby =
            glm::distance(player.state.position, listener->state.position) <= kVoiceRange;
        if ((teammate || nearby) && listener->voice.listen(sender))
            net.send(listener->peer, writer.data(), eng::NetChannel::Sequenced, false);
    }
}

void ServerGame::handle_input(Player& player, eng::ByteReader& reader, eng::IServerTransport& net) {
    if (++player.input_packets_this_second > kMaxInputPacketsPerSecond) {
        eng::log::warn("Player '{}': input rate limit exceeded, kicking", player.name);
        net.disconnect(player.peer);
        return;
    }

    const auto packet = read_input_packet(reader);
    if (!packet) {
        if (++player.bad_messages > kMaxBadMessages) {
            eng::log::warn("Player '{}': too many malformed inputs, kicking", player.name);
            net.disconnect(player.peer);
        }
        return;
    }

    // Reject inputs absurdly far ahead of what we've processed.
    if (packet->newest_sequence > player.last_processed_input + kMaxInputAhead) {
        return;
    }

    if (packet->newest_sequence > player.last_processed_input)
        player.snapshots.acknowledge(packet->newest_sequence, packet->snapshot_ack);

    for (const InputCommand& command : packet->commands) {
        if (command.sequence > player.last_processed_input &&
            !player.pending.contains(command.sequence)) {
            player.pending.emplace(command.sequence, command);
        }
    }

    // Newest claimed view tick for lag compensation (monotonic; clamped
    // again into the legal rewind window at fire time).
    if (packet->view_tick > player.view_tick) {
        player.view_tick = packet->view_tick;
        // The rendered snapshot travelled out and this packet travelled
        // back. This also sees WS/RTC delay and --fake-latency, which
        // sits outside ENet. Sample only advancing timestamps, never grow
        // the estimate during silence, and bound it at use.
        if (packet->view_tick <= tick_) {
            const double age = static_cast<double>(tick_ - packet->view_tick);
            player.input_rtt_seconds =
                static_cast<float>(std::max(0.0, age - kInterpolationDelayTicks) / kTickRate);
        }
    }
}

bool ServerGame::set_bot_count(std::size_t count, eng::IServerTransport& net) {
    if (mode() == MatchMode::Survival ||
        (mode() == MatchMode::Zombies &&
         (!zombie_teammates_ || count > kMaxZombieBots || survival_.wave)))
        return false;  // Set the team before the run, never during a round.
    std::size_t bots = 0;
    for (const auto& p : players_)
        if (p && p->is_bot)
            ++bots;
    if (count > kMaxPlayers || player_count() + reservation_count() - bots + count > roster_limit())
        return false;
    for (std::uint8_t i = kMaxPlayers; i > 0 && bots > count; --i) {
        const auto slot = static_cast<std::uint8_t>(i - 1);
        if (players_[slot] && players_[slot]->is_bot) {
            record_event({tick_,
                          {eng::NetEvent::Type::Disconnected, slot, eng::NetChannel::Reliable, {}},
                          "-"});
            drop_player(slot, net);
            --bots;
        }
    }
    while (bots < count) {
        const auto slot = next_slot();
        if (slot == kNoPlayer || !add_bot("bot" + std::to_string(bots + 1)))
            return false;
        const auto& bot = *players_[slot];
        broadcast_reliable(encode(PlayerJoined{slot, bot.name, bot.team, true}), net);
        if (mode() == MatchMode::Oitc && bot.observing)
            broadcast_reliable(encode(ScoreUpdateMsg{slot, 0, bot.stats.deaths}), net);
        ++bots;
    }
    return true;
}

bool ServerGame::add_bot(std::string name) {
    if (mode() == MatchMode::Zombies &&
        (!zombie_teammates_ || survival_.wave ||
         std::count_if(players_.begin(), players_.end(),
                       [](const auto& p) { return p && p->is_bot; }) >= kMaxZombieBots))
        return false;
    const auto slot = next_slot();
    if (slot == kNoPlayer) {
        eng::log::warn("Cannot add bot '{}': server full", name);
        return false;
    }

    Player player;
    player.peer = 0;  // never used: send() is skipped for bots
    player.is_bot = true;
    player.selected = mode() == MatchMode::Zombies ? PlayerClass{} : bot_class(slot);
    if (mode() == MatchMode::Zombies)
        reset_zombie_wallet(slot, kZombieStartPoints);
    if (bot_config_.weapon_slot) {
        // A test pin replaces the matching class slot, never the knife.
        const auto pinned = *bot_config_.weapon_slot;
        if (pinned == kPistolSlot || pinned == kRocketSlot) {
            player.selected.secondary = pinned;
            player.selected.secondary_parts = {};
        } else if (pinned < kMaxWeapons && pinned != kKnifeSlot) {
            player.selected.primary = pinned;
            player.selected.primary_parts = {};
        }
    }
    if (player.selected.primary >= arsenal_.size()) {
        player.selected.primary = kRifleSlot;
        player.selected.primary_parts = {};
    }
    player.name = std::move(name);
    player.team = assign_team();
    const glm::vec3 spawn = pick_spawn(player.team);
    player.state.position = spawn;
    player.controller = std::make_unique<eng::CharacterController>(world_, spawn);
    objectives_.state.rungs[slot] = 0;
    set_spawn_loadout(player, slot);
    party_join(player);
    if (mode() == MatchMode::Search && phase_ != MatchPhase::Warmup)
        prepare_search_player(player, false);
    if (round_mode(mode()) && phase_ != MatchPhase::Warmup &&
        (round_.phase != RoundPhase::Buy || phase_ != MatchPhase::Playing)) {
        player.observing = true;
        player.alive = false;
        player.health.current = 0.0f;
    }
    players_[slot] = std::move(player);
    reset_aim(slot, true);
    if (recording_)
        record_event({tick_, {}, players_[slot]->name});

    eng::log::info("Bot {} '{}' added", slot, players_[slot]->name);
    return true;
}

void ServerGame::drop_player(std::uint8_t player_id, eng::IServerTransport& net) {
    // A match lasts five minutes and a session can end at any point in one,
    // so waiting for match end to persist would drop most of what happened.
    if (phase_ == MatchPhase::Playing && stats_ && players_[player_id] &&
        !players_[player_id]->is_bot) {
        save_stats();
    } else if (cosmetic_store_ && players_[player_id]->cosmetic_dirty) {
        // Also persist choices made during warmup or in a private room.
        cosmetic_store_->save();
    }
    if (auto dropped = objectives_.drop(player_id, players_[player_id]->state.position)) {
        balance_objective(*dropped);
        broadcast_reliable(encode(*dropped), net);
    }
    if (round_.carrier == player_id) {
        if (round_.phase == RoundPhase::Live)
            balance_objective("bomb_dropped", player_id, players_[player_id]->team, round_.number);
        round_.carrier = kNoPlayer;
        round_.bomb = players_[player_id]->state.position;
    }
    if (round_.actor == player_id) {
        round_.actor = kNoPlayer;
        round_.progress = 0;
    }
    strikes_[player_id].reset();
    sentries_[player_id].reset();
    // A new connection in this slot cannot inherit an old thrower's kill.
    for (auto& g : grenades_)
        if (g.thrower == player_id)
            g.thrower = kNoPlayer;
    // Keep a paid trap running, but a replacement cannot inherit its kills.
    for (auto& trap : economy_.traps)
        if (trap.buyer == player_id)
            trap.buyer = kNoPlayer;
    // A replacement in the same slot cannot own an earlier player's shot.
    std::erase_if(rockets_,
                  [player_id](const auto& rocket) { return rocket.view.shooter == player_id; });
    check_aim(player_id);
    const auto vote = players_[player_id]->vote;
    forget_visibility(player_id);
    highlight_.forget(player_id);
    auto& departing = *players_[player_id];
    if (phase_ == MatchPhase::Playing && !departing.profile.empty() && departing.allow_resume) {
        departing.controller.reset();
        held_[player_id] = {std::make_unique<Player>(std::move(departing)), tick_, round_.number};
    } else {
        balance_depart(player_id);
        forfeit(player_id);
        reset_zombie_wallet(player_id, 0);
    }
    players_[player_id].reset();
    if (phase_ == MatchPhase::Warmup && (stats_ || replay_sides_) && !free_for_all(mode()) &&
        !coop_mode(mode()) && !party_mode(mode()))
        split_teams(net);
    for (auto& slot : players_) {
        if (slot) {
            slot->assists.forget(player_id);
            slot->voice.muted.reset(player_id);
            slot->voice.active_ticks[player_id] = 0;
        }
    }
    if (vote) {
        --tally_.choices[*vote].votes;
        broadcast_reliable(encode(tally_), net);
    }
    const auto left = encode(PlayerLeft{player_id});
    for (const auto& player : players_) {
        if (player && !player->is_bot) {
            net.send(player->peer, left, eng::NetChannel::Reliable, true);
        }
    }
}

void ServerGame::tick(eng::IServerTransport& net) {
    if (pause_ticks_) {
        paused_step(net);
        return;
    }
    ++tick_;
    // Bot sight, bullets and explosions see the deck even with no riders.
    sync_lifts(world_, markers_.traversal, tick_);
    expire_reservations();
    if (!std::exchange(replay_first_tick_, false))
        update_match(net);
    balance_tick();
    std::erase_if(smoke_,
                  [this](const SmokeCloud& cloud) { return tick_ - cloud.tick >= kSmokeTicks; });
    if (party_mode(mode()) && phase_ == MatchPhase::Playing && !party_started_)
        start_party(net);
    const bool search = mode() == MatchMode::Search && phase_ != MatchPhase::Warmup;
    const bool duel = mode() == MatchMode::Duel && phase_ != MatchPhase::Warmup;
    const bool survival = mode() == MatchMode::Survival && phase_ != MatchPhase::Warmup;
    const bool zombies = mode() == MatchMode::Zombies && phase_ != MatchPhase::Warmup;
    const bool shopping =
        (search && round_.phase == RoundPhase::Buy) || (survival && survival_.break_ticks > 0);
    // A duel freezes like a Search buy phase, but there is no shop.
    const bool frozen = shopping || (search && round_.phase == RoundPhase::Result) ||
                        (duel && phase_ == MatchPhase::Playing &&
                         (round_.phase == RoundPhase::Buy || round_.phase == RoundPhase::Result)) ||
                        (phase_ == MatchPhase::Playing && party_mode(mode()) && !party_started_);
    for (auto& slot : players_) {
        if (!slot)
            continue;
        if (!slot->is_bot) {
            slot->voice.advance();
            if (slot->blind_ticks > 0)
                --slot->blind_ticks;
        }
        slot->damaged = false;
        if (phase_ == MatchPhase::Playing && slot->alive) {
            ++slot->life_ticks;
            slot->stats.longest_ticks = std::max(slot->stats.longest_ticks, slot->life_ticks);
        }
    }
    // Zombies has no streak rewards: kills of zombies are not kills of players.
    if (phase_ == MatchPhase::Playing && !frozen && mode() != MatchMode::GunGame &&
        mode() != MatchMode::Duel && mode() != MatchMode::Zombies && !party_mode(mode()))
        step_rewards(net);

    std::uint32_t toggled_doors = 0;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id]) {
            continue;
        }
        Player& player = *players_[id];

        // A bot's command is synthesized; a human's is consumed from the
        // network queue. That is the ONLY difference -- everything below runs
        // identically for both, so bots exercise the real movement, combat,
        // scoring and recording code rather than a parallel imitation of it.
        InputCommand command = player.last_command;
        if (player.is_bot && mode() == MatchMode::Zombies) {
            command = zombie_bot_command(id);
            command.sequence = ++player.last_processed_input;
            if (player.blind_ticks)
                --player.blind_ticks;
        } else if (player.is_bot) {
            auto config = bot_personality(
                player.invader ? bot_config_for(player.invader->skill) : bot_config_, id);
            if (player.invader) {
                config.weapon_slot = player.loadout.slot;
                config.grenade_chance_per_second = 0.0f;
            }
            BotSenses senses = sense_for_bot(id, config);
            if (player.blind_ticks != 0)
                --player.blind_ticks;
            // The route (M58): toward the enemy the senses picked, or nowhere
            // in particular. A dead bot is going nowhere, and planning from
            // where its body lies would only be dropped on respawn.
            if (player.alive && senses.blind_ticks == 0) {
                const auto chase = pursuit_goal(player.bot_state, senses, config);
                if (player.memory.cover) {
                    // The cover scan verified this short segment is walkable.
                    // Going directly also drops any stale attacking waypoint.
                    player.bot_state.route = {};
                    senses.has_waypoint = true;
                    senses.waypoint = *player.memory.cover;
                } else if (const auto waypoint = navigate(
                               player.bot_state, nav_, player.state.position, chase, config,
                               kTickSeconds, hash_combine(tick_, id), teammate_paths(id), move_)) {
                    senses.has_waypoint = true;
                    senses.waypoint = *waypoint;
                }
            }
            const auto reward = next_reward(player.streak);
            senses.use_reward = tick_ % 30 == 0 && reward != Reward::None &&
                                (reward != Reward::Airstrike || senses.target_visible);
            senses.mark_strike = senses.use_reward && reward == Reward::Airstrike;
            command = decide(player.bot_state, senses, config, kTickSeconds,
                             hash_combine(tick_, id), move_);
            command.sequence = ++player.last_processed_input;
        } else {
            // Consume exactly one input per tick, in order. When starved
            // (loss or jitter), reuse the last command briefly, then
            // fast-forward. Inputs are consumed even while dead so sequence
            // acks keep flowing.
            const auto next = player.pending.find(player.last_processed_input + 1);
            if (next != player.pending.end()) {
                command = next->second;
                player.pending.erase(next);
                player.last_processed_input = command.sequence;
                player.starved_ticks = 0;
            } else if (!player.pending.empty() && ++player.starved_ticks >= kStarvationJumpTicks) {
                const auto first = player.pending.begin();
                command = first->second;
                player.last_processed_input = first->first;
                player.pending.erase(first);
                player.starved_ticks = 0;
            }
        }
        if (search || duel || survival || zombies) {
            // Allow ordinary packet jitter, but a single sample cannot
            // keep planting or defusing after input stops arriving.
            if (command.sequence != player.last_command.sequence) {
                player.last_input_tick = tick_;
            } else if (tick_ - player.last_input_tick >= kStarvationJumpTicks) {
                set_button(command, Button::Use, false);
            }
            if (shopping && player.alive && phase_ == MatchPhase::Playing &&
                buy_item(command) != BuyItem::None &&
                buy_item(command) != buy_item(player.last_command)) {
                purchase(player, buy_item(command), net);
            }
            if (frozen) {
                // Preserve the request edge but zero all simulation inputs.
                const auto item = buy_item(command);
                command.buttons = 0;
                set_buy_item(command, item);
                command.weapon_slot = player.loadout.slot;
            }
        }
        // Sanitize before recording, movement and shooting. A forged LMG
        // switch must not change speed or select an unowned weapon.
        if (!owns_weapon(player.wallet.owned, command.weapon_slot))
            command.weapon_slot = player.loadout.slot;
        const bool activate =
            has_button(command, Button::Streak) && !has_button(player.last_command, Button::Streak);
        const bool tactical = has_button(command, Button::Tactical) &&
                              !has_button(player.last_command, Button::Tactical);
        player.use_pressed =
            has_button(command, Button::Use) && !has_button(player.last_command, Button::Use);
        player.last_command = command;
        player.view_yaw = command.yaw;
        player.view_pitch = command.pitch;

        if (!player.alive) {
            if (search || duel || survival || zombies || phase_ != MatchPhase::Playing ||
                (mode() == MatchMode::Oitc && !lives_left(player.stats.deaths)))
                continue;
            player.respawn_remaining -= kTickSeconds;
            if (player.respawn_remaining <= 0.0f) {
                respawn_player(id, net);
            }
            continue;
        }

        if (player.use_pressed && !frozen && phase_ != MatchPhase::Ended)
            use_door(id, command, toggled_doors);
        const auto before = player.state.position;
        const auto traversal =
            advance_player(player.state, command, kTickSeconds, *player.controller, world_, move_,
                           markers_.traversal, tick_);
        if (traversal.launched && player.is_bot)
            player.bot_state.pad_flight = true;
        if (traversal.exit_yaw) {
            // The input recorder above needs the incoming angle. Combat
            // and a starved input on the next tick use the exit angle.
            reset_aim(id, false);
            player.view_yaw = command.yaw = player.last_command.yaw = *traversal.exit_yaw;
            if (player.is_bot)
                player.bot_state.aim_yaw = command.yaw;
        }
        if (traversal.launched || traversal.exit_yaw) {
            eng::log::debug("Traversal: player {} used {} at tick {}", id,
                            traversal.launched ? "jump pad" : "teleporter", tick_);
        }
        bot_step(id, before);
        player.history.push(tick_, player.state.position, player.state.crouching);
        // At the snapshot rate, not the tick rate: 60 Hz would triple the
        // message for motion nobody can see at playback speed.
        if (tick_ % kKillCamTickStride == 0) {
            player.trail.push(
                ViewSample{player.state.position, player.view_yaw, player.view_pitch});
        }

        // Fell out of the world: counts as an environment death.
        if (phase_ != MatchPhase::Ended &&
            player.state.position.y < markers_.objectives.kill_height) {
            kill_player(id, kNoPlayer, net);
            continue;
        }

        // Weapon: entirely authoritative. Fire rate, ammo, and reload come
        // from the deterministic shared state machine; a cheating client
        // holding Fire every tick still fires at exactly the configured RPM.
        if (phase_ != MatchPhase::Ended && !frozen) {
            const bool armed = owns_weapon(player.wallet.owned, command.weapon_slot);
            const bool fire_held = armed && has_button(command, Button::Fire);
            const bool reload = has_button(command, Button::Reload);
            // The server runs the SAME sights transition the client predicts,
            // from the same button and the same sprint state, because the
            // cone it rolls below depends on it. Trusting a client-reported
            // aim flag would be trusting a client-reported spread.
            if (rules_.killstreaks && phase_ == MatchPhase::Playing && activate &&
                mode() != MatchMode::GunGame && mode() != MatchMode::Zombies && !party_mode(mode()))
                activate_reward(id, command);
            if (rules_.grenades && tactical && !player.cooking && !wants_grenade(command) &&
                player.wallet.tactical != GrenadeKind::Frag) {
                const auto kind = std::exchange(player.wallet.tactical, GrenadeKind::Frag);
                throw_grenade(id, kind, grenade_fuse(kind));
                send_weapon_status(player, net);
            }
            if (rules_.grenades)
                update_grenade_button(id, command, net);
            const bool secondary = wants_secondary(command, player.arsenal.at(command.weapon_slot),
                                                   player.state.sprinting, armed);
            const auto before_kick = player.loadout.recoil;
            const bool reviewing = phase_ == MatchPhase::Playing && !replaying_;
            auto sample = reviewing ? aim_sample(id, command, fire_held) : AimSample{};
            const WeaponTickResult shot =
                update_loadout(player.loadout, player.arsenal, command.weapon_slot, fire_held,
                               reload, kTickSeconds, secondary, player.state.crouching);
            player.weapon_sequence = command.sequence;
            if (shot.fired) {
                if (player.arsenal.at(player.loadout.slot).rocket)
                    launch(id, command, net);
                else
                    fire_hitscan(id, command, shot.stab, sample, net);
            }
            if (reviewing) {
                const auto& gun = player.arsenal.at(player.loadout.slot);
                sample.fired = shot.fired && !gun.melee && !gun.rocket;
                if (gun.melee || gun.rocket)
                    sample.trigger = sample.hit = sample.head = false;
                aim_[id].sample(sample);
                player.kick_yaw = sample.fired ? player.loadout.recoil.yaw - before_kick.yaw : 0;
                player.kick_pitch =
                    sample.fired ? player.loadout.recoil.pitch - before_kick.pitch : 0;
            }
            if (shot.fired || shot.reload_started || shot.reload_finished || shot.switched) {
                send_weapon_status(player, net);
            }
        }
    }

    if (phase_ != MatchPhase::Ended && !frozen) {
        step_grenades(net);
        step_rockets(net);
    }

    if (phase_ == MatchPhase::Warmup) {
        // Resolve all damage before reviving anyone. A single blast must
        // never hit both the old and new life.
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            if (players_[id] && !players_[id]->alive)
                respawn_player(id, net);
    } else if (phase_ == MatchPhase::Playing) {
        sample_highlight();
        if (search)
            step_search(net);
        else if (duel)
            step_duel(net);
        else if (survival)
            step_survival(net);
        else if (zombies)
            step_zombies(net);
        else if (party_mode(mode()))
            step_party(net);
        else
            step_pickups(net);
        step_objectives(net);
        if (phase_ == MatchPhase::Playing)
            highlight_.finish_tick(tick_);
    }

    // Reset per-second rate counters.
    if (tick_ % 60 == 0) {
        for (auto& slot : players_) {
            if (slot) {
                slot->input_packets_this_second = 0;
            }
        }
    }

    if (!replaying_ && tick_ % kSnapshotDivisor == 0) {
        send_snapshots(net);
    }
    if (!replaying_ && phase_ == MatchPhase::Playing && tick_ % 60 == 0) {
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            check_aim(id);
    }
    if (recording_ || replaying_)
        finish_replay_tick();
    if (!reviewed_ && phase_ == MatchPhase::Ended)
        flush_review();
}

Contestants ServerGame::contestants() const {
    Contestants active{};
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (players_[id]) {
            const auto& p = *players_[id];
            active[id] = {p.team, p.state.position, p.alive};
        }
    }
    return active;
}

void ServerGame::activate_reward(std::uint8_t id, const InputCommand& command) {
    auto& player = *players_[id];
    const auto reward = next_reward(player.streak);
    const float yaw = shortest_angle_delta(0.0f, command.yaw + player.loadout.recoil.yaw);
    const auto eye = player.state.position + glm::vec3{0, eye_height_for(player.state), 0};
    switch (reward) {
        case Reward::None:
            return;
        case Reward::Uav:
            break;
        case Reward::Airstrike:
            if (strikes_[id])
                return;
            strikes_[id] = StrikeView{
                id,
                mark_strike(
                    world_, eye, yaw,
                    std::clamp(command.pitch + player.loadout.recoil.pitch, -1.5533f, 1.5533f)),
                yaw, 120};
            break;
        case Reward::Sentry: {
            if (sentries_[id] || !player.state.on_ground)
                return;
            const auto position = place_sentry(world_, player.state.position, yaw);
            if (!position)
                return;
            for (const auto& existing : sentries_) {
                if (existing &&
                    glm::distance(existing->view.position, *position) < 2.0f * kSentryRadius)
                    return;
            }
            sentries_[id] = Sentry{{id, *position, yaw, 1800, 100}, player.team};
            break;
        }
    }
    consume_reward(player.streak, reward);
}

void ServerGame::damage_sentry(std::uint8_t owner, float amount) {
    auto& sentry = sentries_[owner];
    if (amount >= sentry->view.health) {
        sentry.reset();
    } else {
        sentry->view.health = static_cast<std::uint8_t>(sentry->view.health - std::ceil(amount));
        if (sentry->view.health == 0)
            sentry.reset();
    }
}

void ServerGame::step_rewards(eng::IServerTransport& net) {
    // Slot order resolves simultaneous damage. A fired strike survives its
    // owner, but never the owner's disconnect or a map change.
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        auto& p = *players_[id];
        if (p.streak.uav_ticks > 0)
            --p.streak.uav_ticks;
        auto& strike = strikes_[id];
        if (strike && --strike->ticks == 0) {
            for (const glm::vec3& position : strike_blasts(*strike)) {
                GrenadeState blast;
                blast.id = next_grenade_id_++;
                blast.thrower = id;
                blast.team = p.team;
                blast.position = position;
                detonate(blast, net, KillSource::Airstrike);
            }
            strike.reset();
        }
        auto& sentry = sentries_[id];
        if (!sentry)
            continue;
        if (--sentry->view.ticks == 0) {
            sentry.reset();
            continue;
        }
        if (const auto target =
                step_sentry(*sentry, contestants(), mode(), world_, smoke_, tick_)) {
            damage_player(*target, id, 15.0f, HitZone::Torso, net, KillSource::Sentry);
        }
    }
}

void ServerGame::step_pickups(eng::IServerTransport& net) {
    // Resolve all touches after combat. A full player does not consume an
    // item, so another player touching it on this tick can still use it.
    for (std::size_t i = 0; i < markers_.pickups.size(); ++i) {
        auto& timer = pickup_ticks_[i];
        if (timer > 0 && --timer > 0)
            continue;
        const auto& item = markers_.pickups[i];
        for (auto& slot : players_) {
            if (!slot || !slot->alive || glm::distance(slot->state.position, item.position) > 1.1f)
                continue;
            if (collect_pickup(item.kind, slot->health, slot->loadout, slot->arsenal)) {
                timer = item.respawn_ticks;
                if (item.kind == PickupKind::Ammo)
                    send_weapon_status(*slot, net);
                break;
            }
        }
    }
}

// Search follows the lowest living ally id, matching spectate_teammate.
// A late joiner with nobody left to watch is a spectator. Other dead
// players keep their own viewpoint and still receive the separate killcam.
std::uint8_t ServerGame::viewpoint(std::uint8_t recipient) const {
    const auto& player = *players_[recipient];
    if ((round_mode(mode()) || coop_mode(mode())) && !player.alive) {
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (players_[id] && players_[id]->alive && players_[id]->team == player.team)
                return id;
        }
        if (player.observing)
            return kNoPlayer;
    }
    return recipient;
}

void ServerGame::forget_visibility(std::uint8_t id) {
    // Neither a reused slot nor a respawn across the map gets the
    // previous occupant's half second of visibility in either direction.
    for (auto& player : players_) {
        if (player) {
            player->last_visible[id].reset();
            player->visible_since[id] = 0;
            player->replicated.reset(id);
        }
    }
    reset_aim(id, false);
    players_[id]->last_visible = {};
    players_[id]->replicated.reset();
}

void ServerGame::send_snapshots(eng::IServerTransport& net) {
    // Grenades ride the snapshot CADENCE but not the snapshot itself: a
    // snapshot is per-player state the client reconciles its own prediction
    // against, and a grenade belongs to nobody. Same channel and same rate,
    // separate message, so neither has to grow a variable-length list of the
    // other's business.
    //
    // Sent even when empty is deliberately NOT done -- a client that hears
    // nothing keeps drawing the last positions for at most one interval, and
    // an explosion message removes them anyway.
    if (!grenades_.empty()) {
        GrenadeStateMsg live;
        live.grenades.reserve(grenades_.size());
        for (const GrenadeState& g : grenades_) {
            live.grenades.push_back({g.id, g.thrower, g.position, g.kind});
        }
        const auto bytes = encode(live);
        if (watchable_)
            observer_grenades_ = bytes;
        for (const auto& slot : players_) {
            if (slot && !slot->is_bot) {
                net.send(slot->peer, bytes, eng::NetChannel::Sequenced, false);
            }
        }
    }

    // Build the pose for each occupied slot once. The packet itself
    // contains only the rows selected for the recipient's viewpoint.
    std::array<SnapshotPlayer, kMaxPlayers> poses{};
    std::array<std::uint16_t, 2> team_uav{};
    for (std::uint8_t i = 0; i < kMaxPlayers; ++i) {
        if (!players_[i]) {
            continue;
        }
        const Player& p = *players_[i];
        auto& radar = team_uav[static_cast<std::size_t>(p.team)];
        radar = std::max(radar, p.streak.uav_ticks);
        auto& sp = poses[i];
        sp.player_id = i;
        sp.position = p.state.position;
        sp.velocity = p.state.velocity;
        sp.tech = p.state.tech;
        sp.health = static_cast<std::uint8_t>(std::ceil(p.health.current));
        sp.armor = static_cast<std::uint8_t>(std::ceil(p.health.armor));
        sp.yaw = p.view_yaw;
        sp.pitch = p.view_pitch;
        sp.flags = p.pose_flags();
        sp.light_step = p.perk == Perk::LightStep;
        sp.slot = p.loadout.slot;
        sp.parts = attachments_for(p.active_class, sp.slot);
    }

    if (watchable_) {
        Snapshot all;
        all.server_tick = tick_;
        all.broken = cover_.broken;
        all.open_doors = open_doors_;
        all.objectives = objectives_.state;
        if (!party_mode(mode()) && mode() != MatchMode::Zombies)
            all.pickup_ticks = pickup_ticks_;
        // The spectator has no private loadout. Keep its placeholder valid
        // under the same rules the receiving client uses for player snapshots.
        if (rules_.weapons != 0xff)
            all.owned = rules_.weapons;
        if (mode() == MatchMode::Duel || mode() == MatchMode::GunGame ||
            mode() == MatchMode::Oitc) {
            all.perk = Perk::None;
            if (mode() == MatchMode::Oitc)
                all.owned = kChamberWeapons;
            else if (mode() == MatchMode::GunGame)
                all.owned = 1u << kGunLadder.front();
            else
                all.owned = static_cast<std::uint8_t>(
                    duel_owned(duel_weapon(round_.number, rules_.weapons)) & rules_.weapons);
        }
        all.round = round_;
        if (coop_mode(mode()))
            all.survival = survival_view(std::bitset<kMaxPlayers>{}.set());
        if (mode() == MatchMode::Zombies) {
            all.zombies = zombie_views(kNoPlayer);
            all.economy = economy_;
            all.acid = acid();
            all.boss = boss();
        }
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!players_[id])
                continue;
            all.players.push_back(poses[id]);
            all.objectives.objective_counts[id] = players_[id]->stats.objectives;
        }
        for (const auto& rocket : rockets_)
            all.rockets.push_back(rocket.view);
        for (const auto& strike : strikes_)
            if (strike)
                all.strikes.push_back(*strike);
        for (const auto& sentry : sentries_)
            if (sentry)
                all.sentries.push_back(sentry->view);
        observer_snapshot_ = encode(all);
    }

    last_snapshot_rays_ = 0;
    std::bitset<kMaxPlayers> computed;
    for (std::uint8_t recipient = 0; recipient < kMaxPlayers; ++recipient) {
        auto& slot = players_[recipient];
        if (!slot || slot->is_bot) {
            continue;  // nothing to send a snapshot to
        }
        const auto source = viewpoint(recipient);
        const auto uav = free_for_all(mode()) ? slot->streak.uav_ticks
                                              : team_uav[static_cast<std::size_t>(slot->team)];
        // A watcher uses the exact same visibility mask, even if they
        // have a higher round-trip time or arrived after the last sighting.
        if (source == kNoPlayer) {
            slot->replicated.set();
        } else {
            auto& viewer = *players_[source];
            if (!computed.test(source)) {
                computed.set(source);
                viewer.replicated.reset();
                const float measured = static_cast<float>(net.rtt_ms(viewer.peer)) / 1000.0f;
                // The input timestamp is untrusted. Limit its contribution
                // to 150 ms of one-way prediction regardless of the claim.
                const float rtt = std::min(0.30f, std::max(measured, viewer.input_rtt_seconds));
                for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
                    if (!players_[id])
                        continue;
                    if (id == source ||
                        (!free_for_all(mode()) && players_[id]->team == viewer.team)) {
                        viewer.replicated.set(id);
                        continue;
                    }
                    const VisibilityQuery query{poses[source], poses[id], tick_, rtt,
                                                false,         uav > 0,   false};
                    auto& last = viewer.last_visible[id];
                    // Only a fresh reason to send can renew the hold.
                    if (should_replicate(query, world_, smoke_, last_snapshot_rays_, move_)) {
                        last = tick_;
                        if (!viewer.visible_since[id])
                            viewer.visible_since[id] = tick_ + 1;  // First possible response.
                    } else {
                        viewer.visible_since[id] = 0;
                    }
                    if (recently_visible(tick_, last))
                        viewer.replicated.set(id);
                }
            }
            slot->replicated = viewer.replicated;
        }
        Snapshot snapshot;
        snapshot.server_tick = tick_;
        snapshot.broken = cover_.broken;
        snapshot.open_doors = open_doors_;
        snapshot.last_processed_input = slot->last_processed_input;
        snapshot.players.reserve(kMaxPlayers);
        int enemies = 0;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!players_[id] || !slot->replicated.test(id))
                continue;
            snapshot.players.push_back(poses[id]);
            if (id != recipient && (free_for_all(mode()) || players_[id]->team != slot->team))
                ++enemies;
        }
        if (tick_ % 300 == 0)
            eng::log::info("Visibility: player {} sent {} enemies", recipient, enemies);
        snapshot.objectives = objectives_.state;
        if (coop_mode(mode())) {
            auto& view = snapshot.survival;
            view = survival_view(slot->replicated);
            // A watcher borrows a viewpoint, never its owner's Use progress.
            if (slot->alive && phase_ == MatchPhase::Playing) {
                for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
                    if (view.revive_ticks[id] && players_[id]->down.reviver == recipient) {
                        view.reviving = id;
                        break;
                    }
                }
                // Another player can finish the last board later in this tick.
                if (mode() == MatchMode::Zombies && view.reviving == kNoPlayer &&
                    slot->repair_ticks && slot->repairing &&
                    *slot->repairing < economy_.boards.size() &&
                    economy_.boards[*slot->repairing] < kWindowBoards) {
                    view.repair_window = static_cast<std::uint8_t>(*slot->repairing);
                    view.repair_ticks = slot->repair_ticks;
                }
            }
        }
        if (mode() == MatchMode::Zombies) {
            snapshot.zombies = zombie_views(source);
            snapshot.economy = economy_;
            snapshot.acid = acid();
            snapshot.boss = boss();
        }
        if (mode() == MatchMode::KillConfirmed || mode() == MatchMode::Hardpoint ||
            coop_mode(mode())) {
            for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
                if (players_[id])
                    snapshot.objectives.objective_counts[id] = players_[id]->stats.objectives;
            }
        }
        // Zombies has no pickups, so it sends no timers to draw them by.
        if (!party_mode(mode()) && mode() != MatchMode::Zombies)
            snapshot.pickup_ticks = pickup_ticks_;
        snapshot.round = round_;
        // Objective markers also contain positions. Do not let a carrier
        // bypass the filter via the copy of their pose in objective state.
        for (auto& flag : snapshot.objectives.flags)
            if (flag.carrier < kMaxPlayers && !slot->replicated.test(flag.carrier))
                flag.position = {};
        if (snapshot.round.carrier < kMaxPlayers && !slot->replicated.test(snapshot.round.carrier))
            snapshot.round.bomb = {};
        snapshot.money = slot->wallet.money;
        snapshot.owned = slot->wallet.owned;
        snapshot.perk = slot->perk;
        snapshot.active_class = slot->active_class;
        for (const auto& rocket : rockets_)
            snapshot.rockets.push_back(rocket.view);
        snapshot.streak = slot->streak.kills;
        snapshot.rewards = slot->streak.rewards;
        snapshot.uav_ticks = uav;
        for (const auto& strike : strikes_)
            if (strike)
                snapshot.strikes.push_back(*strike);
        for (const auto& sentry : sentries_)
            if (sentry)
                snapshot.sentries.push_back(sentry->view);
        // Histories are private, after visibility and carrier filtering.
        // Never take a baseline from another viewer or the global pose list.
        eng::ByteWriter writer;
        write_snapshot(writer, snapshot, recipient,
                       pause_ticks_ ? nullptr : slot->snapshots.baseline());
        net.send(slot->peer, writer.data(), eng::NetChannel::Sequenced, false);
        if (!pause_ticks_)
            slot->snapshots.remember(std::move(snapshot));
    }
    if (tick_ % 300 == 0)
        eng::log::info("Visibility: {} rays in snapshot tick {}", last_snapshot_rays_, tick_);
}

// --- combat -----------------------------------------------------------------

void ServerGame::broadcast_reliable(const std::vector<std::uint8_t>& data,
                                    eng::IServerTransport& net) {
    observe(data);
    if (recording_ || replaying_)
        record_broadcast(data);
    if (replaying_) {
        // One neutral loopback observer for every actor, including bots.
        net.broadcast(data, eng::NetChannel::Reliable, true);
        return;
    }
    for (const auto& player : players_) {
        if (player && !player->is_bot) {
            net.send(player->peer, data, eng::NetChannel::Reliable, true);
        }
    }
}

void ServerGame::send_fire_event(const FireEventMsg& event, eng::IServerTransport& net) {
    const auto& weapon = players_[event.shooter]->arsenal.at(event.slot);
    const bool quiet = weapon.suppressed;
    last_gunshot_bots_ =
        weapon.melee ? 0
                     : bot_noise(event.shooter, quiet ? kSuppressedRange : kGunshotRange, quiet);
    const auto bytes = encode(event);
    // The replay checksum always includes the physical shot, once. A
    // delayed public feed has no listener, so it gets no suppressed shots.
    if (recording_ || replaying_)
        record_broadcast(bytes);
    if (replaying_) {
        net.broadcast(bytes, eng::NetChannel::Reliable, true);
        return;
    }
    if (!quiet)
        observe(bytes);

    std::uint16_t humans = 0;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& player = players_[id];
        if (!player || player->is_bot)
            continue;
        if (quiet && id != event.shooter) {
            const auto viewer = viewpoint(id);
            if (viewer == kNoPlayer)
                continue;
            const auto& state = players_[viewer]->state;
            const auto ear = state.position + glm::vec3{0, eye_height_for(state), 0};
            if (glm::distance(ear, event.from) > kSuppressedRange)
                continue;
        }
        net.send(player->peer, bytes, eng::NetChannel::Reliable, true);
        humans |= static_cast<std::uint16_t>(1u << id);
    }
    eng::log::debug("Fire receipt: shooter={} suppressed={} humans=0x{:04x} bots=0x{:04x}",
                    event.shooter, quiet, humans, last_gunshot_bots_);
}

void ServerGame::send_weapon_status(const Player& player, eng::IServerTransport& net) {
    if (player.is_bot) {
        return;
    }
    WeaponStatusMsg status =
        describe_loadout(player.loadout, player.arsenal, player.weapon_sequence);
    status.active_class = player.active_class;
    status.grenades = player.grenades;
    status.tactical = player.wallet.tactical;
    status.cooking = player.cooking;
    net.send(player.peer, encode(status), eng::NetChannel::Reliable, true);
}

void ServerGame::save_stats() const {
    if (phase_ != MatchPhase::Warmup && stats_) {
        stats_->save();  // failures are logged by the store, and are not fatal
    }
}

LeaderboardMsg ServerGame::leaderboard() const {
    LeaderboardMsg message;
    if (!stats_)
        return message;
    const auto records = mode() == MatchMode::Survival  ? stats_->top_waves(kLeaderboardSize)
                         : mode() == MatchMode::Zombies ? stats_->top_rounds(kLeaderboardSize)
                                                        : stats_->top(kLeaderboardSize);
    for (const PlayerRecord& record : records) {
        message.entries.push_back({record.name, record.kills, record.deaths, record.matches,
                                   record.best_wave, rank_tier(record.rating), record.best_round});
    }
    if (mode() == MatchMode::Zombies) {
        for (const auto& record : stats_->top_escapes(kLeaderboardSize))
            message.escapes.push_back({record.name, record.kills, record.deaths, record.matches,
                                       record.best_wave, rank_tier(record.rating),
                                       record.earliest_escape});
    }
    for (const auto& record : stats_->top_ratings(kLeaderboardSize)) {
        message.rated.push_back({record.name, record.kills, record.deaths, record.matches,
                                 record.best_wave, rank_tier(record.rating), record.best_round});
    }
    return message;
}

void ServerGame::send_leaderboard(std::uint32_t peer, eng::IServerTransport& net) const {
    if (!stats_) {
        return;
    }
    const LeaderboardMsg message = leaderboard();
    if (message.entries.empty() && message.rated.empty() && message.escapes.empty()) {
        return;  // nothing to show on a fresh server
    }
    net.send(peer, encode(message), eng::NetChannel::Reliable, true);
}

MatchStateMsg ServerGame::match_state() const {
    MatchStateMsg m;
    m.phase = phase_;
    m.mode = mode();
    if (phase_ == MatchPhase::Warmup)
        m.seconds_remaining = warmup_.seconds();
    else if (phase_ == MatchPhase::Ended)
        m.seconds_remaining = static_cast<std::uint16_t>((restart_ticks_ + 59) / 60);
    else
        m.seconds_remaining = static_cast<std::uint16_t>(std::max(0.0f, match_remaining_));
    if (round_mode(mode()) && phase_ == MatchPhase::Playing)
        m.seconds_remaining = static_cast<std::uint16_t>((round_.ticks + 59) / 60);
    if ((mode() == MatchMode::GunGame || mode() == MatchMode::Oitc) &&
        phase_ == MatchPhase::Playing)
        m.seconds_remaining = 0;
    if (mode() == MatchMode::Infected && phase_ == MatchPhase::Playing)
        m.seconds_remaining = static_cast<std::uint16_t>((infection_ticks_ + 59) / 60);
    const auto& scores = mode() == MatchMode::Tdm ? team_kills_ : objectives_.scores;
    m.score_a = scores[0];
    m.score_b = scores[1];
    if (coop_mode(mode())) {
        m.score_a = survival_.wave;
        if (phase_ == MatchPhase::Playing)
            m.seconds_remaining = static_cast<std::uint16_t>((survival_.break_ticks + 59) / 60);
    }
    return m;
}

Team ServerGame::assign_team() const {
    if (mode() == MatchMode::Infected && party_started_)
        return Team::B;
    if (coop_mode(mode()))
        return Team::A;
    int counts[2]{};
    for (const auto& slot : players_) {
        if (slot) {
            ++counts[static_cast<std::size_t>(slot->team)];
        }
    }
    // Bots are counted. They are here so the server is never empty, and a
    // lone human against four of them is not a team game.
    return counts[1] < counts[0] ? Team::B : Team::A;
}

glm::vec3 ServerGame::pick_spawn(Team team) {
    if (mode() == MatchMode::Duel)
        if (const auto spawn = duel_spawn(team))
            return *spawn;
    const auto occupied = [&](glm::vec3 spawn) {
        for (const auto& p : players_) {
            if (p && p->alive && glm::distance(spawn, p->state.position) < 1.5f)
                return true;
        }
        return false;
    };
    // Small custom maps can run out of free starts. Only then allow
    // sharing a point, retaining the ordinary enemy-distance rule.
    const bool free_start = std::any_of(markers_.spawns.begin(), markers_.spawns.end(),
                                        [&](glm::vec3 spawn) { return !occupied(spawn); });
    // Objective modes use the side's own end of the arena. Prefer an empty
    // spawn near home, then fall back to the ordinary rule on custom maps.
    if (markers_.flags_present.all() &&
        (mode() == MatchMode::Ctf || mode() == MatchMode::Domination ||
         mode() == MatchMode::Search || coop_mode(mode()))) {
        const auto side =
            mode() == MatchMode::Search && round_.attackers == Team::B ? other_team(team) : team;
        const auto home = objectives_.layout.bases[static_cast<std::size_t>(side)];
        const auto away = objectives_.layout.bases[static_cast<std::size_t>(other_team(side))];
        const glm::vec3* choice = nullptr;
        float best_distance = std::numeric_limits<float>::max();
        for (const auto& spawn : markers_.spawns) {
            const float distance = glm::distance(home, spawn);
            if ((free_start && occupied(spawn)) || distance > glm::distance(away, spawn))
                continue;
            if (distance < best_distance) {
                best_distance = distance;
                choice = &spawn;
            }
        }
        if (choice)
            return *choice;
    }
    // Furthest from the nearest LIVING ENEMY. Not "furthest from everyone":
    // spawning next to a teammate is fine and often what you want, and
    // measuring against your own side would scatter a team across the map.
    float best_score = -1.0f;
    const glm::vec3* best = nullptr;
    for (const glm::vec3& candidate : markers_.spawns) {
        if (free_start && occupied(candidate))
            continue;
        float nearest_enemy = std::numeric_limits<float>::max();
        for (const auto& slot : players_) {
            if (!slot || !slot->alive || (!free_for_all(mode()) && slot->team == team)) {
                continue;
            }
            nearest_enemy = std::min(nearest_enemy, glm::distance(candidate, slot->state.position));
        }
        if (nearest_enemy == std::numeric_limits<float>::max()) {
            continue;  // no enemy alive to measure against
        }
        if (nearest_enemy > best_score) {
            best_score = nearest_enemy;
            best = &candidate;
        }
    }
    if (best != nullptr) {
        return *best;
    }
    // Nobody to avoid. Round-robin, which is exactly what every spawn did
    // before teams existed, so a one-team server behaves as it always has.
    for (;;) {
        const auto spawn = markers_.spawns[next_spawn_++ % markers_.spawns.size()];
        if (!free_start || !occupied(spawn))
            return spawn;
    }
}

void ServerGame::rebalance_teams() {
    // Between matches only. Being teleported onto the other side mid-fight is
    // worse than the 3v2 it fixes, so this runs from restart_match and
    // nowhere else.
    for (;;) {
        std::vector<std::uint8_t> members[2];
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (players_[id]) {
                members[static_cast<std::size_t>(players_[id]->team)].push_back(id);
            }
        }
        const std::size_t big = members[0].size() >= members[1].size() ? 0 : 1;
        const std::size_t small = 1 - big;
        if (members[big].size() <= members[small].size() + 1) {
            return;  // even, or off by the one a player count of 3 forces
        }
        // Bots first, so a human is never the one moved while a bot could
        // have been. Otherwise the last to join, who has least invested in
        // the side they are on.
        const auto& pool = members[big];
        std::uint8_t move = pool.back();
        for (const std::uint8_t id : pool) {
            if (players_[id]->is_bot) {
                move = id;
                break;
            }
        }
        players_[move]->team = static_cast<Team>(small);
        eng::log::info("Rebalanced: player {} '{}' -> team {}", move, players_[move]->name,
                       team_name(players_[move]->team));
    }
}

// The pin, and the throw. Both are EDGES of one held button, which is what
// makes cooking a single-button mechanic: press to pull the pin, release to
// throw, and the fuse runs across both.
void ServerGame::update_grenade_button(std::uint8_t player_id, const InputCommand& command,
                                       eng::IServerTransport& net) {
    Player& player = *players_[player_id];
    const bool held = wants_grenade(command);
    if (held && !player.cooking) {
        // Pin out. A player with none left presses a button that does nothing,
        // which is correct: there is no grenade to pull a pin from.
        if (player.grenades == 0 || !player.alive) {
            return;
        }
        --player.grenades;
        player.cooking = true;
        player.cook_remaining = kGrenadeFuseSeconds;
        // The owner is told on BOTH edges. send_weapon_status otherwise only
        // fires on a shot, a reload or a switch, so without this the HUD count
        // never moved and the pin coming out was invisible -- the one piece of
        // feedback the whole mechanic depends on.
        send_weapon_status(player, net);
        return;
    }
    if (!held && player.cooking) {
        // Released: it leaves the hand with whatever fuse is left. A grenade
        // thrown at 0.4 s remaining is a grenade that airbursts, and that is
        // the entire point of having cooked it.
        throw_grenade(player_id, GrenadeKind::Frag, player.cook_remaining);
        player.cooking = false;
        player.cook_remaining = 0.0f;
        send_weapon_status(player, net);
    }
}

void ServerGame::throw_grenade(std::uint8_t player_id, GrenadeKind kind, float fuse) {
    const auto& player = *players_[player_id];
    const glm::vec3 eye =
        player.state.position + glm::vec3{0.0f, eye_height_for(player.state), 0.0f};
    const glm::vec3 aim = view_direction(player.view_yaw, player.view_pitch);
    GrenadeState g;
    g.id = next_grenade_id_++;
    if (next_grenade_id_ == 0) {
        next_grenade_id_ = 1;  // 0 is never a live id
    }
    g.thrower = player_id;
    g.team = player.team;
    g.position = eye + aim * kGrenadeThrowOffset;
    g.velocity = grenade_throw_velocity(player.view_yaw, player.view_pitch, player.state.velocity);
    g.kind = kind;
    g.fuse_remaining = fuse;
    g.in_hand = false;
    grenades_.push_back(g);
}

// One tick of every grenade in the air, plus the ones that went off.
void ServerGame::step_grenades(eng::IServerTransport& net) {
    // A grenade whose thrower is still holding it burns down IN THEIR HAND and
    // takes them with it. Handled here rather than in the button edge so a
    // player who never releases still gets the blast on the right tick.
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || !players_[id]->cooking) {
            continue;
        }
        Player& player = *players_[id];
        player.cook_remaining -= kTickSeconds;
        if (player.cook_remaining > 0.0f) {
            continue;
        }
        GrenadeState in_hand;
        in_hand.id = next_grenade_id_++;
        if (next_grenade_id_ == 0) {
            next_grenade_id_ = 1;
        }
        in_hand.thrower = id;
        in_hand.team = player.team;
        in_hand.position =
            player.state.position + glm::vec3{0.0f, eye_height_for(player.state) * 0.6f, 0.0f};
        player.cooking = false;
        player.cook_remaining = 0.0f;
        send_weapon_status(player, net);
        detonate(in_hand, net);
    }

    for (std::size_t i = 0; i < grenades_.size();) {
        GrenadeState& g = grenades_[i];
        g.fuse_remaining -= kTickSeconds;

        step_grenade_flight(g, world_);

        // A float countdown can leave a few microseconds after 72 or 90 ticks.
        if (g.fuse_remaining <= 1e-5f) {
            detonate(g, net);
            grenades_.erase(grenades_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
}

void ServerGame::detonate(const GrenadeState& grenade, eng::IServerTransport& net,
                          KillSource source) {
    // Logged for the same reason a kill is: it is a thing that HAPPENED in the
    // match, and without a line for it the only way to find out whether
    // grenades are being thrown at all is to stand in the arena and watch.
    eng::log::info("Grenade {} from player {} detonated at ({:.1f},{:.1f},{:.1f})", grenade.id,
                   grenade.thrower, grenade.position.x, grenade.position.y, grenade.position.z);
    broadcast_reliable(encode(GrenadeExplodedMsg{grenade.id, grenade.thrower, grenade.position,
                                                 grenade.kind, tick_}),
                       net);
    if (grenade.kind == GrenadeKind::Smoke) {
        smoke_.push_back({grenade.position, tick_});
        return;
    }
    if (grenade.kind == GrenadeKind::Flash) {
        // Friends and the thrower need to look away too. Distance, facing
        // and occlusion all come from authoritative state at detonation.
        for (auto& slot : players_) {
            if (!slot || !slot->alive)
                continue;
            const auto eye = slot->state.position + glm::vec3{0, eye_height_for(slot->state), 0};
            const bool blocked = smoke_blocks(smoke_, eye, grenade.position, tick_) ||
                                 !blast_visible(world_, grenade.position, eye);
            const auto forward = view_direction(slot->view_yaw, slot->view_pitch);
            const float intensity = flash_intensity(eye, forward, grenade.position, blocked);
            if (intensity <= 0.0f)
                continue;
            const auto ticks = static_cast<std::uint32_t>(std::ceil(intensity * kFlashTicks));
            slot->blind_ticks = std::max(slot->blind_ticks, ticks);
            if (!slot->is_bot) {
                net.send(slot->peer, encode(FlashedMsg{intensity}), eng::NetChannel::Reliable,
                         true);
            }
        }
        return;
    }

    frag_blast(grenade.position, grenade.thrower, grenade.team, source, net);
}

// Bloaters use the same falloff, cover rays and breakable damage as a frag.
// Credit a chain reaction to its initiator, but a player caught in a
// bloater burst is always a casualty of the horde.
void ServerGame::frag_blast(glm::vec3 origin, std::uint8_t attacker, Team team, KillSource source,
                            eng::IServerTransport& net) {
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id] || !players_[id]->alive) {
            continue;
        }
        Player& victim = *players_[id];
        if (source != KillSource::Zombie && !free_for_all(mode()) &&
            !blast_can_damage(attacker, team, id, victim.team)) {
            continue;
        }
        // Measured to the CHEST, not the feet: a blast at head height beside a
        // standing player would otherwise be scored from the floor and read as
        // a grenade that visibly went off in someone's face for half damage.
        const glm::vec3 chest =
            victim.state.position + glm::vec3{0.0f, eye_height_for(victim.state) * 0.6f, 0.0f};
        const float amount = grenade_damage_at(glm::distance(chest, origin));
        if (amount > 0.0f && blast_visible(world_, origin, chest)) {
            damage_player(id, source == KillSource::Zombie ? kNoPlayer : attacker, amount,
                          HitZone::Torso, net, source);
        }
    }
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!sentries_[id] || (!free_for_all(mode()) && sentries_[id]->team == team))
            continue;
        const auto target = sentries_[id]->view.position;
        const auto amount = grenade_damage_at(glm::distance(origin, target));
        if (amount > 0 && blast_visible(world_, origin, target))
            damage_sentry(id, amount);
    }
    for (std::size_t z = 0; z < zombies_.size(); ++z) {
        if (!zombies_[z] || zombies_[z]->state == ZombieState::Dying)
            continue;
        const glm::vec3 chest =
            zombie_body(*zombies_[z]) + glm::vec3{0, 0.6f * zombie_height(zombies_[z]->kind), 0};
        const float amount = grenade_damage_at(glm::distance(chest, origin));
        if (amount > 0.0f && blast_visible(world_, origin, chest))
            damage_zombie(z, attacker, amount * zombie_damage_scale(*zombies_[z], origin),
                          HitZone::Torso, net);
    }
    explode_cover(origin, kGrenadeBlastRadius, kGrenadeDamage, kGrenadeRadius);
}

void ServerGame::use_door(std::uint8_t id, const InputCommand& command, std::uint32_t& toggled) {
    auto& player = *players_[id];
    const auto index = usable_door(markers_.traversal, world_, player.state, command, move_);
    if (!index || *index >= kMaxDoors)
        return;
    const auto bit = std::uint32_t{1} << *index;
    // Two people reaching for the same door on one tick should open it once.
    if (toggled & bit)
        return;

    // Existing holds get first refusal, including the first tick of a hold.
    // The bomb can be planted at the edge of its site, near a doorway.
    const auto feet = player.state.position;
    if (phase_ == MatchPhase::Playing && mode() == MatchMode::Search) {
        if (round_.phase == RoundPhase::Planted && player.team != round_.attackers &&
            glm::distance(feet, round_.bomb) <= 2.0f)
            return;
        if (round_.phase == RoundPhase::Live && round_.carrier == id)
            for (const auto& site : markers_.sites)
                if (glm::distance(feet, site) <= 3.0f)
                    return;
    }
    if (phase_ == MatchPhase::Playing && coop_mode(mode()) && player.team == Team::A) {
        for (const auto& casualty : players_)
            if (casualty && casualty->down.bleed_ticks &&
                glm::distance(feet, casualty->state.position) <= kReviveRadius)
                return;
        if (mode() == MatchMode::Zombies) {
            const auto target =
                zombie_target(markers_, economy_, feet, view_direction(command.yaw, command.pitch),
                              eye_height_for(player.state));
            if (target.kind != ZombieUse::None && zombie_sight(world_, feet, target))
                return;
        }
    }

    if (open_doors_ & bit) {
        const auto& door = markers_.traversal.doors[*index];
        for (const auto& occupant : players_)
            if (occupant && (occupant->alive || occupant->down.bleed_ticks) &&
                blocks_door(door, occupant->state))
                return;
    }
    // A wall purchase behind the leaf may become visible after movement.
    // Opening the leaf has spent this press, but keep the held command.
    player.use_pressed = false;
    toggled |= bit;
    set_open_doors(open_doors_ ^ bit);
}

void ServerGame::set_open_doors(std::uint32_t opened) {
    auto changed = opened ^ open_doors_;
    if (!changed)
        return;
    open_doors_ = opened;
    door_collision_.apply(world_, opened);
    nav_.set_open_doors(opened);
    invalidate_routes();
    while (recording_ && changed) {
        const auto index = static_cast<std::uint32_t>(std::countr_zero(changed));
        const bool open = (opened & (std::uint32_t{1} << index)) != 0;
        ReplayEvent event{tick_, {}, {}, open ? ReplayControl::OpenDoor : ReplayControl::CloseDoor};
        event.event.peer = index;
        record_event(std::move(event));
        changed &= changed - 1;
    }
}

void ServerGame::sync_cover(std::uint64_t previous) {
    if (previous == cover_.broken)
        return;
    cover_collision_.apply(world_, cover_.broken);
    refresh_routes();
    if (!recording_)
        return;
    if (!cover_.broken) {
        record_event({tick_, {}, {}, ReplayControl::RestoreCover});
        return;
    }
    auto changed = cover_.broken & ~previous;
    while (changed) {
        // Reserve peer zero for restores. Piece numbers on disk are 1..64.
        const auto index = static_cast<std::uint32_t>(std::countr_zero(changed));
        ReplayEvent event{tick_, {}, {}, ReplayControl::BreakCover};
        event.event.peer = index + 1;
        record_event(std::move(event));
        changed &= changed - 1;
    }
}

void ServerGame::restore_cover() {
    const auto previous = cover_.broken;
    cover_ = {};
    sync_cover(previous);
}

void ServerGame::explode_cover(glm::vec3 origin, float radius, float damage, float contact_radius) {
    const auto previous = cover_.broken;
    if (blast_cover(cover_, markers_.breakables, world_, origin, radius, damage, contact_radius))
        sync_cover(previous);
}

void ServerGame::fire_hitscan(std::uint8_t shooter_id, const InputCommand& command, bool stab,
                              AimSample& sample, eng::IServerTransport& net) {
    Player& shooter = *players_[shooter_id];
    const auto weapon = effective_weapon(shooter.loadout, shooter.arsenal, shooter.loadout.slot);
    const glm::vec3 eye =
        shooter.state.position + glm::vec3{0.0f, eye_height_for(shooter.state), 0.0f};
    const glm::vec3 aim = shot_direction(shooter.loadout, command.yaw, command.pitch);

    // Lag compensation: test victims where the SHOOTER saw them - their
    // positions at the shooter's (bounded) interpolation view tick. A
    // hostile view_tick claim can rewind at most kMaxRewindTicks (~250 ms).
    const std::uint32_t rewind_tick = clamp_rewind_tick(shooter.view_tick, tick_);

    FireEventMsg event;
    event.shooter = shooter_id;
    event.slot = shooter.loadout.slot;
    event.parts = attachments_for(shooter.active_class, event.slot);
    event.stab = stab;
    event.input_sequence = command.sequence;
    event.from = eye;

    // Damage is accumulated per victim so a shotgun applies one combined hit
    // (and can only kill a player once, no matter how many pellets land).
    std::array<float, kMaxPlayers> damage_by_victim{};
    // The best zone any pellet of this shot reached, per victim.
    std::array<HitZone, kMaxPlayers> zone_by_victim{};
    std::array<bool, kMaxPlayers> hit_any{};
    // The same, per zombie pool slot (M126).
    std::array<float, kMaxZombies> damage_by_zombie{};
    std::array<HitZone, kMaxZombies> zone_by_zombie{};
    std::array<bool, kMaxZombies> zombie_hit{};

    // The cone the shooter had raised at the moment of the shot, not the
    // weapon's hip-fire cone. This is the authoritative half of ADS.
    const float spread =
        glm::radians(effective_spread_degrees(weapon, shooter.loadout.ads_fraction));
    for (int pellet = 0; pellet < weapon.pellets; ++pellet) {
        // Deterministic per-pellet spread, from the input sequence rather
        // than the tick since M57 (pellet_seed in rng.h). A recorded match
        // still replays identically (M17) -- the recorder keeps every
        // consumed command's sequence -- and the shooter's own client rolls
        // the SAME cone for the tracers it predicts, so a shotgun's
        // predicted pellets land where the server's blood does.
        //
        // What this gives away: a client can now compute its cone exactly.
        // It could already estimate the tick it would be consumed on from
        // the snapshots to within a tick or two, so a deterministic seed was
        // never much of a secret; spread is a property of the weapon, not a
        // defence against aim assistance.
        const std::uint32_t seed = pellet_seed(command.sequence, shooter_id, pellet);
        const glm::vec3 dir = spread_direction(aim, spread, seed);

        // World geometry bounds each pellet.
        const auto trace = trace_shot(world_, eye, dir, weapon);

        std::uint8_t hit_id = kNoPlayer;
        float hit_t = trace.distance;
        // The capsule that won, kept so the impact point can be turned into a
        // hit zone below. Recomputing it from players_[hit_id] afterwards
        // would silently use the player's CURRENT position rather than the
        // rewound one the ray was actually tested against.
        glm::vec3 hit_feet{0.0f};
        float hit_radius = 0.0f;
        float hit_height = 0.0f;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (id == shooter_id || !players_[id] || !players_[id]->alive) {
                continue;
            }
            // Friendly fire is OFF, and off at the RAY rather than at the
            // damage: a teammate must not stop a bullet either, or a team
            // would spend the match blocking each other's shots and calling
            // it lag. A pellet passes through a teammate and can still hit
            // the enemy behind them.
            if (!free_for_all(mode()) && players_[id]->team == shooter.team) {
                continue;
            }
            const glm::vec3 victim_position =
                players_[id]->history.at(rewind_tick).value_or(players_[id]->state.position);
            // Crouched players present a shorter capsule to shoot at.
            const auto& config = players_[id]->controller->config();
            const float height = players_[id]
                                         ->history.crouching_at(rewind_tick)
                                         .value_or(players_[id]->state.crouching)
                                     ? config.crouch_height
                                     : config.height;
            const auto t = ray_vertical_capsule(eye, dir, victim_position, config.radius, height);
            if (t && *t < hit_t) {
                hit_t = *t;
                hit_id = id;
                hit_feet = victim_position;
                hit_radius = config.radius;
                hit_height = height;
            }
        }

        std::uint8_t turret = kNoPlayer;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!sentries_[id] || id == shooter_id ||
                (!free_for_all(mode()) && sentries_[id]->team == shooter.team))
                continue;
            if (const auto t = hit_sentry(sentries_[id]->view, eye, dir); t && *t < hit_t) {
                hit_t = *t;
                turret = id;
                hit_id = kNoPlayer;
            }
        }
        // Zombies are rewound exactly as players are: the shooter aimed at
        // the zombie they saw, an interpolation delay behind the server.
        std::size_t zombie = kMaxZombies;
        for (std::size_t z = 0; z < zombies_.size(); ++z) {
            if (!zombies_[z] || zombies_[z]->state == ZombieState::Dying)
                continue;
            const glm::vec3 feet =
                zombies_[z]->history.at(rewind_tick).value_or(zombie_body(*zombies_[z]));
            const auto kind = zombies_[z]->kind;
            const auto t =
                ray_vertical_capsule(eye, dir, feet, zombie_radius(kind), zombie_height(kind));
            if (t && *t < hit_t) {
                hit_t = *t;
                zombie = z;
                turret = kNoPlayer;
                hit_id = kNoPlayer;
                hit_feet = feet;
                hit_radius = zombie_radius(kind);
                hit_height = zombie_height(kind);
            }
        }
        if (turret != kNoPlayer)
            damage_sentry(turret,
                          damage_at_distance(weapon, hit_t, stab) * trace.multiplier(hit_t));
        const auto previous = cover_.broken;
        if (damage_cover(cover_, markers_.breakables, trace, weapon, hit_t, stab))
            sync_cover(previous);
        const glm::vec3 impact = eye + dir * hit_t;
        event.rays.push_back(FireRay{impact, zombie != kMaxZombies ? kZombieTarget : hit_id});
        if (zombie != kMaxZombies) {
            const HitZone zone =
                classify_hit_zone(impact, eye, dir, hit_feet, hit_radius, hit_height);
            damage_by_zombie[zombie] +=
                damage_at_distance(weapon, hit_t, stab) * zone_damage_multiplier(weapon, zone) *
                trace.multiplier(hit_t) * zombie_damage_scale(*zombies_[zombie], eye);
            if (!zombie_hit[zombie] || zone_rank(zone) > zone_rank(zone_by_zombie[zombie]))
                zone_by_zombie[zombie] = zone;
            zombie_hit[zombie] = true;
        }
        if (hit_id != kNoPlayer) {
            const HitZone zone =
                classify_hit_zone(impact, eye, dir, hit_feet, hit_radius, hit_height);
            // Ignore individual pellets before aggregation. A single head
            // hit must not turn the whole shotgun spread into head damage.
            if (rules_.headshots_only && zone != HitZone::Head) {
                event.rays.back().hit_player = kNoPlayer;
                continue;
            }
            // Falloff first, then the zone multiplier: a head shot doubles
            // whatever the range left of the bullet, rather than doubling the
            // muzzle damage and then attenuating it. Per pellet at that
            // pellet's OWN distance, which is the whole point for a shotgun.
            damage_by_victim[hit_id] += damage_at_distance(weapon, hit_t, stab) *
                                        zone_damage_multiplier(weapon, zone) *
                                        trace.multiplier(hit_t);
            // First pellet to reach this victim sets the zone outright; later
            // ones only raise it. Without the `!hit_any` term the array's
            // value-initialised Torso would outrank a limb, and every leg
            // shot would be reported to the client as a body shot.
            if (!hit_any[hit_id] || zone_rank(zone) > zone_rank(zone_by_victim[hit_id])) {
                zone_by_victim[hit_id] = zone;
            }
            if (!sample.hit || hit_t < sample.distance)
                sample.distance = hit_t;
            sample.hit = true;
            sample.head = sample.head || zone == HitZone::Head;
            hit_any[hit_id] = true;
        }
    }

    if (phase_ == MatchPhase::Playing) {
        // One trigger pull counts once even if several pellets hit.
        // Public highlights have no trusted listener position.
        if (!weapon.suppressed)
            highlight_.fire(tick_, event);
        ++shooter.stats.shots;
        if (std::any_of(hit_any.begin(), hit_any.end(), [](bool hit) { return hit; }) ||
            std::any_of(zombie_hit.begin(), zombie_hit.end(), [](bool hit) { return hit; }))
            ++shooter.stats.hits;
    }
    if (rewind_tick != tick_) {
        eng::log::debug("lag comp: shot resolved {} ticks in the past", tick_ - rewind_tick);
    }
    send_fire_event(event, net);

    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (damage_by_victim[id] <= 0.0f || !players_[id]) {
            continue;
        }
        damage_player(
            id, shooter_id,
            mode() == MatchMode::Oitc && event.slot == kPistolSlot ? 100.0f : damage_by_victim[id],
            zone_by_victim[id], net, KillSource::Weapon, event.slot);
    }
    for (std::size_t z = 0; z < zombies_.size(); ++z)
        if (zombie_hit[z])
            damage_zombie(z, shooter_id, damage_by_zombie[z], zone_by_zombie[z], net, weapon.melee);
}

void ServerGame::clear_exchange(std::uint8_t id) {
    exchange_[id] = {};
    for (auto& received : exchange_)
        received[id] = 0.0f;
}

void ServerGame::damage_player(std::uint8_t victim_id, std::uint8_t attacker, float amount,
                               HitZone zone, eng::IServerTransport& net, KillSource source,
                               std::uint8_t weapon) {
    // Blasts, sentries and other indirect hits have no head zone.
    if (rules_.headshots_only && zone != HitZone::Head)
        return;
    auto& victim = *players_[victim_id];
    amount *= rules_.damage_scale;
    if (source == KillSource::Grenade || source == KillSource::Rocket ||
        source == KillSource::Airstrike)
        amount = blast_damage(amount, victim.perk);
    victim.damaged = true;
    victim.hurt_tick = tick_;
    const float absorbed = absorbed_damage(victim.health, amount, zone);
    const float before = victim.health.current;
    const bool died = apply_damage(victim.health, amount, zone);
    const float dealt = before - victim.health.current;
    if (dealt > 0.0f) {
        balance_combat(victim_id, attacker, source, weapon, zone == HitZone::Head, dealt, absorbed);
        auto& received = exchange_[victim_id][std::min(attacker, kMaxPlayers)];
        received = std::min(kMaxRecapDamage, received + dealt);
    }
    if (phase_ == MatchPhase::Playing && attacker < kMaxPlayers && attacker != victim_id &&
        players_[attacker]) {
        // No overkill or absorbed damage. Keep fractional pellet damage
        // until the final summary so the assist threshold stays exact.
        players_[attacker]->damage_dealt += dealt;
        victim.assists.hit(attacker, dealt, tick_);
    }
    // Preserve the protocol's damage cap even for a high-multiplier blast.
    amount = std::min(amount - absorbed, 1000.0f);
    if (watchable_)
        observe(encode(PlayerDamagedMsg{victim_id, attacker, victim.health.current, amount, zone}));
    // Keep hit feedback and headshot attribution for everyone, but only
    // give out the remaining health of players present in their snapshot.
    for (const auto& recipient : players_) {
        if (!recipient || recipient->is_bot)
            continue;
        const bool known = &*recipient == &victim ||
                           (!free_for_all(mode()) && recipient->team == victim.team) ||
                           recipient->replicated.test(victim_id);
        const float remaining = known ? victim.health.current : 0.0f;
        net.send(recipient->peer,
                 encode(PlayerDamagedMsg{victim_id, attacker, remaining, amount, zone}),
                 eng::NetChannel::Reliable, true);
    }
    if (attacker < kMaxPlayers && attacker != victim_id && players_[attacker] &&
        !players_[attacker]->is_bot) {
        const auto kind = died                    ? HitKind::Kill
                          : zone == HitZone::Head ? HitKind::Headshot
                                                  : HitKind::Body;
        net.send(players_[attacker]->peer, encode(HitConfirmMsg{kind, victim_id}),
                 eng::NetChannel::Reliable, true);
    }
    if (died)
        kill_player(victim_id, attacker, net, source, zone == HitZone::Head, weapon);
}

void ServerGame::kill_player(std::uint8_t victim_id, std::uint8_t killer_id,
                             eng::IServerTransport& net, KillSource source, bool headshot,
                             std::uint8_t weapon) {
    Player& victim = *players_[victim_id];
    const bool credited = killer_id < kMaxPlayers && killer_id != victim_id && players_[killer_id];
    if (!victim.is_bot) {
        // Send once, before the death notification and any team or loadout
        // changes. Never publish a hidden killer's health in the public feed.
        DeathRecapMsg recap;
        recap.killer = killer_id;
        recap.source = source;
        if (source == KillSource::Weapon && weapon < kMaxWeapons)
            recap.weapon = weapon;
        recap.received = exchange_[victim_id][std::min(killer_id, kMaxPlayers)];
        if (credited) {
            recap.dealt = exchange_[killer_id][victim_id];
            recap.health = players_[killer_id]->health.current;
        }
        net.send(victim.peer, encode(recap), eng::NetChannel::Reliable, true);
    }
    victim.alive = false;
    victim.streak = {};
    victim.health.current = 0.0f;
    // Shot while cooking: the pin goes with them. A corpse that detonates
    // seconds later kills whoever won the fight, from nowhere they can see,
    // and reads as a bug however defensible the physics is.
    victim.cooking = false;
    victim.cook_remaining = 0.0f;
    victim.respawn_remaining = kRespawnSeconds;
    victim.state.velocity = {0.0f, 0.0f, 0.0f};
    if (phase_ == MatchPhase::Warmup) {
        broadcast_reliable(encode(PlayerDiedMsg{victim_id, killer_id, source}), net);
        return;
    }
    balance_combat(victim_id, killer_id, source, weapon, headshot);
    ++victim.stats.deaths;
    victim.human_streak = 0;
    victim.recent_kills = {};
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
    if (credited) {
        if (!victim.is_bot)
            challenge_kill(killer_id, source, weapon, headshot, net);
        highlight_.kill(tick_, killer_id, victim_id, headshot);
        highlight_kill_ = true;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (id != killer_id && players_[id] && victim.assists.earned(id, tick_)) {
                ++players_[id]->stats.assists;
                if (!victim.is_bot)
                    challenge_event(id, net, {{Metric::Assist}});
                if (mode() == MatchMode::Survival && players_[id]->team == Team::A)
                    pay(players_[id]->wallet, 150);
            }
        }
        if (mode() == MatchMode::GunGame)
            ladder_kill(killer_id, victim_id, source == KillSource::Rocket ? kRocketSlot : weapon,
                        net);
        else if (mode() == MatchMode::Oitc)
            players_[killer_id]->loadout.weapons[kPistolSlot].ammo = 1;
        else if (rules_.killstreaks && mode() != MatchMode::Infected && mode() != MatchMode::Duel &&
                 players_[killer_id]->alive)
            earn_kill(players_[killer_id]->streak, players_[killer_id]->perk == Perk::Hardline);
        if (mode() == MatchMode::Search ||
            (mode() == MatchMode::Survival && players_[killer_id]->team == Team::A))
            pay(players_[killer_id]->wallet, 300);
        ++players_[killer_id]->stats.kills;
        ++team_kills_[static_cast<std::size_t>(players_[killer_id]->team)];
        broadcast_reliable(encode(ScoreUpdateMsg{killer_id, players_[killer_id]->stats.kills,
                                                 players_[killer_id]->stats.deaths}),
                           net);
    }
    // Bots are excluded on purpose. They exist so the server is never empty,
    // and a career table topped by `bot3` says nothing about anyone.
    if (stats_) {
        if (!victim.is_bot) {
            stats_->record_death(victim.name, victim.profile);
        }
        if (credited && !players_[killer_id]->is_bot) {
            stats_->record_kill(players_[killer_id]->name, players_[killer_id]->profile);
        }
    }
    // Unicast to the victim before the death broadcast, so it has arrived by
    // the time their client puts up the death overlay. Skipped for bots (they
    // have no peer) and for deaths with no killer -- falling out of the world
    // has no viewpoint worth showing.
    if (!round_mode(mode()) && !coop_mode(mode()) && !victim.is_bot && credited) {
        KillCamMsg cam;
        cam.killer = killer_id;
        cam.samples = players_[killer_id]->trail.recent(kKillCamSamples);
        if (!cam.samples.empty()) {
            net.send(victim.peer, encode(cam), eng::NetChannel::Reliable, true);
        }
    }
    broadcast_reliable(encode(PlayerDiedMsg{victim_id, killer_id, source}), net);
    broadcast_reliable(encode(ScoreUpdateMsg{victim_id, victim.stats.kills, victim.stats.deaths}),
                       net);
    eng::log::info("Player {} '{}' killed by {}", victim_id, victim.name,
                   killer_id == kNoPlayer ? -1 : static_cast<int>(killer_id));
}

void ServerGame::respawn_player(std::uint8_t player_id, eng::IServerTransport& net) {
    Player& player = *players_[player_id];
    // Carrying the previous life's trail into this one would show a future
    // victim footage from before the killer was even alive.
    if (balance_)
        balance_->first[player_id] = {};
    player.assists = {};
    player.recent_kills = {};
    player.human_streak = 0;
    player.down = {};
    player.life_ticks = 0;
    player.trail.clear();
    player.history = PositionHistory{};
    // A fresh grenade per LIFE, which is the whole of the ammo economy: it is
    // never replenished by time or by pickup, so cooking one is a decision
    // about the only one you have.
    const bool search = mode() == MatchMode::Search && phase_ == MatchPhase::Playing;
    const bool survivor = search && player.alive;
    const auto old_slot = player.loadout.slot;
    const auto armor = player.health.armor;
    player.blind_ticks = 0;
    player.cooking = false;
    player.cook_remaining = 0.0f;
    // A route planned from where the body fell describes a walk from
    // somewhere the bot no longer is.
    player.bot_state.route = BotRoute{};
    player.bot_state.last_seen_id = kNoPlayer;
    player.memory = {};
    player.stride = 0.0f;
    player.alive = false;  // The old life cannot occupy its own spawn.
    const glm::vec3 spawn = pick_spawn(player.team);
    player.state = {};
    player.state.position = spawn;
    player.controller->set_position(spawn);
    player.controller->set_velocity({0.0f, 0.0f, 0.0f});
    player.health = {};
    set_spawn_loadout(player, player_id);
    if (search) {
        if (survivor) {
            player.health.armor = armor;
            player.loadout.slot = old_slot;
        }
        prepare_search_player(player, survivor);
    }
    // A fresh loadout has run no weapon tick at all, so it "includes" every
    // command consumed so far and the client replays only the ones after.
    player.weapon_sequence = player.last_processed_input;
    player.alive = true;
    forget_visibility(player_id);
    if (watchable_)
        observe(encode(PlayerRespawnedMsg{player_id, spawn}));
    // The owner needs its exact spawn for prediction. Enemies still get
    // the life reset, then the new position in their first visible snapshot.
    for (const auto& recipient : players_) {
        if (!recipient || recipient->is_bot)
            continue;
        const bool friendly =
            &*recipient == &player || (!free_for_all(mode()) && recipient->team == player.team);
        net.send(recipient->peer,
                 encode(PlayerRespawnedMsg{player_id, friendly ? spawn : glm::vec3{}}),
                 eng::NetChannel::Reliable, true);
    }
    send_weapon_status(player, net);
}

// Late entrants cannot buy three new lives by reconnecting. Profile
// reservations restore the life already in progress instead.
void ServerGame::party_join(Player& player) {
    if (mode() == MatchMode::Oitc && party_started_) {
        player.stats.deaths = kChamberLives;
        player.observing = true;
        player.alive = false;
        player.health.current = 0;
    }
}

void ServerGame::infect(std::uint8_t id, eng::IServerTransport& net) {
    auto& player = *players_[id];
    player.team = Team::B;
    balance_objective("infected", id, player.team);
    // Change the inventory even while dead, before the next owner snapshot.
    set_spawn_loadout(player, id);
    player.health.current = 0;
    player.weapon_sequence = player.last_processed_input;
    forget_visibility(id);
    broadcast_reliable(
        encode(PlayerJoined{id, player.name, player.team, player.is_bot, player.peer}), net);
    send_weapon_status(player, net);
}

void ServerGame::start_party(eng::IServerTransport& net) {
    std::vector<std::uint8_t> roster;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (players_[id])
            roster.push_back(id);
    if (roster.size() < 2)
        return;
    party_started_ = true;
    if (mode() != MatchMode::Infected)
        return;

    // The roster is fixed after the warmup replay boundary. Replay and
    // server both run this code before consuming the first live command.
    const auto first = first_infected(tick_, roster);
    balance_objective("first_infected", first, Team::B);
    for (const auto id : roster) {
        auto& player = *players_[id];
        player.team = id == first ? Team::B : Team::A;
        player.health = {};
        set_spawn_loadout(player, id);
        player.weapon_sequence = player.last_processed_input;
        broadcast_reliable(
            encode(PlayerJoined{id, player.name, player.team, player.is_bot, player.peer}), net);
        send_weapon_status(player, net);
    }
}

void ServerGame::step_party(eng::IServerTransport& net) {
    if (!party_started_)
        return;
    if (mode() == MatchMode::Oitc) {
        // A player waiting for a respawn still counts as a contender.
        std::uint8_t last = kNoPlayer;
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!players_[id] || !lives_left(players_[id]->stats.deaths))
                continue;
            if (last != kNoPlayer)
                return;
            last = id;
        }
        party_winner_ = last;
        end_match(net);
        return;
    }

    std::array<std::uint16_t, 2> counts{};
    for (const auto& p : players_)
        if (p)
            ++counts[static_cast<std::size_t>(p->team)];
    const bool changed = objectives_.scores != counts;
    objectives_.scores = counts;
    --infection_ticks_;
    if (!counts[0] || !counts[1] || !infection_ticks_) {
        party_winner_ = static_cast<std::uint8_t>(counts[0] ? Team::A : Team::B);
        end_match(net);
        return;
    }
    if (changed)
        broadcast_reliable(encode(match_state()), net);
    if (counts[0] != 1)
        lone_ticks_ = 0;
    for (auto& p : players_)
        if (p && p->team == Team::B)
            p->streak.uav_ticks = counts[0] == 1 ? infection_reveal(lone_ticks_) : 0;
    if (counts[0] == 1)
        ++lone_ticks_;
}

void ServerGame::restrict_loadout(Player& player) const {
    if (!rules_.grenades) {
        player.grenades = 0;
        player.wallet.tactical = GrenadeKind::Frag;
    }
    auto& loadout = player.loadout;
    const auto weapons = restricted_weapons(loadout.owned, loadout.slot, rules_, arsenal_.size());
    loadout.slot = weapons.slot;
    player.wallet.owned = loadout.owned = weapons.owned;
}

void ServerGame::set_spawn_loadout(Player& player, std::uint8_t id) {
    // Covers both new occupants of a slot and repeat lives. Reconnecting
    // to a reserved life preserves the ongoing exchange.
    clear_exchange(id);
    player.repairing.reset();
    player.repair_ticks = 0;
    player.loadout.zombie_perks = mode() == MatchMode::Zombies ? economy_.perks[id] : 0;
    player.loadout.upgrades = mode() == MatchMode::Zombies ? economy_.upgrades[id] : 0;
    player.state.infected = mode() == MatchMode::Infected && player.team == Team::B;
    const bool fixed = player.state.infected || mode() == MatchMode::Oitc ||
                       mode() == MatchMode::Duel || mode() == MatchMode::GunGame;
    player.active_class = fixed ? PlayerClass{} : player.selected;
    // CTF runners and escorts fight while following routes timed around
    // the stock weapons. Preserve their accuracy, ADS time and hearing
    // across rotations without changing the class a human selected.
    if (player.is_bot && mode() == MatchMode::Ctf) {
        player.active_class.primary_parts = {};
        player.active_class.secondary_parts = {};
    }
    player.arsenal = effective_arsenal(arsenal_, player.active_class);
    const float base_health = player.state.infected ? static_cast<float>(kInfectedHealth) : 100.0f;
    player.health.max = player.health.current =
        base_health * rules_.health_scale +
        (has_zombie_perk(player.loadout.zombie_perks, ZombiePerk::Hull) ? kZombieHullBonus : 0.0f);
    if (player.state.infected || mode() == MatchMode::Oitc) {
        auto& loadout = player.loadout;
        loadout = {};
        reset_loadout(loadout, arsenal_);
        loadout.chamber = mode() == MatchMode::Oitc;
        loadout.owned = loadout.chamber ? kChamberWeapons : kInfectedWeapons;
        loadout.slot = loadout.chamber ? kPistolSlot : kKnifeSlot;
        loadout.weapons[kPistolSlot].ammo = loadout.chamber ? 1 : 0;
        player.wallet.owned = loadout.owned;
        player.wallet.tactical = GrenadeKind::Frag;
        player.grenades = 0;
        player.perk = Perk::None;
        return;
    }
    if (mode() == MatchMode::Duel) {
        auto& loadout = player.loadout;
        loadout = {};
        reset_loadout(loadout, arsenal_);
        const auto weapon = arsenal_.clamp_slot(duel_weapon(round_.number, rules_.weapons));
        loadout.owned = duel_owned(weapon);
        loadout.slot = weapon;
        player.wallet.owned = loadout.owned;
        player.wallet.tactical = GrenadeKind::Frag;
        player.grenades = 0;
        player.perk = Perk::None;
        restrict_loadout(player);
        return;
    }
    if (mode() == MatchMode::GunGame) {
        equip_rung(player.loadout, arsenal_, objectives_.state.rungs[id]);
        player.wallet.owned = player.loadout.owned;
        player.wallet.tactical = GrenadeKind::Frag;
        player.grenades = 0;
        player.perk = Perk::None;
        return;
    }
    reset_loadout(player.loadout, player.arsenal);
    player.perk = player.selected.perk;
    player.loadout.quickdraw = player.perk == Perk::Quickdraw;
    // During live Search rounds the shop supplies every item.
    if (mode() == MatchMode::Search && phase_ != MatchPhase::Warmup)
        return;
    player.wallet.owned =
        static_cast<std::uint8_t>(class_weapons(player.selected) | player.loadout.upgrades);
    player.loadout.owned = player.wallet.owned;
    player.loadout.slot = arsenal_.clamp_slot(player.selected.primary);
    player.wallet.tactical = player.selected.tactical;
    player.grenades = kGrenadesPerLife;
    restrict_loadout(player);
}

void ServerGame::handle_class_choice(Player& player, eng::ByteReader& reader,
                                     eng::IServerTransport& net) {
    const auto request = read_class_choice(reader);
    if (!request) {
        if (++player.bad_messages > kMaxBadMessages)
            net.disconnect(player.peer);
        return;
    }
    if (mode() == MatchMode::GunGame || mode() == MatchMode::Oitc || mode() == MatchMode::Duel ||
        player.state.infected)
        return;
    if (!allowed_primary(request->choice, rules_))
        return;
    if (player.last_class_choice && tick_ - *player.last_class_choice < kClassChoiceCooldownTicks)
        return;
    player.last_class_choice = tick_;
    if (request->choice.primary < arsenal_.size())
        player.selected = request->choice;
}

void ServerGame::prepare_search_player(Player& player, bool survived) {
    if (!survived) {
        player.grenades = 0;
        player.wallet.tactical = GrenadeKind::Frag;
        player.wallet.owned = Wallet{}.owned;
        player.loadout.slot = arsenal_.clamp_slot(4);
    }
    player.loadout.owned = player.wallet.owned;
    restrict_loadout(player);
    player.observing = false;
    player.last_command = {};
    player.bot_state = {};
}

void ServerGame::purchase(Player& player, BuyItem item, eng::IServerTransport& net) {
    if (!allowed_purchase(item, rules_) ||
        !buy(player.wallet, item, player.health, player.grenades, player.arsenal))
        return;
    player.loadout.owned = player.wallet.owned;
    if (const auto slot = purchase_slot(item))
        player.loadout.slot = *slot;
    player.weapon_sequence = player.last_processed_input;
    send_weapon_status(player, net);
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

void ServerGame::step_search(eng::IServerTransport& net) {
    const auto inputs = hold_inputs();
    const auto before = round_.phase;
    // The buy phase assigns a provisional carrier. Possession begins
    // when the round goes live.
    const auto carrier = before == RoundPhase::Live ? round_.carrier : kNoPlayer;
    advance_round(round_, markers_.sites, contestants(), inputs);
    if (round_.carrier != carrier && round_.phase == RoundPhase::Live) {
        // A teammate can recover a dropped bomb on the same tick.
        if (carrier < kMaxPlayers && players_[carrier])
            balance_objective("bomb_dropped", carrier, players_[carrier]->team, round_.number);
        if (round_.carrier < kMaxPlayers && players_[round_.carrier])
            balance_objective("bomb_taken", round_.carrier, players_[round_.carrier]->team,
                              round_.number);
    }
    if (before == RoundPhase::Result) {
        if (round_.ticks != 0)
            return;
        rally_ = {};
        bomb_spotted_ = false;
        // Reuse the overtime pair numbers before the byte wraps. Scores
        // count every win independently and control when the match ends.
        const auto next = round_.number == 254 ? 2 * objectives_.goal - 1 : round_.number + 1;
        restore_cover();
        set_open_doors(0);
        start_round(round_, static_cast<std::uint8_t>(next), rules_.score_limit);
        if (balance_)
            balance_->first = {};  // Includes reserved seats that missed the round.
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (players_[id])
                respawn_player(id, net);
        }
        broadcast_reliable(encode(match_state()), net);
        return;
    }
    if (before == round_.phase)
        return;
    if (round_.actor < kMaxPlayers && players_[round_.actor] &&
        (round_.phase == RoundPhase::Planted || round_.reason == RoundReason::Defused)) {
        ++players_[round_.actor]->stats.objectives;
        balance_objective(round_.phase == RoundPhase::Planted ? "bomb_planted" : "bomb_defused",
                          round_.actor, players_[round_.actor]->team, round_.number);
        challenge_event(
            round_.actor, net,
            {{round_.phase == RoundPhase::Planted ? Metric::BombPlant : Metric::BombDefuse}});
        highlight_.objective(tick_, round_.actor);
        record_mark(false, round_.actor);
        pay(players_[round_.actor]->wallet, 300);
    }
    if (round_.phase == RoundPhase::Result) {
        balance_objective("round_won", kNoPlayer, round_.winner, round_.number);
        if (round_.reason == RoundReason::Detonated) {
            balance_objective("bomb_detonated", kNoPlayer, round_.winner, round_.number);
            explode_cover(round_.bomb, kGrenadeBlastRadius, kGrenadeDamage);
            broadcast_reliable(
                encode(GrenadeExplodedMsg{next_grenade_id_++, kNoPlayer, round_.bomb}), net);
        }
        grenades_.clear();
        rockets_.clear();
        smoke_.clear();
        strikes_ = {};
        sentries_ = {};
        for (auto& slot : players_) {
            if (slot && !slot->observing) {
                pay_round(slot->wallet, slot->team == round_.winner);
                slot->streak.uav_ticks = 0;
            }
        }
        auto& wins = objectives_.scores[static_cast<std::size_t>(round_.winner)];
        ++wins;
        if (search_finished(objectives_.scores[0], objectives_.scores[1], overtime_,
                            rules_.score_limit)) {
            pause_team_ = kNoPlayer;
            end_match(net);
            return;
        }
        if (pause_team_ != kNoPlayer && !pause_ticks_)
            begin_pause(static_cast<Team>(pause_team_));
    }
    broadcast_reliable(encode(match_state()), net);
}

std::optional<glm::vec3> ServerGame::duel_spawn(Team team) const {
    const auto starts = duel_starts(markers_.spawns);
    if (!starts)
        return std::nullopt;
    // Sides swap every round, so neither player keeps the better end.
    const bool swap = (round_.number % 2 == 0) != (team == Team::B);
    return swap ? starts->second : starts->first;
}

void ServerGame::step_duel(eng::IServerTransport& net) {
    const auto before = round_.phase;
    advance_duel(round_, contestants());
    if (before == RoundPhase::Result) {
        if (round_.ticks != 0)
            return;
        restore_cover();
        set_open_doors(0);
        start_duel_round(round_, next_duel_round(round_.number));
        grenades_.clear();
        rockets_.clear();
        smoke_.clear();
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
            if (!players_[id])
                continue;
            players_[id]->observing = false;
            respawn_player(id, net);
        }
        broadcast_reliable(encode(match_state()), net);
        return;
    }
    if (before == round_.phase)
        return;
    if (duel_scored(round_)) {
        balance_objective("round_won", kNoPlayer, round_.winner, round_.number);
        auto& wins = objectives_.scores[static_cast<std::size_t>(round_.winner)];
        ++wins;
        for (auto& slot : players_)
            if (slot && slot->team == round_.winner)
                ++slot->stats.objectives;
        if (duel_finished(objectives_.scores[0], objectives_.scores[1], rules_.score_limit)) {
            end_match(net);
            return;
        }
    }
    broadcast_reliable(encode(match_state()), net);
}

void ServerGame::open_vote() {
    tally_ = {};
    if (rotation_.empty()) {
        tally_.choices.push_back({map_name_, mode(), 0});
        return;
    }
    const auto current = std::min(rotation_index_, rotation_.size() - 1);
    auto options = vote_options(rotation_.size(), current, tick_);
    const bool full = std::all_of(players_.begin(), players_.end(),
                                  [](const auto& p) { return p && !p->is_bot; });
    const auto seats = player_count() + reservation_count();
    const auto eligible = [&](std::size_t i) {
        return (rotation_[i].mode != MatchMode::Survival || !full) &&
               (rotation_[i].mode != MatchMode::Duel || seats <= 2) &&
               (rotation_[i].mode != MatchMode::Zombies || seats <= kMaxZombiePlayers);
    };
    // Preserve the rotation's default winner. Give a featured map one of the
    // other two places even when a large operator rotation would crowd it out.
    const auto featured = std::ranges::find_if(
        options, [&](std::size_t i) { return i >= operator_maps_ && eligible(i); });
    if (featured != options.end() && featured != options.begin())
        std::iter_swap(options.begin() + 1, featured);
    // Keep the scheduled default and featured map. Reserve the third
    // option for a rematch when the current map is still in the pool.
    if (options.size() > 3 && rotation_index_ < rotation_.size() && eligible(current) &&
        rotation_[current].name == map_name_ && rotation_[current].mode == mode()) {
        const auto rematch = std::find(options.begin() + 2, options.end(), current);
        if (rematch != options.end())
            std::iter_swap(options.begin() + 2, rematch);
    }
    for (const auto index : options) {
        const auto& entry = rotation_[index];
        if (!eligible(index))
            continue;
        const auto duplicate = [&](const VoteChoice& choice) {
            return choice.map == entry.name && choice.mode == entry.mode;
        };
        if (std::any_of(tally_.choices.begin(), tally_.choices.end(), duplicate))
            continue;
        vote_maps_[tally_.choices.size()] = index;
        tally_.choices.push_back({entry.name, entry.mode, 0});
        if (tally_.choices.size() == vote_maps_.size())
            break;
    }
}

void ServerGame::handle_vote(std::uint8_t sender, eng::ByteReader& reader,
                             eng::IServerTransport& net) {
    auto& player = *players_[sender];
    const auto vote = read_vote_cast(reader);
    if (!vote) {
        if (++player.bad_messages > kMaxBadMessages)
            net.disconnect(player.peer);
        return;
    }
    if (series_ || phase_ != MatchPhase::Ended || player.is_bot ||
        vote->index >= tally_.choices.size() || player.vote == vote->index)
        return;
    if (player.vote) {
        if (tick_ - player.last_vote_tick < kChatCooldownTicks)
            return;
        --tally_.choices[*player.vote].votes;
    }
    player.vote = vote->index;
    player.last_vote_tick = tick_;
    ++tally_.choices[vote->index].votes;
    broadcast_reliable(encode(tally_), net);
    eng::log::info("Vote: player {} chose option {}", sender, vote->index + 1);
}

void ServerGame::sample_highlight() {
    // Capture one coherent frame after all movement and combat, including
    // the exact final pose of a kill between two scheduled snapshots.
    if (tick_ % kSnapshotDivisor != 0 && !highlight_kill_)
        return;
    highlight_kill_ = false;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        const auto& p = *players_[id];
        highlight_.sample(
            tick_, id, p.name, p.team,
            {0, p.state.position, p.view_yaw, p.view_pitch, p.pose_flags(), p.loadout.slot});
    }
}

void ServerGame::end_match(eng::IServerTransport& net) {
    phase_ = MatchPhase::Ended;
    restart_ticks_ = static_cast<std::uint32_t>(kMatchRestartSeconds * 60.0f);
    const auto state = match_state();
    broadcast_reliable(encode(state), net);

    // A capture or the deciding Search round can end play on the same
    // tick as the highest-scoring kill. Reveal the saved views only now.
    highlight_.finish_tick(tick_);
    if (const auto& clip = highlight_.best()) {
        const auto bytes = encode(*clip);
        broadcast_reliable(bytes, net);
        eng::log::info("Play of the Game: player {}, {} points, {} ticks, {} bytes", clip->hero,
                       clip->score, clip->duration_ticks, bytes.size());
    }

    // Freeze the results while the vote is open. A late join gets exactly
    // the same rows even if a player disconnects or their slot is reused.
    summary_ = {};
    std::uint16_t top_kills = 0;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id])
            continue;
        const auto& player = *players_[id];
        auto row = player.stats;
        row.id = id;
        row.name = player.name;
        row.team = player.team;
        row.damage = static_cast<std::uint32_t>(std::lround(player.damage_dealt));
        if (mode() == MatchMode::GunGame) {
            row.objectives = static_cast<std::uint16_t>(objectives_.state.rungs[id] + 1);
            summary_.winner = gun_winner_;
        } else if (mode() == MatchMode::Ffa) {
            if (row.kills > top_kills) {
                top_kills = row.kills;
                summary_.winner = id;
            } else if (row.kills == top_kills) {
                summary_.winner = kNoPlayer;
            }
        }
        summary_.rows.push_back(std::move(row));
    }
    if (party_mode(mode()))
        summary_.winner = party_winner_;
    else if (mode() == MatchMode::Zombies) {
        summary_.exfil_complete = economy_.exfil_complete;
        summary_.escaped_mask = economy_.escaped_mask;
        summary_.winner = static_cast<std::uint8_t>(summary_.escaped_mask ? Team::A : Team::B);
    } else if (mode() == MatchMode::Survival)
        summary_.winner = static_cast<std::uint8_t>(Team::B);
    else if (!free_for_all(mode()) && state.score_a != state.score_b)
        summary_.winner =
            static_cast<std::uint8_t>(state.score_a > state.score_b ? Team::A : Team::B);
    flush_balance();
    award_accolades(summary_);
    for (const auto& entry : entrants_)
        if (entry && entry->id != kNoPlayer)
            rate_entrant(*entry, !players_[entry->id]);
    entrants_ = {};
    forfeits_.clear();
    credit_profiles(net);
    broadcast_reliable(encode(summary_), net);
    eng::log::info("Match summary: {} players, winner {}", summary_.rows.size(), summary_.winner);
    if (!series_) {
        open_vote();
        broadcast_reliable(encode(tally_), net);
        eng::log::info("Vote opened: {} choices", tally_.choices.size());
    }
    if (stats_) {
        save_stats();
        broadcast_reliable(encode(leaderboard()), net);
    }
}

void ServerGame::update_match(eng::IServerTransport& net) {
    if (phase_ == MatchPhase::Warmup) {
        if (hold_warmup_ || (party_mode(mode()) && player_count() < 2))
            return;
        if (ready_up_) {
            restart_match(net);
            return;
        }
        bool human_a = false;
        bool human_b = false;
        for (const auto& slot : players_) {
            if (!slot || slot->is_bot)
                continue;
            if (free_for_all(mode()) || party_mode(mode()) || slot->team == Team::A)
                human_a = true;
            if (free_for_all(mode()) || party_mode(mode()) || slot->team == Team::B)
                human_b = true;
        }
        const auto previous = warmup_.seconds();
        if (warmup_.advance(human_a, human_b || (coop_mode(mode()) && human_a)))
            restart_match(net);
        else if (previous != warmup_.seconds())
            broadcast_reliable(encode(match_state()), net);
        return;
    }
    if (phase_ == MatchPhase::Playing) {
        if (timed_rules(mode())) {
            // Preserve the public clock exactly. Custom games up to 30 minutes
            // count ticks to avoid accumulating seconds of floating-point drift.
            if (rules_.time_limit == HouseRules{}.time_limit)
                match_remaining_ -= kTickSeconds;
            else {
                ++match_ticks_;
                const auto limit = static_cast<std::uint32_t>(rules_.time_limit * kTickRate);
                match_remaining_ = static_cast<float>(limit - match_ticks_) * kTickSeconds;
            }
        }
        if (match_remaining_ <= 0.0f)
            end_match(net);
    } else if (((!hold_intermission_ && !series_) || restart_ticks_ > 1) && --restart_ticks_ == 0) {
        restart_match(net);
    }
    if (tick_ % 60 == 0)
        broadcast_reliable(encode(match_state()), net);
}

void ServerGame::set_map_rotation(std::vector<MapGeometry> rotation) {
    // Check the whole list before replacing a working rotation. The same
    // file may appear several times, each with different requirements.
    for (const auto& entry : rotation) {
        if (!supports_rules(rules_, entry.mode, arsenal_.size()))
            throw std::invalid_argument("Rotation contains a mode incompatible with house rules");
        require_markers(entry.name, entry.markers, entry.mode);
        if ((entry.mode == MatchMode::GunGame || party_mode(entry.mode)) &&
            arsenal_.size() < kMaxWeapons)
            throw std::invalid_argument("Gun Game and party modes need the complete arsenal");
    }
    std::size_t current = 0;
    if (!rotation.empty()) {
        while (current < rotation.size() && rotation[current].name != map_name_) {
            ++current;
        }
        if (current == rotation.size()) {
            throw std::invalid_argument("rotation omits current map " + map_name_);
        }
        require_markers(map_name_, markers_, rotation[current].mode);
        objectives_.reset(rotation[current].mode, markers_.objectives, rules_.score_limit);
    }
    rotation_ = std::move(rotation);
    operator_maps_ = rotation_.size();
    rotation_index_ = current;
    rotation_nav_.clear();
    for (MapGeometry& geometry : rotation_) {
        configure_jump_pads(geometry.markers.traversal, move_);
        // The current map's grid already exists; the rest are built now, so
        // the handover tick does not pay for them.
        rotation_nav_.push_back(
            geometry.name == map_name_
                ? nav_
                : build_nav(geometry.meshes, geometry.name, geometry.markers.traversal, move_));
    }
    if (rotation_.size() > 1) {
        eng::log::info("Map rotation: {} maps, currently {}", rotation_.size(), map_name_);
    }
}

const std::string& ServerGame::shared_json() const {
    static const std::string empty;
    return shared_json_ ? *shared_json_ : empty;
}

void ServerGame::set_featured_maps(std::vector<MapGeometry> featured, eng::IServerTransport* net) {
    // A public game always has a permanent operator rotation, even for one arena.
    if (!operator_maps_)
        return;
    rotation_.resize(operator_maps_);
    rotation_nav_.resize(operator_maps_);
    // A Duel-only room has no unrestricted map to return to after a
    // larger match. Retain its two-seat rotation when the library changes.
    if (std::ranges::all_of(rotation_,
                            [](const auto& entry) { return entry.mode == MatchMode::Duel; }))
        return;
    for (auto& entry : featured) {
        // MapLibrary validated the geometry at publication. This particular room
        // may still have different weapon availability or movement rules.
        if (!entry.custom || !entry.shared_json || entry.shared_json->empty() ||
            entry.shared_json->size() > kBoxMapBytes ||
            custom_map_path(*entry.shared_json) != entry.name || entry.mode == MatchMode::Duel ||
            !supports_rules(rules_, entry.mode, arsenal_.size()) ||
            marker_error(entry.markers, entry.mode) ||
            std::ranges::find(entry.custom->modes, entry.mode) == entry.custom->modes.end() ||
            ((entry.mode == MatchMode::GunGame || party_mode(entry.mode)) &&
             arsenal_.size() < kMaxWeapons))
            continue;
        configure_jump_pads(entry.markers.traversal, move_);
        rotation_nav_.push_back(
            build_nav(entry.meshes, entry.name, entry.markers.traversal, move_));
        rotation_.push_back(std::move(entry));
    }

    // Never replace the live world or its byte payload mid-match. If the current
    // feature disappeared, the sentinel means the next map is the first operator
    // arena, even when that arena is now the only entry.
    if (shared_json_) {
        rotation_index_ = operator_maps_;
        while (rotation_index_ < rotation_.size() && rotation_[rotation_index_].name != map_name_)
            ++rotation_index_;
    }
    if (phase_ != MatchPhase::Ended || series_)
        return;

    // Votes are indices on the wire. Remap ballots by map and mode so removal
    // never transfers votes to the next row or leaves a dangling player index.
    auto previous = std::move(tally_.choices);
    open_vote();
    for (auto& slot : players_) {
        if (!slot || !slot->vote)
            continue;
        const auto& old = previous[*slot->vote];
        slot->vote.reset();
        for (std::size_t i = 0; i < tally_.choices.size(); ++i) {
            auto& choice = tally_.choices[i];
            if (choice.map == old.map && choice.mode == old.mode) {
                slot->vote = static_cast<std::uint8_t>(i);
                ++choice.votes;
                break;
            }
        }
    }
    if (net)
        broadcast_reliable(encode(tally_), *net);
}

bool ServerGame::advance_map(eng::IServerTransport& net) {
    if (rotation_.empty() || (rotation_.size() == 1 && rotation_index_ == 0)) {
        return false;
    }
    rotation_index_ = vote_maps_[winning_option(tally_)];
    const MapGeometry& next = rotation_[rotation_index_];

    // Rebuild the collision world. Move-assigning a fresh PhysicsWorld drops
    // every body of the old one in one step; adding to the existing world
    // would stack two arenas on top of each other.
    world_ = eng::PhysicsWorld{};
    cover_collision_.install(world_, next.markers.breakables);
    if (next.mode == MatchMode::Zombies)
        barrier_collision_.install(world_, next.markers);
    if (next.custom)
        add_box_collision(world_, *next.custom);
    else
        game::add_map_collision(world_, next.meshes);
    nav_ = rotation_nav_[rotation_index_];
    nav_.set_open_doors(0);
    nav_.block_breakables(next.markers.breakables, 0);
    flow_.unlink();

    markers_ = next.markers;
    door_collision_.install(world_, markers_.traversal.doors);
    sync_lifts(world_, markers_.traversal, tick_);
    map_name_ = next.name;
    shared_json_ = next.shared_json;
    objectives_.reset(next.mode, markers_.objectives, rules_.score_limit);
    next_spawn_ = 0;

    // EVERY controller referenced the old world and is now pointing at freed
    // Jolt bodies. They have to be rebuilt before anything steps, which is
    // why this runs before the respawns in restart_match rather than after.
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id]) {
            continue;
        }
        const glm::vec3 spawn = pick_spawn(players_[id]->team);
        players_[id]->state = PlayerState{};
        players_[id]->state.position = spawn;
        players_[id]->controller = std::make_unique<eng::CharacterController>(world_, spawn);
        // Position history describes a map that no longer exists; rewinding
        // into it would lag-compensate against the old arena's geometry.
        players_[id]->history = PositionHistory{};
        players_[id]->trail = ViewTrail{};
        // So does a route: its points are places in the old arena.
        players_[id]->bot_state.route = BotRoute{};
        players_[id]->bot_state.last_seen_id = kNoPlayer;
    }

    // Told BEFORE any snapshot of the new arena: a client that stepped its
    // prediction through the old collision using new positions would fall
    // through the floor.
    if (shared_json_)
        for (const auto& chunk : map_chunks(*shared_json_))
            broadcast_reliable(encode(chunk), net);
    broadcast_reliable(encode(MapChangeMsg{map_name_}), net);
    eng::log::info("Map rotated to '{}'", map_name_);
    return true;
}

void ServerGame::restart_match(eng::IServerTransport& net) {
    held_ = {};
    restore_cover();
    set_open_doors(0);
    highlight_.clear();
    highlight_kill_ = false;
    const bool rotate = phase_ == MatchPhase::Ended;
    if (rotate)
        previous_reports_ = reports_;
    reports_.clear();
    reviewed_ = false;
    aim_ = {};
    reported_.reset();
    if (rotate) {
        const auto& winner = tally_.choices[winning_option(tally_)];
        eng::log::info("Vote won by {}:{} with {} votes", winner.map, match_mode_name(winner.mode),
                       winner.votes);
    }
    const auto previous_mode = mode();
    const bool was_survival = coop_mode(previous_mode);
    const bool next_survival =
        rotate ? coop_mode(tally_.choices[winning_option(tally_)].mode) : was_survival;
    // Neither fixed filler bots nor wave enemies can change roles on rotation.
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        if (players_[id] &&
            (players_[id]->invader || (next_survival && !was_survival && players_[id]->is_bot)))
            drop_player(id, net);
    next_grenade_id_ = 1;
    survival_ = {};
    spawned_ = 0;
    clear_zombies();
    phase_ = rotate && warmup_enabled_ ? MatchPhase::Warmup : MatchPhase::Playing;
    warmup_ = {};
    hold_warmup_ = ready_up_ || series_;
    pause_team_ = kNoPlayer;
    pause_ticks_ = 0;
    match_ticks_ = 0;
    match_remaining_ = static_cast<float>(rules_.time_limit);
    team_kills_ = {};
    start_round(round_, 1, mode() == MatchMode::Search ? rules_.score_limit : std::uint16_t{0});
    // Between matches is the only safe moment to move somebody: a 3v2 for the
    // rest of a round beats being teleported onto the other side mid-fight.
    // Before advance_map, because the spawn each player is re-seated at is
    // chosen from the team they are on.
    if (!next_survival) {
        const auto next_mode = rotate ? tally_.choices[winning_option(tally_)].mode : mode();
        if (stats_ && !free_for_all(next_mode) && !party_mode(next_mode))
            split_teams(net);
        else if (!series_)
            rebalance_teams();
    } else
        for (auto& player : players_)
            if (player)
                player->team = Team::A;
    // Rotate first: advance_map re-seats every controller in the new world,
    // and respawn_player below steps a controller.
    grenades_.clear();
    rockets_.clear();
    smoke_.clear();
    strikes_ = {};
    sentries_ = {};
    party_started_ = false;
    infection_ticks_ = kInfectionTicks;
    lone_ticks_ = 0;
    party_winner_ = kNoPlayer;
    gun_winner_ = kNoPlayer;
    rally_ = {};
    bomb_spotted_ = false;
    if (!rotate || !advance_map(net)) {
        objectives_.reset(mode(), markers_.objectives, rules_.score_limit);
    }
    // Only now is the next match's mode known.
    if (mode() == MatchMode::Duel)
        start_duel_round(round_, 1);
    // Between matches, not on the first tick of round 1.
    if (mode() == MatchMode::Zombies)
        reset_zombie_economy();
    else {
        economy_ = {};
        perk_order_ = {};
    }
    pickup_ticks_.assign(markers_.pickups.size(), 0);
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        if (!players_[id]) {
            continue;
        }
        auto& player = *players_[id];
        player.wallet = {};
        if (round_mode(mode()))
            player.alive = false;
        player.observing = false;
        player.streak = {};
        player.stats = {};
        player.human_streak = 0;
        player.recent_kills = {};
        player.human_kill = false;
        player.ping_budget = {};
        player.snapshots = {};
        player.damage_dealt = 0;
        player.vote.reset();
        player.last_command = {};
        // New matches cannot inherit the previous round's aim, crouched
        // controller shape or queued bot decisions.
        player.view_yaw = 0;
        player.view_pitch = 0;
        player.last_class_choice.reset();
        player.starved_ticks = 0;
        player.input_packets_this_second = 0;
        player.view_tick = player.pending.empty() ? 0 : player.view_tick;
        player.bot_state = {};
        broadcast_reliable(encode(ScoreUpdateMsg{id, 0, 0}), net);
        respawn_player(id, net);
        player.controller =
            std::make_unique<eng::CharacterController>(world_, player.state.position);
    }
    broadcast_reliable(encode(match_state()), net);
    track_entrants();
    // Survival and Zombies each have their own table.
    if (stats_ && previous_mode != mode() && (coop_mode(previous_mode) || coop_mode(mode())))
        broadcast_reliable(encode(leaderboard()), net);
    if (phase_ == MatchPhase::Playing && (replay_sink_ || review_sink_ || !replay_path_.empty()))
        begin_replay(true);
    summary_ = {};
    tally_ = {};
    eng::log::info("Match restarted: {}", phase_ == MatchPhase::Warmup ? "Warmup" : "Playing");
}

}  // namespace game
