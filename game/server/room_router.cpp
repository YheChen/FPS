#include "game/server/room_router.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/core/sha1.h"
#include "engine/net/byte_buffer.h"
#include "game/server/replay_archive.h"
#include "game/shared/box_map.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/secure_random.h"
#include "game/shared/series.h"
#include "game/shared/update_notice.h"

namespace game {
namespace {

constexpr auto kDrainTicks = static_cast<std::uint32_t>(RoomRouter::kDrainSeconds * kTickRate);
constexpr auto kReminderTicks = static_cast<std::uint32_t>(30 * kTickRate);
constexpr auto kEmptyTicks = static_cast<std::uint32_t>(60 * kTickRate);
constexpr auto kLobbyGuestTicks = static_cast<std::uint32_t>(60 * kTickRate);
constexpr auto kSettingsCooldown = static_cast<std::uint32_t>(kTickRate);

// Never poll the shared socket here. main has already drained it, and the
// router delivers each event directly to the one game that owns its peer.
class RoomTransport final : public eng::IServerTransport {
public:
    RoomTransport(eng::IServerTransport& net, const std::set<std::uint32_t>& peers)
        : net_(net), peers_(peers) {}

    void poll(std::vector<eng::NetEvent>&) override {}
    void send(std::uint32_t peer, std::span<const std::uint8_t> data, eng::NetChannel channel,
              bool reliable) override {
        if (peers_.contains(peer))
            net_.send(peer, data, channel, reliable);
    }
    void broadcast(std::span<const std::uint8_t> data, eng::NetChannel channel,
                   bool reliable) override {
        for (const auto peer : peers_)
            net_.send(peer, data, channel, reliable);
    }
    void disconnect(std::uint32_t peer) override {
        if (peers_.contains(peer))
            net_.disconnect(peer);
    }
    void disconnect_after_send(std::uint32_t peer) override {
        if (peers_.contains(peer))
            net_.disconnect_after_send(peer);
    }
    std::uint32_t rtt_ms(std::uint32_t peer) const override {
        return peers_.contains(peer) ? net_.rtt_ms(peer) : 0;
    }
    std::string remote_address(std::uint32_t peer) const override {
        return peers_.contains(peer) ? net_.remote_address(peer) : std::string{};
    }
    std::size_t peer_count() const override { return peers_.size(); }
    const eng::NetStats& stats() const override { return net_.stats(); }

private:
    eng::IServerTransport& net_;
    const std::set<std::uint32_t>& peers_;
};

// Invite codes are outside the simulation. Dropping the incomplete group
// at the top of the byte range makes every letter equally likely.
std::optional<std::string> random_code() {
    std::array<std::uint8_t, kRoomCodeLength> bytes{};
    if (!secure_random(bytes))
        return std::nullopt;
    std::string code;
    for (const auto byte : bytes) {
        if (byte >= 256 / kRoomAlphabet.size() * kRoomAlphabet.size())
            return {};  // retry this draw
        code += kRoomAlphabet[byte % kRoomAlphabet.size()];
    }
    return code;
}

void add_bots(ServerGame& game, int count) {
    if (coop_mode(game.mode()))
        return;
    for (int i = 0; i < count; ++i)
        game.add_bot("bot" + std::to_string(i + 1));
}

void reject(std::uint32_t peer, RejectReason reason, eng::IServerTransport& net) {
    eng::ByteWriter writer;
    write(writer, ServerReject{reason});
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
    net.disconnect_after_send(peer);
}

}  // namespace

RoomRouter::RoomRouter(std::vector<MapGeometry> rotation, Arsenal arsenal, std::size_t max_rooms,
                       int bots, BotConfig config, StatsStore* stats,
                       std::optional<std::filesystem::path> record,
                       std::function<void(const Replay&)> replay_sink)
    : rotation_(std::move(rotation)),
      arsenal_(std::move(arsenal)),
      max_rooms_(max_rooms),
      bots_(bots),
      config_(config),
      stats_(stats),
      replay_sink_(std::move(replay_sink)) {
    if (rotation_.empty() || max_rooms_ == 0 || bots_ < 0 || bots_ > kMaxPlayers)
        throw std::invalid_argument("invalid room capacity, bot count or map rotation");
    for (const auto& entry : rotation_)
        if (entry.custom || entry.name.starts_with(kCustomMapPrefix))
            throw std::invalid_argument("custom maps require a private room");
    open_public(record);
}

void RoomRouter::enable_reviews(ReplayArchive& archive) {
    review_archive_ = &archive;
    for (auto& room : rooms_)
        bind_review(room);
}

void RoomRouter::bind_review(Room& room) {
    if (!review_archive_)
        return;
    // The game owns this callback. Its address is stable even when the
    // router moves rooms. Public maps can rotate within the same game.
    room.game->set_review_sink(
        [archive = review_archive_, game = room.game.get(), layout = room.custom_json](
            const Replay& recording, std::string_view evidence) {
            const auto& json = layout.empty() ? game->shared_json() : layout;
            if (!archive->save_review(recording, evidence, json))
                eng::log::warn("Unable to store aim review for '{}'", recording.map_path);
        });
}

void RoomRouter::refresh_featured(eng::IServerTransport* net) {
    featured_ = library_.featured();
    for (auto& room : rooms_) {
        if (room.closed || !room.code.empty())
            continue;
        if (net) {
            RoomTransport view{*net, room.peers};
            room.game->set_featured_maps(featured_, &view);
        } else {
            room.game->set_featured_maps(featured_);
        }
    }
}

void RoomRouter::enable_balance(ServerGame::BalanceSink sink) {
    balance_sink_ = std::move(sink);
    for (auto& room : rooms_)
        if (room.code.empty())
            room.game->set_balance_sink(balance_sink_);
}

void RoomRouter::flush_balance() {
    for (auto& room : rooms_)
        room.game->flush_balance();
}

void RoomRouter::flush_reviews() {
    for (auto& room : rooms_)
        room.game->flush_review();
}

RoomRouter::Room& RoomRouter::open_public(const std::optional<std::filesystem::path>& record) {
    auto& room = rooms_.emplace_back();
    room.number = next_number_++;
    room.game = std::make_unique<ServerGame>(rotation_.front(), arsenal_);
    // Keep even a lone operator map available for the return from a feature.
    room.game->set_map_rotation(rotation_);
    room.game->set_featured_maps(featured_);
    room.game->set_stats(stats_);
    room.game->set_balance_sink(balance_sink_);
    room.game->set_bot_config(config_);
    bind_archive(room);
    bind_review(room);
    if (record)
        room.game->start_recording(*record);
    // An all-bot first room is useful for headless runs. A new Quick Play
    // room must always have a slot for the human who caused it to open.
    add_bots(*room.game, rooms_.size() == 1 ? bots_ : std::min(bots_, kMaxPlayers - 1));
    eng::log::info("Public room {} opened with {} bots", room.number, room.game->player_count());
    return room;
}

RoomRouter::Room* RoomRouter::select_room(const ClientHello& hello, std::uint32_t peer) {
    if (!hello.room.empty()) {
        for (auto& room : rooms_)
            if (room.code == hello.room)
                return &room;
        return nullptr;
    }
    if (hello.spectator) {
        // The status page names a specific public match. A stale link must
        // neither open a room nor reach a private one by guessing its number.
        for (auto& room : rooms_)
            if (room.code.empty() && (!hello.watch_room || room.number == hello.watch_room))
                return &room;
        return nullptr;
    }
    if (!hello.create_private) {
        Room* best = nullptr;
        for (auto& room : rooms_) {
            if (room.code.empty() && room.game->next_slot() != kNoPlayer &&
                (!best || room.peers.size() > best->peers.size()))
                best = &room;
        }
        if (best || rooms_.size() == max_rooms_)
            return best;
        return &open_public(std::nullopt);
    }
    if (rooms_.size() == max_rooms_)
        return nullptr;

    for (int attempt = 0; attempt < 32; ++attempt) {
        const auto code = random_code();
        if (!code || std::any_of(rooms_.begin(), rooms_.end(),
                                 [&](const Room& room) { return room.code == *code; }))
            continue;
        auto& room = rooms_.emplace_back();
        room.number = next_number_++;
        room.code = *code;
        room.owner = peer;
        room.settings = {rotation_.front().name, rotation_.front().mode};
        // Private rooms have local operator review, no public archive or stats.
        room.game = std::make_unique<ServerGame>(rotation_.front(), arsenal_);
        room.game->set_cosmetic_store(stats_);
        bind_review(room);
        return &room;
    }
    eng::log::error("Could not generate a unique private room code");
    return nullptr;
}

void RoomRouter::Room::send_map(std::uint32_t peer, eng::IServerTransport& net) const {
    for (const auto& chunk : map_chunks(code.empty() ? game->shared_json() : custom_json)) {
        eng::ByteWriter writer;
        write(writer, chunk);
        net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
    }
}

void RoomRouter::Room::send_info(std::uint32_t peer, eng::IServerTransport& net) const {
    eng::ByteWriter writer;
    write(writer, RoomInfoMsg{code, owner == peer, settings});
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
}

void RoomRouter::Room::send_party(std::uint32_t peer, eng::IServerTransport& net,
                                  bool leave) const {
    PartyStateMsg state;
    state.return_to_lobby = leave;
    state.in_lobby = party_lobby && party.contains(peer);
    if (!leave) {
        for (const auto& [id, ready] : party)
            state.members.push_back({id, ready});
    }
    eng::ByteWriter writer;
    write(writer, state);
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
}

void RoomRouter::Room::release_lobby() {
    if (party_lobby) {
        party_lobby = false;
        game->hold_intermission(retired || settings.best_of != 0);
    }
}

void RoomRouter::Room::publish_party(eng::IServerTransport& net, bool reset_ready) {
    if (!owner || !party.contains(*owner))
        release_lobby();
    if (reset_ready) {
        if (party.empty())
            return;
        for (auto& entry : party)
            entry.second = false;
        next_party_ready.clear();
    }
    for (const auto member : peers)
        send_party(member, net);
}

void RoomRouter::party_action(Room& room, std::uint32_t peer, PartyAction action,
                              eng::IServerTransport& net) {
    // An actor is the admitted connection, never a player slot supplied by
    // a client. Rate-limit roster broadcasts, but always allow opting out.
    constexpr std::uint64_t cooldown = 15;
    if (!room.game->human_slot(peer) || peer == 0)
        return;
    switch (action) {
        case PartyAction::Join:
            if (moderation_tick_ < room.next_party_join[peer] ||
                !room.party.emplace(peer, false).second)
                return;
            room.next_party_join[peer] = moderation_tick_ + cooldown;
            break;
        case PartyAction::Ready:
            if (!room.party.contains(peer) || moderation_tick_ < room.next_party_ready[peer])
                return;
            room.next_party_ready[peer] = moderation_tick_ + cooldown;
            room.party[peer] = !room.party[peer];
            break;
        case PartyAction::Leave:
            if (!room.party.erase(peer))
                return;
            break;
        case PartyAction::LeaveTogether: {
            if (room.owner != peer || !room.party.contains(peer))
                return;
            // This is a lobby request, not a kick. Ordinary code joins
            // and players who opted out can finish their match in place.
            room.release_lobby();
            const auto leaving = std::exchange(room.party, {});
            for (const auto member : room.peers)
                room.send_party(member, net, leaving.contains(member));
            return;
        }
        case PartyAction::ReturnToLobby:
            if (room.owner != peer || !room.party.contains(peer) || draining() || room.retired ||
                room.game->phase() != MatchPhase::Ended || room.settings.best_of ||
                room.party_lobby || room.lobby_guest_ticks >= kLobbyGuestTicks)
                return;
            room.party_lobby = true;
            room.game->hold_intermission(true);
            room.publish_party(net, true);
            return;
        case PartyAction::PlayAgain:
            if (room.owner != peer || (!room.party.contains(peer) && room.peers.size() != 1) ||
                draining() || room.retired || room.game->phase() != MatchPhase::Ended)
                return;
            if (configure(room, room.settings, net, true))
                room.publish_competition(net, true);
            return;
    }
    room.publish_party(net);
}

void RoomRouter::Room::leave_spectator(std::uint32_t peer) {
    stream.leave(peer);
    spectators.erase(peer);
    spectator_names.erase(peer);
    library_views.erase(peer);
    profiles.erase(peer);
    last_command.erase(peer);
    muted.erase(peer);
}

void RoomRouter::Room::close_spectators(RejectReason reason, eng::IServerTransport& net) {
    // Stop the feed immediately, even if the transport reports disconnects later.
    while (!spectators.empty()) {
        const auto peer = *spectators.begin();
        leave_spectator(peer);
        reject(peer, reason, net);
    }
}

bool RoomRouter::configure(Room& room, const RoomSettingsMsg& settings, eng::IServerTransport& net,
                           bool rematch) {
    const auto now = room.game->current_tick();
    if (room.changed_at && now - *room.changed_at < kSettingsCooldown)
        return false;
    const auto& old = room.settings;
    const bool same_rules = settings.map == old.map && settings.mode == old.mode &&
                            settings.bots == old.bots && settings.skill == old.skill &&
                            settings.ready_up == old.ready_up && settings.best_of == old.best_of &&
                            settings.overtime == old.overtime && settings.pauses == old.pauses &&
                            settings.rules == old.rules;
    if (same_rules && settings.spectators != old.spectators) {
        // Privacy can change mid-series without restarting play. When reopening,
        // discard the buffer captured while spectators were disabled.
        if (settings.spectators)
            room.stream.reset();
    } else {
        // Reapplying even the exact same settings starts a new series at the
        // final results screen. The owner cannot erase a loss between maps.
        if ((room.series_started || (same_rules && !rematch)) &&
            room.competition.stage != SeriesStage::Finished)
            return false;
        if ((settings.best_of &&
             (!series_mode(settings.mode) || settings.map.starts_with(kCustomMapPrefix))) ||
            (settings.overtime && settings.mode != MatchMode::Search) ||
            (settings.pauses && (free_for_all(settings.mode) || party_mode(settings.mode))) ||
            !replace_game(room, settings, net))
            return false;
        room.competition = competition_for(settings);
        room.series_started = false;
        room.last_ready.clear();
    }
    if (!settings.spectators)
        room.close_spectators(RejectReason::SpectatorsOff, net);
    room.settings = settings;
    room.changed_at = now;
    return true;
}

bool RoomRouter::replace_game(Room& room, const RoomSettingsMsg& settings,
                              eng::IServerTransport& net, bool continue_series) {
    const auto now = room.game->current_tick();
    if (room.game->phase() == MatchPhase::Playing ||
        !ServerGame::supports_rules(settings.rules, settings.mode, arsenal_.size()) ||
        ((settings.mode == MatchMode::GunGame || settings.mode == MatchMode::Duel ||
          party_mode(settings.mode)) &&
         arsenal_.size() < kMaxWeapons) ||
        (settings.mode == MatchMode::Duel && room.peers.size() + settings.bots > 2) ||
        (settings.mode == MatchMode::Search &&
         (arsenal_.size() != kMaxWeapons || !arsenal_.at(4).melee)) ||
        (settings.mode == MatchMode::Survival &&
         (room.peers.size() >= kMaxPlayers || settings.bots != 0)) ||
        (settings.mode == MatchMode::Zombies &&
         (room.code.empty() || room.peers.size() + settings.bots > kMaxZombiePlayers ||
          settings.bots > kMaxZombieBots)) ||
        room.peers.size() + settings.bots > kMaxPlayers)
        return false;
    MapGeometry geometry;
    std::string json;
    if (settings.map.starts_with(kCustomMapPrefix)) {
        // A failed validation can cost as much as a successful one. Limit
        // both before parsing JSON or building the navigation grid.
        if (room.validated_at && now - *room.validated_at < kSettingsCooldown)
            return false;
        // Library selections need no client copy. A stale hash can never
        // revive a removed library entry from a room's retained payload.
        if (const auto published = library_.json(settings.map); !published.empty())
            json = published;
        else if (settings.map == room.settings.map && !room.from_library)
            json = room.custom_json;
        else
            json = room.upload.take(settings.map);
        if (json.empty())
            return false;
        room.validated_at = now;
        std::string error;
        auto map = read_box_map(json, error);
        if (!map ||
            std::find(map->modes.begin(), map->modes.end(), settings.mode) == map->modes.end() ||
            !validate_box_map(*map, &geometry.markers).empty())
            return false;
        geometry.name = custom_map_path(json);
        geometry.meshes = box_meshes(*map);
        geometry.custom = std::make_shared<BoxMap>(std::move(*map));
    } else {
        const auto map =
            std::find_if(rotation_.begin(), rotation_.end(),
                         [&](const MapGeometry& entry) { return entry.name == settings.map; });
        if (map == rotation_.end() || marker_error(map->markers, settings.mode))
            return false;
        geometry = *map;
    }
    geometry.mode = settings.mode;
    auto replacement = std::make_unique<ServerGame>(geometry, arsenal_, true, settings.rules);
    replacement->set_cosmetic_store(stats_);
    replacement->set_competition(settings);
    replacement->hold_intermission(settings.best_of != 0);
    replacement->set_bot_config(bot_config_for(static_cast<BotSkill>(settings.skill)));
    if (settings.mode == MatchMode::Zombies) {
        replacement->allow_zombie_teammates();
        for (int i = 0; i < settings.bots; ++i)
            if (!replacement->add_bot("bot" + std::to_string(i + 1)))
                return false;
    } else {
        add_bots(*replacement, settings.bots);
    }
    // Reliable order makes the new geometry available before its welcome.
    room.game->flush_review();
    room.custom_json = std::move(json);
    room.from_library = library_.find(settings.map) != nullptr;
    room.retired = false;
    for (const auto peer : room.peers)
        room.send_map(peer, net);
    // A late snapshot from before the change must never outrank a fresh one.
    RoomTransport view{net, room.peers};
    replacement->resume_players(*room.game, view);
    room.game = std::move(replacement);
    room.party_lobby = false;
    room.lobby_guest_ticks = 0;
    if (!room.code.empty()) {
        for (const auto peer : room.peers)
            room.game->send_identity(peer, view);
        room.publish_party(view, true);
    }
    bind_review(room);
    room.recent_chat.clear();
    grant_admins(room, net);
    if (!continue_series)
        room.stream.reset();
    eng::log::info("Private room {} changed to '{}' with {} humans and {} bots", room.number,
                   settings.map, room.peers.size(), settings.bots);
    return true;
}

void RoomRouter::handle_event(const eng::NetEvent& event, eng::IServerTransport& net) {
    const auto peer = event.peer;
    if (event.type == eng::NetEvent::Type::Connected) {
        awaiting_hello_.insert(peer);
        return;
    }
    if (event.type == eng::NetEvent::Type::Disconnected) {
        awaiting_hello_.erase(peer);
        removing_.erase(peer);
        feedback_limits_.erase(peer);
    } else if (removing_.contains(peer)) {
        // A queued packet must not authorize anything after a kick or ban.
        return;
    }
    eng::ByteReader reader{event.data};
    const auto type = read_message_type(reader);
    if (type == MessageType::ClientHello) {
        // A duplicate hello cannot move a peer or open another room, even
        // if several hellos arrived in one poll before a rejection flushed.
        if (!awaiting_hello_.erase(peer))
            return;
        RejectReason reason{};
        auto hello = read_client_hello(reader, &reason);
        if (!hello) {
            reject(peer, reason, net);
            return;
        }
        if (draining()) {
            // Keep the existing wire format. The reliable system line distinguishes
            // an update from an ordinary capacity rejection on the same channel.
            announce({peer}, net, kUpdateReject);
            reject(peer, RejectReason::ServerFull, net);
            return;
        }
        const auto address = net.remote_address(peer);
        // A socket can close in the same poll that queued its hello.
        if (address.empty()) {
            net.disconnect(peer);
            return;
        }
        const auto profile = hello->secret.empty() ? std::string{} : eng::sha1_hex(hello->secret);
        if (const auto ban = bans_.ban_reason(address, wall_seconds(), profile)) {
            notice(peer, ModerationKind::Banned, net, *ban);
            reject(peer, RejectReason::Banned, net);
            return;
        }
        Room* room = nullptr;
        for (auto& candidate : rooms_) {
            if (!profile.empty() &&
                std::any_of(candidate.profiles.begin(), candidate.profiles.end(),
                            [&](const auto& entry) { return entry.second == profile; })) {
                reject(peer, RejectReason::ProfileInUse, net);
                return;
            }
            if (!hello->spectator && !hello->create_private && candidate.code == hello->room &&
                candidate.game->reserved(profile))
                room = &candidate;
        }
        if (!room)
            room = select_room(*hello, peer);
        if (!room || (room->retired && !room->code.empty() && !room->game->reserved(profile))) {
            reject(peer,
                   hello->spectator || !hello->room.empty() ? RejectReason::RoomNotFound
                                                            : RejectReason::ServerFull,
                   net);
            return;
        }
        if (hello->spectator && !room->settings.spectators) {
            reject(peer, RejectReason::SpectatorsOff, net);
            return;
        }
        if (hello->spectator ? room->spectators.size() >= kMaxSpectators
                             : room->game->next_slot(profile) == kNoPlayer) {
            reject(peer, RejectReason::ServerFull, net);
            return;
        }
        const auto requested_name = hello->name;
        hello->name = sanitize_chat(hello->name);
        if (!filter_.rankable_name(hello->name))
            hello->name = hello->spectator
                              ? "Spectator"
                              : "Player " + std::to_string(room->game->next_slot(profile));
        room->profiles.emplace(peer, profile);
        if (hello->spectator) {
            room->spectators.insert(peer);
            room->spectator_names.emplace(peer, hello->name);
            room->stream.join(peer);
            if (reports_.admin(profile))
                notice(peer, ModerationKind::AdminGranted, net);
            return;
        }
        if (room->owner == peer)
            room->owner_profile = profile;
        if (!profile.empty() && !room->owner && room->owner_profile == profile &&
            room->game->reserved(profile))
            room->owner = peer;
        room->names.emplace(peer, hello->name);
        room->peers.insert(peer);
        room->empty_ticks = 0;
        RoomTransport view{net, room->peers};
        room->send_map(peer, view);
        eng::ByteWriter writer;
        write(writer, *hello);
        room->game->handle_event(
            {event.type, peer, event.channel, {writer.data().begin(), writer.data().end()}}, view);
        if (reports_.admin(profile))
            notice(peer, ModerationKind::AdminGranted, net);
        // The party roster identifies the local player by their connection,
        // just as it identifies guests. Welcome alone only supplies a slot.
        if (!room->code.empty() || hello->name != requested_name)
            room->game->send_identity(peer, view);
        if (!room->code.empty()) {
            room->send_info(peer, view);
            room->send_competition(peer, view);
            if (!room->party.empty())
                room->send_party(peer, view);
        }
        eng::log::info("{} room {}: '{}' joined, {} humans, {} players",
                       room->code.empty() ? "Public" : "Private", room->number, hello->name,
                       room->peers.size(), room->game->player_count());
        return;
    }

    for (auto& room : rooms_) {
        // Only admitted connections can ask. Use the process transport for
        // authorized cross-room actions, never a room's restricted view.
        if (type == MessageType::AdminRequest || type == MessageType::ReportPlayer ||
            type == MessageType::LibraryRequest) {
            if (!room.spectators.contains(peer) && !room.peers.contains(peer))
                continue;
            if (event.channel != eng::NetChannel::Reliable || room.closed)
                return;
            if (type == MessageType::LibraryRequest) {
                if (const auto msg = read_library_request(reader))
                    handle_library(room, peer, *msg, net);
            } else if (type == MessageType::AdminRequest) {
                if (const auto msg = read_admin_request(reader))
                    handle_admin(room, peer, *msg, net);
            } else if (room.peers.contains(peer)) {
                if (const auto msg = read_report_player(reader))
                    handle_report(room, peer, *msg, net);
            }
            return;
        }
        if (room.spectators.contains(peer)) {
            if (event.type == eng::NetEvent::Type::Disconnected)
                room.leave_spectator(peer);
            else if (type == MessageType::ChatSend)
                handle_chat(room, event, net);
            return;  // Nothing from a spectator enters ServerGame or the replay.
        }
        if (!room.peers.contains(peer))
            continue;
        RoomTransport view{net, room.peers};
        if (event.type == eng::NetEvent::Type::Disconnected) {
            room.peers.erase(peer);
            room.next_party_join.erase(peer);
            room.next_party_ready.erase(peer);
            if (room.party.erase(peer))
                room.publish_party(view);
            if (!room.code.empty())
                room.drop_competitor(peer, view);
            room.names.erase(peer);
            room.recent_chat.erase(peer);
            room.library_views.erase(peer);
            room.eligible_votes.erase(peer);
            room.profiles.erase(peer);
            room.last_command.erase(peer);
            room.muted.erase(peer);
            if (room.vote.disconnect(peer, room.peers.size()))
                announce(room.peers, view, "Vote cancelled.");
            if (room.owner == peer) {
                room.owner.reset();
                room.upload = {};
            }
        }
        if ((type == MessageType::VoiceFrame || type == MessageType::PingRequest ||
             type == MessageType::SprayRequest) &&
            room.muted.contains(peer))
            return;
        if (type == MessageType::ChatSend && handle_chat(room, event, view))
            return;
        if (type == MessageType::MapChunk) {
            if (room.owner == peer && event.channel == eng::NetChannel::Reliable &&
                room.game->phase() != MatchPhase::Playing) {
                // Two full transfers per second. MapTransfer also enforces
                // offsets, byte caps and the final content hash.
                if (moderation_tick_ >= room.upload_window) {
                    room.upload_window = moderation_tick_ + kSettingsCooldown;
                    room.chunks_received = 0;
                }
                if (room.chunks_received < 2 * kBoxMapBytes / kMapChunkBytes) {
                    ++room.chunks_received;
                    room.upload_expires = moderation_tick_ + 10 * kSettingsCooldown;
                    room.upload.receive(reader);
                } else {
                    room.upload = {};
                }
            }
            return;
        }
        if (type == MessageType::PartyAction) {
            if (!room.code.empty() && event.channel == eng::NetChannel::Reliable && !room.closed)
                if (const auto action = read_party_action(reader))
                    party_action(room, peer, action->action, net);
            return;
        }
        if (type == MessageType::CompetitionAction) {
            if (!room.code.empty() && event.channel == eng::NetChannel::Reliable)
                if (const auto action = read_competition_action(reader))
                    competition_action(room, peer, *action, net);
            return;
        }
        if (type == MessageType::RoomSettings) {
            if (room.owner == peer && event.channel == eng::NetChannel::Reliable) {
                const auto settings = read_room_settings(reader);
                if (settings && configure(room, *settings, net)) {
                    room.publish_competition(view, true);
                } else {
                    // Echo the authoritative choice if the map, capacity
                    // or phase changed since the owner opened the menu.
                    room.send_info(peer, view);
                }
                room.upload = {};
            }
            return;
        }
        room.game->handle_event(event, view);
        if (draining() && room.peers.empty())
            close_for_update(room, net);
        return;
    }
}

void RoomRouter::warn_update(const Room& room, eng::IServerTransport& net) {
    const auto text = room.code.empty() ? kUpdateNotice : kPrivateUpdateNotice;
    announce(room.peers, net, text);
    announce(room.spectators, net, text);
}

void RoomRouter::close_for_update(Room& room, eng::IServerTransport& net) {
    if (room.closed)
        return;
    eng::log::info("Room {} closed for update", room.number);
    room.closed = true;
    finish_reports(room);
    // Ended matches already saved their results. An interrupted match keeps
    // earned stats, without manufacturing a winner or a forfeit on shutdown.
    if (room.game->phase() == MatchPhase::Playing)
        room.game->save_stats();
    for (auto* audience : {&room.peers, &room.spectators}) {
        announce(*audience, net, kUpdateReject);
        for (const auto peer : *audience)
            net.disconnect_after_send(peer);
        audience->clear();
    }
}

void RoomRouter::begin_drain(eng::IServerTransport& net) {
    if (draining())
        return;
    drain_ticks_ = 0;
    eng::log::info("Draining server for update, waiting up to {} seconds", kDrainSeconds);
    for (auto& room : rooms_) {
        if (room.peers.empty() || room.game->phase() != MatchPhase::Playing)
            close_for_update(room, net);
        else
            warn_update(room, net);
    }
}

bool RoomRouter::drained() const {
    return draining() &&
           std::all_of(rooms_.begin(), rooms_.end(), [](const Room& room) { return room.closed; });
}

void RoomRouter::force_drain(eng::IServerTransport& net) {
    if (drained())
        return;
    eng::log::info("Forcing remaining rooms to close for update");
    drain_ticks_ = kDrainTicks;
    for (auto& room : rooms_)
        close_for_update(room, net);
}

void RoomRouter::tick(eng::IServerTransport& net) {
    if (drained())
        return;
    if (draining())
        ++*drain_ticks_;
    ++moderation_tick_;
    if (moderation_tick_ % 60 == 0) {
        const auto expired = [&](const auto& entry) { return entry.second <= moderation_tick_; };
        std::erase_if(report_limits_, expired);
        std::erase_if(browse_limits_, expired);
        std::erase_if(download_limits_, expired);
        std::erase_if(publish_limits_, expired);
        std::erase_if(vote_limits_, expired);
        std::erase_if(page_limits_, expired);
        std::erase_if(action_limits_, expired);
        std::erase_if(feedback_limits_, expired);
    }
    const auto today = ServerGame::utc_day();
    for (auto it = rooms_.begin(); it != rooms_.end();) {
        if (it->closed) {
            ++it;
            continue;
        }
        if (it != rooms_.begin() && it->peers.empty() && ++it->empty_ticks >= kEmptyTicks) {
            eng::log::info("Room {} closed after 60 seconds without human players", it->number);
            finish_reports(*it);
            it->game->forfeit_absentees();
            it->game->flush_review();
            it->game->flush_balance();
            it->close_spectators(RejectReason::RoomNotFound, net);
            it = rooms_.erase(it);
            continue;
        }
        if (it->upload_expires && moderation_tick_ >= it->upload_expires) {
            it->upload = {};
            it->upload_expires = 0;
        }
        if (it->retired && !it->code.empty() &&
            (it->game->phase() == MatchPhase::Warmup ||
             (it->game->phase() == MatchPhase::Ended && it->game->intermission_ticks() <= 1)))
            retire_map(*it, net);
        RoomTransport view{net, it->peers};
        if (!it->code.empty())
            prepare_competition(*it, net);
        else
            it->game->refresh_challenges(today, view);
        // A normal invite is not consent to wait indefinitely. Count every
        // tick with a guest across joins, leaves and repeated lobby requests.
        if (it->party_lobby && it->party.size() < it->peers.size() &&
            ++it->lobby_guest_ticks >= kLobbyGuestTicks) {
            it->release_lobby();
        }
        const auto before = it->game->phase();
        it->game->tick(view);
        if (before != it->game->phase()) {
            it->upload = {};
            if (it->game->phase() == MatchPhase::Ended) {
                finish_reports(*it);
                finish_shared_match(*it);
            }
            if (before == MatchPhase::Ended) {
                it->lobby_guest_ticks = 0;
                it->publish_party(view, true);
                it->retired = false;
                it->recent_chat.clear();
                if (it->archived_replay)
                    it->archived_replay->clear();
            }
        }
        if (!it->code.empty())
            it->update_competition(before, view);
        it->stream.tick(it->spectators, *it->game, net, it->custom_json);
        if (it->vote.expire(it->game->current_tick()))
            announce(it->peers, view, "Vote expired.");
        if (draining()) {
            // Freeze after the final simulation tick, including its summary,
            // replay and series result, before intermission can load a map.
            if (it->game->phase() != MatchPhase::Playing)
                close_for_update(*it, net);
            else if (*drain_ticks_ < kDrainTicks && *drain_ticks_ % kReminderTicks == 0)
                warn_update(*it, net);
        }
        ++it;
    }
    if (drain_ticks_ == kDrainTicks)
        force_drain(net);
}

std::size_t RoomRouter::player_count() const {
    std::size_t count = 0;
    for (const auto& room : rooms_)
        if (!room.closed)
            count += room.game->player_count();
    return count;
}

std::string RoomRouter::status_json() const {
    // Preserve the first room's top-level fields for existing landing pages
    // and the deploy check that reads the protocol number.
    const auto primary = rooms_.front().game->status_json();
    std::string result = primary;
    result.pop_back();
    if (draining())
        result += R"(,"draining":true)";
    result += R"(,"rooms":[)";
    for (const auto& room : rooms_) {
        if (room.closed || !room.code.empty())
            continue;
        if (result.back() != '[')
            result += ',';
        result += &room == &rooms_.front() ? primary : room.game->status_json();
        result.pop_back();
        result += R"(,"id":)" + std::to_string(room.number) + '}';
    }
    result += "]}";
    return result;
}

}  // namespace game
