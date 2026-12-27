#include "game/client/net_client.h"

#include <algorithm>
#include <utility>

#include "engine/core/log.h"
#include "game/client/library_state.h"
#include "game/client/update_retry.h"
#include "game/shared/box_map.h"
#include "game/shared/cosmetics.h"
#include "game/shared/party.h"
#include "game/shared/weapon.h"
#if defined(__EMSCRIPTEN__)
#include "game/client/rtc_transport.h"
#endif

namespace game {

namespace {

// An "rtc://" address selects the WebRTC transport, signalling over the ws://
// form of the same URL; "rtcs://" pairs with wss://. Same spirit as the
// existing ws:// / wss:// convention -- the address says which transport to
// use, so trying one against a given server needs no new UI and no rebuild.
//
// The dispatch lives here rather than in eng::make_client_transport because
// the WebRTC path needs the game's protocol to encode signalling, and engine/
// must not depend on game/.
std::unique_ptr<eng::IClientTransport> open_transport(const std::string& host, std::uint16_t port) {
#if defined(__EMSCRIPTEN__)
    constexpr std::string_view kRtc = "rtc://";
    constexpr std::string_view kRtcs = "rtcs://";
    if (host.starts_with(kRtc) || host.starts_with(kRtcs)) {
        const bool secure = host.starts_with(kRtcs);
        const std::string rest = host.substr(secure ? kRtcs.size() : kRtc.size());
        return make_rtc_client_transport((secure ? "wss://" : "ws://") + rest);
    }
#endif
    return eng::make_client_transport(host, port);
}

}  // namespace

std::optional<NetClient> NetClient::connect(const std::string& host, std::uint16_t port,
                                            ClientHello hello) {
    auto transport = open_transport(host, port);
    if (!transport) {
        return std::nullopt;
    }
    return attach(std::move(transport), std::move(hello));
}

NetClient NetClient::attach(std::unique_ptr<eng::IClientTransport> transport, ClientHello hello) {
    NetClient client{std::move(transport)};
    client.hello_ = std::move(hello);
    if (client.hello_.name.empty() || client.hello_.name.size() > kMaxNameLength) {
        client.hello_.name = "player";
    }
    return client;
}

const char* NetClient::state_name() const {
    switch (state_) {
        case State::Connecting:
            return "connecting";
        case State::AwaitingWelcome:
            return "awaiting welcome";
        case State::InGame:
            return "in game";
        case State::Rejected:
            return "rejected";
        case State::Disconnected:
            return "disconnected";
    }
    return "?";
}

std::string NetClient::rejection_message() const {
    if (!moderation_.removal().empty())
        return moderation_.removal();
    if (reject_reason_ == RejectReason::Banned)
        return "You are banned from this server.";
    if (reject_reason_ == RejectReason::ProfileInUse)
        return "This profile is already playing. Disconnect the other session first.";
    if (reject_reason_ == RejectReason::BadProfile)
        return "Invalid profile code. Restore it under Settings / Profile.";
    if (reject_reason_ == RejectReason::ServerFull)
        return capacity_message(hello_.room, spectator());
    if (reject_reason_ == RejectReason::VersionMismatch)
        return "Incompatible version. Update the client or reload the game.";
    if (!hello_.room.empty()) {
        if (reject_reason_ == RejectReason::RoomNotFound)
            return "Room " + hello_.room +
                   " expired or is unavailable. Check the server or request a new invite.";
    }
    return std::string("Server rejected the connection: ") + reject_reason_name(reject_reason_);
}

std::uint8_t NetClient::chamber_lives(std::uint8_t id) const {
    const auto it = scores_.find(id);
    return it == scores_.end() ? kChamberLives : lives_left(it->second.deaths);
}

std::uint16_t NetClient::chamber_contenders() const {
    // Include players between lives, even when hidden from the latest snapshot.
    return static_cast<std::uint16_t>(
        std::count_if(scores_.begin(), scores_.end(),
                      [](const auto& row) { return lives_left(row.second.deaths) != 0; }));
}

void NetClient::apply_room_settings(const RoomSettingsMsg& settings) {
    // During play the host may still toggle spectators. The server checks
    // which other edits are allowed at this point in the series.
    if (state_ != State::InGame || !room_owner_)
        return;
    eng::ByteWriter writer;
    write(writer, settings);
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

const PartyMember* NetClient::my_party_member() const {
    const auto self = players_.find(my_id_);
    if (self == players_.end() || !self->second.peer)
        return nullptr;
    for (const auto& member : party_.members)
        if (member.peer == self->second.peer)
            return &member;
    return nullptr;
}

void NetClient::party_action(PartyAction action) {
    if (state_ != State::InGame || spectator() || (!hello_.create_private && hello_.room.empty()))
        return;
    eng::ByteWriter writer;
    write(writer, PartyActionMsg{action});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

void NetClient::competition_action(CompetitionAction action, std::uint8_t map) {
    if (state_ != State::InGame || spectator() || (!hello_.create_private && hello_.room.empty()))
        return;
    eng::ByteWriter writer;
    write(writer, CompetitionActionMsg{action, map});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

bool NetClient::upload_map(const BoxMap& map, const RoomSettingsMsg& settings) {
    if (state_ != State::InGame || !room_owner_ || match_phase_ == MatchPhase::Playing ||
        std::find(map.modes.begin(), map.modes.end(), settings.mode) == map.modes.end() ||
        !validate_box_map(map).empty())
        return false;
    const auto json = write_box_map(map);
    if (json.empty() || json.size() > kBoxMapBytes)
        return false;
    send_map_chunks(json);
    auto request = settings;
    request.map = custom_map_path(json);
    apply_room_settings(request);
    return true;
}

void NetClient::send_map_chunks(std::string_view json) {
    for (const auto& chunk : map_chunks(json)) {
        eng::ByteWriter writer;
        write(writer, chunk);
        transport_->send(writer.data(), eng::NetChannel::Reliable, true);
    }
}

void NetClient::send_library_request(const LibraryRequestMsg& request) {
    eng::ByteWriter writer;
    write(writer, request);
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

bool NetClient::request_library(const LibraryRequestMsg& request) {
    if (state_ != State::InGame || request.action == LibraryAction::Publish ||
        !library_.begin(request, moderation_.admin()))
        return false;
    send_library_request(request);
    return true;
}

bool NetClient::publish_map(const BoxMap& map) {
    if (state_ != State::InGame || !room_owner_ || match_phase_ == MatchPhase::Playing ||
        !validate_box_map(map).empty())
        return false;
    const auto json = write_box_map(map);
    if (json.empty() || json.size() > kBoxMapBytes)
        return false;
    const LibraryRequestMsg request{LibraryAction::Publish, custom_map_path(json)};
    if (!library_.begin(request, moderation_.admin()))
        return false;
    send_map_chunks(json);
    send_library_request(request);
    return true;
}

bool NetClient::install_map(std::string_view path) {
    custom_map_.reset();
    if (!path.starts_with(kCustomMapPrefix)) {
        download_ = {};
        return true;
    }
    custom_map_ = take_checked_map(download_, path);
    if (custom_map_)
        return true;
    eng::log::warn("Missing or invalid custom map");
    state_ = State::Disconnected;
    pending_map_change_.reset();
    return false;
}

void NetClient::choose_class(PlayerClass choice) {
    // Coalesce rapid cycling and menu edits. Only the final choice should
    // leave the client once the server's rate limit clears.
    if (state_ != State::InGame)
        return;
    pending_class_ = choice;
    // Retain menu edits until the player can use a class again.
    if (paused() || fixed_loadout())
        return;
    if (last_class_tick_ &&
        latest_server_tick_ - *last_class_tick_ < kClassChoiceCooldownTicks + kSnapshotDivisor)
        return;
    eng::ByteWriter writer;
    write(writer, ClassChoiceMsg{choice});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
    hello_.player_class = choice;
    last_class_tick_ = latest_server_tick_;
    pending_class_.reset();
}

void NetClient::clear_death_view() {
    kill_cam_.clear();
    kill_cam_killer_ = kNoPlayer;
    death_recap_.reset();
    recap_name_.clear();
}

void NetClient::poll() {
    for (auto& [id, player] : players_) {
        player.new_track = false;
    }
    std::vector<eng::NetEvent> events;
    transport_->poll(events);
    for (const eng::NetEvent& event : events) {
        switch (event.type) {
            case eng::NetEvent::Type::Connected: {
                eng::log::info("Connected; sending hello as '{}'", hello_.name);
                eng::ByteWriter writer;
                write(writer, hello_);
                transport_->send(writer.data(), eng::NetChannel::Reliable, true);
                state_ = State::AwaitingWelcome;
                break;
            }
            case eng::NetEvent::Type::Disconnected:
                lost_connection_ = lost_connection_ || state_ == State::InGame;
                eng::log::warn("Disconnected from server");
                state_ = (state_ == State::Rejected) ? State::Rejected : State::Disconnected;
                break;
            case eng::NetEvent::Type::Message:
                handle_message(event.data);
                break;
        }
    }
    if (state_ != State::InGame) {
        clear_death_view();
        party_ = {};
    }
    if (pending_class_ && !fixed_loadout())
        choose_class(*pending_class_);
}

void NetClient::advance_effects(float dt) {
    moderation_.advance(dt);
    library_.advance(dt);
    if (paused())
        return;
    flash_left_ = std::max(0.0f, flash_left_ - dt);
    rockets_.advance(dt);
}

float NetClient::flash_strength() const {
    // Full strength for the first half, then a linear recovery.
    return std::min(flash_peak_, 2.0f * flash_left_ / (kFlashTicks * kTickSeconds));
}

void NetClient::handle_message(const std::vector<std::uint8_t>& data) {
    eng::ByteReader reader{{data.data(), data.size()}};
    const auto type = read_message_type(reader);
    if (!type) {
        eng::log::warn("Server sent an unknown message type; ignoring");
        return;
    }
    switch (*type) {
        case MessageType::AdminPage:
            if (auto page = read_admin_page(reader))
                moderation_.receive(std::move(*page));
            break;
        case MessageType::ModerationNotice:
            if (const auto notice = read_moderation_notice(reader)) {
                moderation_.receive(*notice);
                if (!moderation_.removal().empty()) {
                    eng::log::info("{}", moderation_.removal());
                    state_ = State::Disconnected;
                }
            }
            break;
        case MessageType::LibraryPage:
            if (auto page = read_library_page(reader))
                library_.receive(std::move(*page));
            break;
        case MessageType::LibraryResult:
            if (const auto result = read_library_result(reader))
                library_.receive(*result, download_);
            break;
        case MessageType::MapChunk:
            // A reliable welcome, rotation or download result commits these.
            download_.receive(reader);
            break;
        case MessageType::RoomInfo: {
            if (auto info = read_room_info(reader)) {
                eng::log::info("Private room {} ({})", info->code, info->owner ? "host" : "guest");
                room_owner_ = info->owner;
                room_settings_ = info->settings;
                pending_room_info_ = std::move(info);
            }
            break;
        }
        case MessageType::PartyState: {
            if (state_ == State::InGame && !spectator() &&
                (hello_.create_private || !hello_.room.empty())) {
                if (auto update = read_party_state(reader)) {
                    // A later roster or disconnect in the same poll must not
                    // swallow a group departure before the menu handles it.
                    party_return_ = party_return_ || update->return_to_lobby;
                    party_ = std::move(*update);
                }
            }
            break;
        }
        case MessageType::CompetitionState: {
            if (auto update = read_competition_state(reader)) {
                if (paused() != (update->pause_ticks != 0))
                    pause_reset_ = true;
                competition_ = std::move(*update);
                if (competition_.stage != SeriesStage::Off)
                    vote_choices_.clear();
            }
            break;
        }
        case MessageType::ServerWelcome: {
            if (const auto welcome = read_server_welcome(reader)) {
                if ((welcome->player_id == kNoPlayer) != spectator()) {
                    state_ = State::Disconnected;
                    return;
                }
                if (state_ == State::InGame) {
                    // resume_players assigns new IDs after any bots. Other
                    // humans' reliable PlayerJoined messages arrive in old
                    // slot order, even if two people have the same name.
                    auto next = attach(std::move(transport_), std::move(hello_));
                    next.pending_class_ = pending_class_;
                    next.party_return_ = party_return_;
                    next.library_ = std::move(library_);
                    next.download_ = std::move(download_);
                    next.moderation_ = std::move(moderation_);
                    next.moderation_.reset_room();
                    for (const auto& [id, player] : players_) {
                        if (id != my_id_ && !player.bot && !player.name.empty())
                            next.resumed_mutes_.push_back(muted(id));
                    }
                    *this = std::move(next);
                    room_reset_ = true;
                }
                if (!install_map(welcome->map))
                    return;
                my_id_ = welcome->player_id;
                loadout_reset_pending_ = true;
                const auto spawn = restricted_weapons(class_weapons(hello_.player_class),
                                                      hello_.player_class.primary, welcome->rules);
                owned_ = spawn.owned;
                active_class_ = hello_.player_class;
                perk_ = hello_.player_class.perk;
                quickdraw_ = perk_ == Perk::Quickdraw;
                zombie_perks_ = 0;
                upgrades_ = 0;
                self_slot_ = spawn.slot;
                snapshots_ = {};
                snapshot_loss_ = {};
                latest_server_tick_ = welcome->server_tick;
                server_map_ = welcome->map;
                my_team_ = welcome->team;
                match_mode_ = welcome->mode;
                rules_ = welcome->rules;
                self_health_ = 100.0f * rules_.health_scale;
                state_ = State::InGame;
                if (!spectator()) {
                    players_[my_id_].name = hello_.name;
                    players_[my_id_].team = my_team_;
                }
                eng::log::info("Welcome: player {} on '{}' (tick {}, {} Hz / {} Hz snapshots)",
                               welcome->player_id, welcome->map, welcome->server_tick,
                               welcome->tick_rate, welcome->snapshot_rate);
            }
            break;
        }
        case MessageType::VoiceFrame: {
            if (auto frame = read_voice_frame(reader);
                frame && frame->player_id != my_id_ && players_.contains(frame->player_id)) {
                voice_->receive(std::move(*frame));
            }
            break;
        }
        case MessageType::VoiceMute:
            break;  // only clients send these
        case MessageType::SprayPlaced: {
            if (const auto spray = read_spray_placed(reader); spray && sprays_.size() < kMaxPlayers)
                sprays_.push_back(*spray);
            break;
        }
        case MessageType::Ping: {
            if (const auto ping = read_ping(reader); ping && !muted(ping->player)) {
                pings_.push_back(*ping);
            }
            break;
        }
        case MessageType::ChatMessage: {
            if (const auto chat = read_chat_message(reader)) {
                if (chat->sender == kNoPlayer) {
                    if (is_update_notice(*chat)) {
                        updating_ = true;
                        eng::log::info("{}", chat->text);
                    }
                    chat_lines_.push_back({kNoPlayer, spectator() ? "" : "Server", chat->text});
                } else if (!muted(chat->sender)) {
                    const auto it = players_.find(chat->sender);
                    chat_lines_.push_back(
                        {chat->sender, it != players_.end() ? it->second.name : std::string("?"),
                         chat->text});
                }
            }
            break;
        }
        case MessageType::MapChange: {
            if (const auto change = read_map_change(reader)) {
                eng::log::info("Server rotated the map to '{}'", change->map);
                // server_map_ moves with it, or the client's own
                // "am I on the right map?" check would fire on the next
                // frame using the map named in a welcome from ago.
                if (!install_map(change->map))
                    return;
                clear_death_view();
                server_map_ = change->map;
                has_match_state_ = false;
                pending_map_change_ = change->map;
                snapshots_ = {};
                snapshot_loss_ = {};
                broken_.reset();
                open_doors_ = 0;
                door_count_ = kMaxDoors;  // Validate against new markers once the map loads.
                highlight_.reset();
                for (auto& [id, player] : players_) {
                    player.seen_in_snapshot = false;
                    player.history = {};
                }
                objectives_ = {};
                round_ = {};
                survival_ = {};
                economy_ = {};
                zombie_boss_ = {};
                acid_.clear();
                zombie_tracks_.clear();
                grenades_.clear();
                rockets_ = {};
                rocket_blasts_.clear();
                smoke_clouds_.clear();
                flash_left_ = 0;
                money_ = 0;
                owned_ = 0;
                zombie_perks_ = 0;
                upgrades_ = 0;
                objective_events_.clear();
                pings_.clear();
                sprays_.clear();
                pickup_ticks_.clear();
                streak_ = 0;
                rewards_ = 0;
                uav_ticks_ = 0;
                strikes_.clear();
                sentries_.clear();
            }
            break;
        }
        case MessageType::ObjectiveEvent: {
            if (const auto event = read_objective_event(reader)) {
                objective_events_.push_back(*event);
            }
            break;
        }
        case MessageType::RocketExploded: {
            if (const auto blast = read_rocket_exploded(reader)) {
                rockets_.explode(*blast);
                last_blast_ = blast->position;
                rocket_blasts_.push_back(*blast);
            }
            break;
        }
        case MessageType::GrenadeState: {
            if (const auto m = read_grenade_state(reader)) {
                grenades_ = m->grenades;
            }
            break;
        }
        case MessageType::GrenadeExploded: {
            if (const auto m = read_grenade_exploded(reader)) {
                // Remove it here rather than waiting for the next state
                // message: that one only arrives if other grenades are still
                // in the air, so a lone grenade would otherwise hang in the
                // world at the point it went off.
                std::erase_if(grenades_,
                              [&](const GrenadeStateMsg::Live& g) { return g.id == m->id; });
                if (m->kind == GrenadeKind::Smoke) {
                    smoke_clouds_.push_back({m->position, m->tick});
                }
                if (m->kind == GrenadeKind::Frag)
                    last_blast_ = m->position;
                grenade_blasts_.push_back(*m);
            }
            break;
        }
        case MessageType::Flashed: {
            if (const auto m = read_flashed(reader); m && m->intensity > flash_strength()) {
                flash_peak_ = m->intensity;
                flash_left_ = flash_peak_ * kFlashTicks * kTickSeconds;
            }
            break;
        }
        case MessageType::ChatSend:
            break;  // client-to-server only; a server sending this is broken
        case MessageType::ProfileProgress: {
            if (const auto progress = read_profile_progress(reader)) {
                const auto it = players_.find(progress->player_id);
                if (it != players_.end() && !it->second.bot) {
                    it->second.xp = progress->xp;
                    if (progress->player_id == my_id_)
                        results_.observe_xp(progress->xp);
                    it->second.best_wave = progress->best_wave;
                    it->second.best_round = progress->best_round;
                    it->second.tier = progress->tier;
                    it->second.badge = progress->badge;
                    it->second.equipped = progress->equipped;
                    it->second.owned = progress->owned;
                    // Challenge XP may cross a level before the match payout.
                    if (progress->player_id == my_id_ && progress->level_up)
                        level_up_ = true;
                }
            }
            break;
        }
        case MessageType::ChallengeProgress: {
            if (const auto update = read_challenge_progress(reader); update && !spectator()) {
                challenges_.receive(*update);
                results_.observe_challenges(update->progress);
            }
            break;
        }
        case MessageType::Leaderboard: {
            if (auto board = read_leaderboard(reader)) {
                leaderboard_ = std::move(*board);
                eng::log::info("Leaderboard: {} career records, {} ranked",
                               leaderboard_.entries.size(), leaderboard_.rated.size());
            }
            break;
        }
        case MessageType::DeathRecap: {
            // The private packet can arrive on either side of PlayerDied.
            if (const auto recap = read_death_recap(reader);
                recap && state_ == State::InGame && !spectator()) {
                death_recap_ = *recap;
                recap_name_ =
                    recap->source == KillSource::Zombie ? "Zombie" : player_name(recap->killer);
            }
            break;
        }
        case MessageType::KillCam: {
            if (const auto cam = read_kill_cam(reader)) {
                kill_cam_ = cam->samples;
                kill_cam_killer_ = cam->killer;
                eng::log::info("Killcam: {} samples from player {}", kill_cam_.size(), cam->killer);
            }
            break;
        }
        case MessageType::ServerReject: {
            if (const auto reject = read_server_reject(reader)) {
                if (!updating_ || reject->reason != RejectReason::ServerFull)
                    eng::log::error("Server rejected connection: {}",
                                    reject_reason_name(reject->reason));
                reject_reason_ = reject->reason;
                state_ = State::Rejected;
            }
            break;
        }
        case MessageType::PlayerJoined: {
            if (const auto joined = read_player_joined(reader)) {
                if (joined->player_id == my_id_) {
                    hello_.name = joined->name;
                    my_team_ = joined->team;
                }
                auto& player = players_[joined->player_id];
                if (player.peer != joined->peer)
                    moderation_.roster_changed();
                player.peer = joined->peer;
                player.name = joined->name;
                player.team = joined->team;
                player.bot = joined->bot;
                scores_.try_emplace(joined->player_id);
                if (!joined->bot && joined->player_id != my_id_ && !resumed_mutes_.empty()) {
                    if (resumed_mutes_.front() && !muted(joined->player_id))
                        toggle_mute(joined->player_id);
                    resumed_mutes_.pop_front();
                }
                eng::log::info("Player {} '{}' joined", joined->player_id, joined->name);
            }
            break;
        }
        case MessageType::PlayerLeft: {
            if (const auto left = read_player_left(reader)) {
                voice_->forget(left->player_id);
                moderation_.roster_changed();
                scores_.erase(left->player_id);
                if (const auto it = players_.find(left->player_id); it != players_.end()) {
                    eng::log::info("Player {} '{}' left", left->player_id, it->second.name);
                    players_.erase(it);
                }
            }
            break;
        }
        case MessageType::Snapshot: {
            if (state_ != State::InGame)
                return;
            auto snapshot =
                read_snapshot_delta(reader, snapshots_.frames(), my_id_, rules_, door_count_);
            // A pause freezes the tick. Allow repeated frames for players
            // joining or leaving, including our first pose after a reconnect.
            if (!snapshot || snapshot->server_tick < latest_server_tick_ ||
                (snapshot->server_tick == latest_server_tick_ && !paused())) {
                return;  // stale, duplicate, or malformed
            }
            // Copy the complete reconstructed frame before presentation
            // takes ownership of its lists.
            snapshot_loss_.observe(snapshot->server_tick);
            snapshots_.remember(*snapshot);
            broken_ = snapshot->broken;
            open_doors_ = snapshot->open_doors;
            latest_server_tick_ = snapshot->server_tick;
            rockets_.snapshot(std::move(snapshot->rockets), latest_server_tick_);
            objectives_ = std::move(snapshot->objectives);
            round_ = snapshot->round;
            survival_ = snapshot->survival;
            economy_ = snapshot->economy;
            zombie_boss_ = snapshot->boss;
            acid_ = std::move(snapshot->acid);
            if (objectives_.mode == MatchMode::Zombies)
                zombie_tracks_.push(latest_server_tick_, snapshot->zombies, zombie_boss_);
            else if (zombie_tracks_.size())
                zombie_tracks_.clear();
            std::erase_if(smoke_clouds_, [&](const SmokeCloud& cloud) {
                // A reliable burst may overtake a snapshot from before it.
                return latest_server_tick_ >= cloud.tick &&
                       latest_server_tick_ - cloud.tick >= kSmokeTicks;
            });
            if (objectives_.mode == match_mode_ &&
                (buy_phase() || round_result() || round_freeze())) {
                grenades_.clear();
                smoke_clouds_.clear();
                flash_left_ = 0;
            }
            money_ = snapshot->money;
            pickup_ticks_ = std::move(snapshot->pickup_ticks);
            streak_ = snapshot->streak;
            rewards_ = snapshot->rewards;
            uav_ticks_ = snapshot->uav_ticks;
            strikes_ = snapshot->strikes;
            sentries_ = snapshot->sentries;
            last_processed_input_ = snapshot->last_processed_input;
            for (auto& [id, player] : players_) {
                player.seen_in_snapshot = false;
            }
            for (const SnapshotPlayer& sp : snapshot->players) {
                NetPlayer& player = players_[sp.player_id];  // creates if unseen
                player.position = sp.position;
                player.velocity = sp.velocity;
                player.yaw = sp.yaw;
                player.pitch = sp.pitch;
                player.on_ground = (sp.flags & kFlagOnGround) != 0;
                player.crouching = (sp.flags & kFlagCrouching) != 0;
                player.light_step = sp.light_step;
                player.weapon_slot = sp.slot;
                player.parts = sp.parts;
                player.alive = (sp.flags & kFlagAlive) != 0;
                player.health = sp.health;
                player.armor = sp.armor;
                player.team = (sp.flags & kFlagTeamB) != 0 ? Team::B : Team::A;
                player.seen_in_snapshot = true;
                if (sp.player_id == my_id_) {
                    // Joining an ongoing match or resuming a profile may
                    // put us between lives without a death event.
                    if (!life_known_ && !player.alive &&
                        (round_mode(objectives_.mode) || coop_mode(objectives_.mode) ||
                         party_mode(objectives_.mode))) {
                        self_alive_ = false;
                        self_health_ = 0.0f;
                        self_armor_ = 0;
                    }
                    life_known_ = true;
                    // A late snapshot must not undo a reliable respawn or purchase.
                    if (self_alive_ == player.alive &&
                        snapshot->last_processed_input >= weapon_sequence_) {
                        owned_ = snapshot->owned;
                        active_class_ = snapshot->active_class;
                        perk_ = snapshot->perk;
                        quickdraw_ = perk_ == Perk::Quickdraw;
                        zombie_perks_ = snapshot->economy.perks[sp.player_id];
                        upgrades_ = snapshot->economy.upgrades[sp.player_id];
                    }
                    // Pickups can restore health without a damage event.
                    // Death and respawn use the reliable channel, so a late
                    // snapshot from the previous life must not undo either.
                    if (self_alive_ && player.alive) {
                        self_health_ = sp.health;
                        self_armor_ = sp.armor;
                    }
                    // The welcome is not the last word on which side you are
                    // on: rebalance_teams can move you between matches
                    // without a new welcome. Tracking it here is what
                    // stops your own HUD, your team's score and every "is that
                    // a teammate" test from being one match out of date.
                    if (player.team != my_team_) {
                        eng::log::info("Moved to team {}", team_name(player.team));
                        my_team_ = player.team;
                    }
                    pending_self_ack_ =
                        SelfAck{{sp.position, sp.velocity, player.on_ground, player.crouching,
                                 (sp.flags & kFlagSprinting) != 0, sp.tech},
                                snapshot->last_processed_input,
                                snapshot->server_tick,
                                sp.yaw};
                    // The snapshot carries both parts of the speed rule. A reliable
                    // MatchState or team change may belong to a different tick.
                    pending_self_ack_->state.infected =
                        objectives_.mode == MatchMode::Infected && player.team == Team::B;
                } else {
                    player.history.push(RemoteSample{snapshot->server_tick, sp.position, sp.yaw,
                                                     sp.pitch, sp.flags, sp.tech.slide_ticks > 0,
                                                     sp.tech.mantle_ticks > 0,
                                                     sp.tech.teleport_cooldown});
                    if (player.history.size() == 1)
                        player.new_track = true;
                }
            }
            break;
        }
        case MessageType::FireEvent: {
            if (const auto m = read_fire_event(reader)) {
                rockets_.launch(*m);
                for (const auto& ray : m->rays) {
                    if (auto hit = players_.find(ray.hit_player); hit != players_.end())
                        hit->second.last_hit_ray = ray.to - m->from;
                }
                fire_events_.push_back(*m);
            }
            break;
        }
        case MessageType::HitConfirm: {
            if (const auto m = read_hit_confirm(reader)) {
                hit_confirms_.push_back(*m);
            }
            break;
        }
        case MessageType::PlayerDamaged: {
            if (const auto m = read_player_damaged_for_rules(reader, rules_)) {
                if (m->victim == my_id_) {
                    self_health_ = m->health;
                }
                damage_events_.push_back(*m);
            }
            break;
        }
        case MessageType::PlayerDied: {
            if (const auto m = read_player_died(reader)) {
                if (m->victim == my_id_) {
                    life_known_ = true;
                    self_alive_ = false;
                    self_health_ = 0.0f;
                    self_armor_ = 0;
                }
                if (auto victim = players_.find(m->victim); victim != players_.end()) {
                    auto& hit = victim->second.death_impact.emplace();
                    hit.source = m->source;
                    if (m->source == KillSource::Weapon) {
                        hit.ray = victim->second.last_hit_ray;
                    } else if (m->source == KillSource::Sentry) {
                        for (const auto& sentry : sentries_)
                            if (sentry.owner == m->killer)
                                hit.origin = sentry.position;
                    } else if (m->source != KillSource::Zombie) {
                        hit.origin = last_blast_;
                    }
                }
                death_events_.push_back({*m, player_name(m->killer), player_name(m->victim),
                                         cosmetics(m->killer).emblem, cosmetics(m->victim).emblem});
            }
            break;
        }
        case MessageType::PlayerRespawned: {
            if (const auto m = read_player_respawned(reader)) {
                if (m->player == my_id_) {
                    life_known_ = true;
                    pending_self_ack_.reset();
                    self_alive_ = true;
                    flash_left_ = 0;
                    self_health_ = (infected() ? static_cast<float>(kInfectedHealth) : 100.0f) *
                                   rules_.health_scale;
                    if (has_zombie_perk(zombie_perks_, ZombiePerk::Hull))
                        self_health_ += kZombieHullBonus;
                    self_armor_ = 0;
                    // Search and Duel also send a reliable respawn for every new round.
                    clear_death_view();
                    loadout_reset_pending_ = true;
                }
                if (auto player = players_.find(m->player); player != players_.end()) {
                    player->second.death_impact.reset();
                    player->second.last_hit_ray = {};
                }
                respawn_events_.push_back(*m);
            }
            break;
        }
        case MessageType::ScoreUpdate: {
            if (const auto m = read_score_update(reader)) {
                scores_[m->player] = {m->kills, m->deaths};
                // Late entrants receive their score before the first snapshot.
                if (m->player == my_id_ && match_mode_ == MatchMode::Oitc &&
                    !lives_left(m->deaths)) {
                    self_alive_ = false;
                    self_health_ = 0.0f;
                }
            }
            break;
        }
        case MessageType::MatchState: {
            if (const auto m = read_match_state(reader)) {
                has_match_state_ = true;
                results_.phase(m->phase);
                match_mode_ = m->mode;
                if (match_phase_ != m->phase) {
                    if (m->phase != MatchPhase::Ended)
                        clear_death_view();
                    if (match_phase_ == MatchPhase::Ended)
                        level_up_ = false;
                    pings_.clear();
                    sprays_.clear();
                    // A reset discards projectiles without a blast event.
                    grenades_.clear();
                    rockets_ = {};
                    zombie_boss_ = {};
                    acid_.clear();
                    zombie_tracks_.clear();
                    smoke_clouds_.clear();
                    flash_left_ = 0;
                }
                if (!spectator() && match_phase_ != MatchPhase::Ended &&
                    m->phase == MatchPhase::Ended)
                    library_.finished(server_map_);
                match_phase_ = m->phase;
                if (match_phase_ != MatchPhase::Ended) {
                    summary_.reset();
                    highlight_.reset();
                    vote_choices_.clear();
                }
                match_seconds_ = m->seconds_remaining;
                team_score_a_ = m->score_a;
                team_score_b_ = m->score_b;
            }
            break;
        }
        case MessageType::Highlight: {
            if (auto clip = read_highlight(reader)) {
                highlight_ = std::move(clip);
            }
            break;
        }
        case MessageType::MatchSummary: {
            if (auto summary = read_match_summary(reader)) {
                eng::log::info("Match summary received: {} players, {} to {}", summary->rows.size(),
                               team_score_a_, team_score_b_);
                // On the reliable channel progress arrives first. Freeze it
                // now so a reused slot cannot repaint the finished match.
                results_.finish();
                summary_cards_ = {};
                for (const auto& row : summary->rows) {
                    if (row.id == my_id_ && !results_.participated())
                        continue;
                    const auto it = players_.find(row.id);
                    if (it != players_.end() && row.name == it->second.name)
                        summary_cards_[row.id] = it->second.name_card();
                }
                summary_ = std::move(summary);
            }
            break;
        }
        case MessageType::VoteTally: {
            if (auto tally = read_vote_tally(reader);
                tally && competition_.stage == SeriesStage::Off) {
                vote_choices_ = std::move(tally->choices);
            }
            break;
        }
        case MessageType::WeaponStatus: {
            if (const auto m = read_weapon_status_for_rules(reader, rules_)) {
                active_class_ = m->active_class;
                owned_ = m->owned;
                quickdraw_ = m->quickdraw;
                zombie_perks_ = m->zombie_perks;
                upgrades_ = m->upgrades;
                weapon_sequence_ = m->input_sequence;
                self_ammo_ = m->ammo;
                self_reloading_ = m->reloading;
                self_slot_ = m->slot;
                self_magazine_ = m->magazine;
                self_switching_ = m->switching;
                self_grenades_ = m->grenades;
                self_tactical_ = m->tactical;
                self_cooking_ = m->cooking;
                pending_weapon_status_ = *m;
            }
            break;
        }
        case MessageType::LibraryRequest:
        case MessageType::AdminRequest:
        case MessageType::ReportPlayer:
        case MessageType::EquipCosmetics:
        case MessageType::SprayRequest:
        case MessageType::PingRequest:
        case MessageType::ClassChoice:
        case MessageType::PartyAction:
        case MessageType::RoomSettings:
        case MessageType::CompetitionAction:
        case MessageType::VoteCast:
        case MessageType::ClientHello:
        case MessageType::Input:
            break;  // client-to-server only; a server sending these is broken
        case MessageType::RtcOffer:
        case MessageType::RtcAnswer:
        case MessageType::RtcCandidate:
            // Signalling never reaches the game: the WebRTC transport
            // consumes it on the signalling socket, and NetClient only ever
            // sees the DataChannel. One arriving here means a server sent
            // signalling down a connection that was not negotiating.
            break;
    }
}

void NetClient::cast_vote(std::uint8_t index) {
    if (state_ != State::InGame || match_phase_ != MatchPhase::Ended ||
        competition_.stage != SeriesStage::Off || index >= vote_choices_.size()) {
        return;
    }
    eng::ByteWriter writer;
    write(writer, VoteCastMsg{index});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

bool NetClient::report_player(std::uint8_t id, ReportReason reason) {
    const auto target = players_.find(id);
    if (state_ != State::InGame || spectator() || id == my_id_ || id >= kMaxPlayers ||
        target == players_.end() || target->second.bot || target->second.peer == 0 ||
        !moderation_.start_report())
        return false;
    eng::ByteWriter writer;
    write(writer, ReportPlayerMsg{id, reason, target->second.peer});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
    return true;
}

bool NetClient::request_admin(const AdminRequestMsg& request) {
    if (state_ != State::InGame || !moderation_.start_request(request))
        return false;
    eng::ByteWriter writer;
    write(writer, request);
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
    return true;
}

bool NetClient::equip_cosmetics(Cosmetics choice) {
    const auto me = players_.find(my_id_);
    if (state_ != State::InGame || spectator() || me == players_.end() || !me->second.xp ||
        me->second.equipped == choice || !owns_cosmetics(me->second.owned, choice))
        return false;
    // Only an authoritative ProfileProgress changes the render state.
    eng::ByteWriter writer;
    write(writer, EquipCosmeticsMsg{choice});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
    return true;
}

void NetClient::send_spray() {
    if (state_ != State::InGame || spectator() || paused() || match_phase_ == MatchPhase::Ended ||
        !self_alive_ || !cosmetics(my_id_).spray)
        return;
    eng::ByteWriter writer;
    write(writer, SprayRequestMsg{});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

void NetClient::send_ping(Callout callout) {
    if (state_ != State::InGame || paused() || match_phase_ == MatchPhase::Ended || !self_alive_ ||
        free_for_all(match_mode_))
        return;
    eng::ByteWriter writer;
    write(writer, PingRequestMsg{callout});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

void NetClient::send_voice(const VoiceFrameMsg& frame) {
    if (state_ != State::InGame)
        return;
    eng::ByteWriter writer;
    write(writer, frame);
    transport_->send(writer.data(), eng::NetChannel::Sequenced, false);
}

void NetClient::toggle_mute(std::uint8_t id) {
    const auto it = players_.find(id);
    if (state_ != State::InGame || id == my_id_ || id >= kMaxPlayers || it == players_.end() ||
        it->second.bot)
        return;
    // Flush queued speech locally first. An in-flight packet may still
    // arrive before the relay receives our preference.
    voice_->set_muted(id, !muted(id));
    eng::ByteWriter writer;
    write(writer, VoiceMuteMsg{id, muted(id)});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

void NetClient::send_chat(std::string_view text) {
    const std::string clean = sanitize_chat(text);
    if (clean.empty() || state_ != State::InGame) {
        return;
    }
    eng::ByteWriter writer;
    write(writer, ChatSendMsg{clean});
    transport_->send(writer.data(), eng::NetChannel::Reliable, true);
}

std::optional<std::string> NetClient::take_map_change() {
    return std::exchange(pending_map_change_, std::nullopt);
}

std::vector<NetClient::ChatLine> NetClient::take_chat_lines() {
    return std::exchange(chat_lines_, {});
}

std::vector<FireEventMsg> NetClient::take_fire_events() {
    return std::exchange(fire_events_, {});
}

std::vector<PlayerDamagedMsg> NetClient::take_damage_events() {
    return std::exchange(damage_events_, {});
}

std::vector<DeathEvent> NetClient::take_death_events() {
    return std::exchange(death_events_, {});
}

std::vector<PlayerRespawnedMsg> NetClient::take_respawn_events() {
    return std::exchange(respawn_events_, {});
}

bool NetClient::take_loadout_reset() {
    return std::exchange(loadout_reset_pending_, false);
}

std::optional<WeaponStatusMsg> NetClient::take_weapon_status() {
    return std::exchange(pending_weapon_status_, std::nullopt);
}

std::optional<SelfAck> NetClient::take_self_ack() {
    auto ack = pending_self_ack_;
    pending_self_ack_.reset();
    return ack;
}

void NetClient::send_input(const std::deque<InputCommand>& recent_newest_first,
                           std::uint32_t client_tick, std::uint32_t view_tick) {
    if (state_ != State::InGame || paused() || recent_newest_first.empty()) {
        return;
    }
    InputPacket packet;
    packet.newest_sequence = recent_newest_first.front().sequence;
    packet.client_tick = client_tick;
    packet.view_tick = view_tick;
    packet.snapshot_ack = snapshots_.latest();
    const std::size_t count = std::min(recent_newest_first.size(), kInputRedundancy);
    // Wire order is oldest -> newest.
    for (std::size_t i = count; i-- > 0;) {
        packet.commands.push_back(recent_newest_first[i]);
    }
    eng::ByteWriter writer;
    write(writer, packet);
    transport_->send(writer.data(), eng::NetChannel::Sequenced, false);
}

}  // namespace game
