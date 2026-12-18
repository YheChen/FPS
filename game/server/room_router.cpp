#include "game/server/room_router.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
#include "game/shared/box_map.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/secure_random.h"

namespace game {
namespace {

constexpr auto kEmptyTicks = static_cast<std::uint32_t>(60 * kTickRate);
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
    if (game.mode() == MatchMode::Survival)
        return;
    for (int i = 0; i < count; ++i)
        game.add_bot("bot" + std::to_string(i + 1));
}

void reject(std::uint32_t peer, RejectReason reason, eng::IServerTransport& net) {
    eng::ByteWriter writer;
    write(writer, ServerReject{reason});
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
    net.disconnect(peer);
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

RoomRouter::Room& RoomRouter::open_public(const std::optional<std::filesystem::path>& record) {
    auto& room = rooms_.emplace_back();
    room.number = next_number_++;
    room.game = std::make_unique<ServerGame>(rotation_.front(), arsenal_);
    if (rotation_.size() > 1)
        room.game->set_map_rotation(rotation_);
    room.game->set_stats(stats_);
    room.game->set_bot_config(config_);
    if (replay_sink_)
        room.game->set_replay_sink(replay_sink_);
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
        // No rotation, recording or career stats in a private room.
        room.game = std::make_unique<ServerGame>(rotation_.front(), arsenal_);
        return &room;
    }
    eng::log::error("Could not generate a unique private room code");
    return nullptr;
}

void RoomRouter::Room::send_map(std::uint32_t peer, eng::IServerTransport& net) const {
    for (const auto& chunk : map_chunks(custom_json)) {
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

bool RoomRouter::configure(Room& room, const RoomSettingsMsg& settings,
                           eng::IServerTransport& net) {
    const auto now = room.game->current_tick();
    if (room.game->phase() == MatchPhase::Playing ||
        (room.changed_at && now - *room.changed_at < kSettingsCooldown) ||
        (settings.mode == MatchMode::GunGame && arsenal_.size() < kMaxWeapons) ||
        (settings.mode == MatchMode::Search &&
         (arsenal_.size() != kMaxWeapons || !arsenal_.at(4).melee)) ||
        (settings.mode == MatchMode::Survival &&
         (room.peers.size() >= kMaxPlayers || settings.bots != 0)) ||
        room.peers.size() + settings.bots > kMaxPlayers)
        return false;
    const auto& old = room.settings;
    if (settings.map == old.map && settings.mode == old.mode && settings.bots == old.bots &&
        settings.skill == old.skill)
        return false;
    MapGeometry geometry;
    std::string json;
    if (settings.map.starts_with(kCustomMapPrefix)) {
        // A failed validation can cost as much as a successful one. Limit
        // both before parsing JSON or building the navigation grid.
        if (room.validated_at && now - *room.validated_at < kSettingsCooldown)
            return false;
        json = settings.map == old.map ? room.custom_json : room.upload.take(settings.map);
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
    auto replacement = std::make_unique<ServerGame>(geometry, arsenal_);
    replacement->set_bot_config(bot_config_for(static_cast<BotSkill>(settings.skill)));
    add_bots(*replacement, settings.bots);
    // Reliable order makes the new geometry available before its welcome.
    room.custom_json = std::move(json);
    for (const auto peer : room.peers)
        room.send_map(peer, net);
    // A late snapshot from before the change must never outrank a fresh one.
    replacement->resume_players(*room.game, net);
    room.game = std::move(replacement);
    room.settings = settings;
    room.changed_at = now;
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
    if (event.type == eng::NetEvent::Type::Disconnected)
        awaiting_hello_.erase(peer);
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
        const auto address = net.remote_address(peer);
        // A socket can close in the same poll that queued its hello.
        if (address.empty()) {
            net.disconnect(peer);
            return;
        }
        const auto profile = hello->secret.empty() ? std::string{} : eng::sha1_hex(hello->secret);
        if (bans_.banned(address, wall_seconds(), profile)) {
            reject(peer, RejectReason::Banned, net);
            return;
        }
        Room* room = nullptr;
        for (auto& candidate : rooms_) {
            if (candidate.game->has_profile(profile)) {
                reject(peer, RejectReason::ProfileInUse, net);
                return;
            }
            if (!hello->create_private && candidate.code == hello->room &&
                candidate.game->reserved(profile))
                room = &candidate;
        }
        if (!room)
            room = select_room(*hello, peer);
        if (!room || room->game->next_slot(profile) == kNoPlayer) {
            reject(peer,
                   !room && !hello->room.empty() ? RejectReason::RoomNotFound
                                                 : RejectReason::ServerFull,
                   net);
            return;
        }
        const auto requested_name = hello->name;
        hello->name = sanitize_chat(hello->name);
        if (hello->name.empty() || filter_.matches(hello->name))
            hello->name = "Player " + std::to_string(room->game->next_slot(profile));
        if (room->owner == peer)
            room->owner_profile = profile;
        if (!profile.empty() && !room->owner && room->owner_profile == profile &&
            room->game->reserved(profile))
            room->owner = peer;
        room->profiles.emplace(peer, profile);
        room->names.emplace(peer, hello->name);
        room->peers.insert(peer);
        room->empty_ticks = 0;
        RoomTransport view{net, room->peers};
        room->send_map(peer, view);
        eng::ByteWriter writer;
        write(writer, *hello);
        room->game->handle_event(
            {event.type, peer, event.channel, {writer.data().begin(), writer.data().end()}}, view);
        if (hello->name != requested_name)
            room->game->send_identity(peer, view);
        if (!room->code.empty())
            room->send_info(peer, view);
        eng::log::info("{} room {}: '{}' joined, {} humans, {} players",
                       room->code.empty() ? "Public" : "Private", room->number, hello->name,
                       room->peers.size(), room->game->player_count());
        return;
    }

    for (auto& room : rooms_) {
        if (!room.peers.contains(peer))
            continue;
        RoomTransport view{net, room.peers};
        if (event.type == eng::NetEvent::Type::Disconnected) {
            room.peers.erase(peer);
            room.names.erase(peer);
            room.profiles.erase(peer);
            room.last_command.erase(peer);
            room.muted.erase(peer);
            if (room.vote.disconnect(peer, room.peers.size()))
                announce(room, view, "Vote cancelled.");
            if (room.owner == peer) {
                room.owner.reset();
                room.upload = {};
            }
        }
        if ((type == MessageType::VoiceFrame || type == MessageType::PingRequest) &&
            room.muted.contains(peer))
            return;
        if (type == MessageType::ChatSend && handle_chat(room, event, view))
            return;
        if (type == MessageType::MapChunk) {
            if (room.owner == peer && event.channel == eng::NetChannel::Reliable &&
                room.game->phase() != MatchPhase::Playing)
                room.upload.receive(reader);
            return;
        }
        if (type == MessageType::RoomSettings) {
            if (room.owner == peer) {
                const auto settings = read_room_settings(reader);
                if (settings && configure(room, *settings, view)) {
                    for (const auto member : room.peers)
                        room.send_info(member, view);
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
        return;
    }
}

void RoomRouter::tick(eng::IServerTransport& net) {
    for (auto it = rooms_.begin(); it != rooms_.end();) {
        if (it != rooms_.begin() && it->peers.empty() && ++it->empty_ticks >= kEmptyTicks) {
            eng::log::info("Room {} closed after 60 seconds without humans", it->number);
            it = rooms_.erase(it);
            continue;
        }
        RoomTransport view{net, it->peers};
        it->game->tick(view);
        if (it->vote.expire(it->game->current_tick()))
            announce(*it, view, "Vote expired.");
        ++it;
    }
}

std::size_t RoomRouter::player_count() const {
    std::size_t count = 0;
    for (const auto& room : rooms_)
        count += room.game->player_count();
    return count;
}

std::string RoomRouter::status_json() const {
    // Preserve the first room's top-level fields for existing landing pages
    // and the deploy check that reads the protocol number.
    const auto primary = rooms_.front().game->status_json();
    std::string result = primary;
    result.pop_back();
    result += R"(,"rooms":[)";
    result += primary;
    for (const auto& room : rooms_) {
        if (&room != &rooms_.front() && room.code.empty()) {
            result += ',';
            result += room.game->status_json();
        }
    }
    result += "]}";
    return result;
}

}  // namespace game
