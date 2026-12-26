#include "game/server/room_router.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/map_markers.h"

namespace game {

std::int64_t RoomRouter::wall_seconds() {
    // Persistent ban expirations and report timestamps survive downtime and restarts.
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

void RoomRouter::enable_moderation(const std::filesystem::path& bans,
                                   const std::filesystem::path& words) {
    bans_ = BanStore(bans);
    reports_ = ReportStore(bans.parent_path());
    filter_ = WordFilter(words);
    if (stats_)
        stats_->set_name_filter(filter_);
    library_ = MapLibrary(bans.parent_path() / "maps");
    refresh_featured();
}

void RoomRouter::announce(const std::set<std::uint32_t>& audience, eng::IServerTransport& net,
                          std::string_view text, std::optional<std::uint32_t> recipient) {
    const auto clean = sanitize_chat(text);
    if (clean.empty())
        return;
    eng::ByteWriter w;
    write(w, ChatMessageMsg{kNoPlayer, clean});
    for (auto peer : audience) {
        if (!recipient || *recipient == peer)
            net.send(peer, w.data(), eng::NetChannel::Reliable, true);
    }
}

bool RoomRouter::handle_chat(Room& room, const eng::NetEvent& event, eng::IServerTransport& net) {
    const auto peer = event.peer;
    if (room.muted.contains(peer))
        return true;
    const auto now = room.game->current_tick();
    const auto last = room.last_command.find(peer);
    if (last != room.last_command.end() && now - last->second < kChatCooldownTicks)
        return true;
    eng::ByteReader reader{event.data};
    if (read_message_type(reader) != MessageType::ChatSend)
        return false;
    const auto msg = read_chat_send(reader);
    if (!msg)
        return false;  // Let ServerGame count malformed packets.
    const auto text = sanitize_chat(msg->text);
    if (text.empty())
        return true;
    room.last_command[peer] = now;
    if (const auto watcher = room.spectator_names.find(peer);
        watcher != room.spectator_names.end()) {
        // Stamp the name before truncating the line. Commands here are just text.
        announce(room.spectators, net, watcher->second + ": " + filter_.mask(text));
        return true;
    }
    if (const auto result = room.vote.command(peer, text, room.names, room.owner, now)) {
        announce(room.peers, net, result->message,
                 result->broadcast ? std::nullopt : std::optional{peer});
        if (result->kick) {
            const auto address = net.remote_address(*result->kick);
            const bool banned = !address.empty() && bans_.ban(address, 600, wall_seconds(),
                                                              room.profiles.at(*result->kick));
            remove_peer(room, *result->kick,
                        banned ? ModerationKind::Banned : ModerationKind::Kicked,
                        ReportReason::Other, net);
        }
        return true;
    }
    const auto masked = filter_.mask(text);
    // Keep only the latest lines visible to this room. Exclude votes, muted
    // messages and spectator chat, and never retain unfiltered text.
    auto& lines = room.recent_chat[peer];
    lines.push_back(masked);
    if (lines.size() > 3)
        lines.pop_front();
    if (masked == msg->text)
        return false;
    eng::ByteWriter w;
    write(w, ChatSendMsg{masked});
    room.game->handle_event({event.type, peer, event.channel, {w.data().begin(), w.data().end()}},
                            net);
    return true;
}

bool RoomRouter::change_map(const AdminCommand& command, eng::IServerTransport& net) {
    // Only operator-configured geometry can enter a live world.
    auto selected = std::find_if(rotation_.begin(), rotation_.end(), [&](const auto& entry) {
        return entry.name == command.text && (!command.mode || *command.mode == entry.mode);
    });
    if (selected == rotation_.end())
        selected = std::find_if(rotation_.begin(), rotation_.end(), [&](const auto& entry) {
            return entry.name == command.text ||
                   std::filesystem::path(entry.name).stem().string() == command.text;
        });
    if (selected == rotation_.end())
        return false;
    auto map = *selected;
    if (command.mode)
        map.mode = *command.mode;
    if (marker_error(map.markers, map.mode) ||
        !ServerGame::supports_rules({}, map.mode, arsenal_.size()) ||
        ((map.mode == MatchMode::GunGame || map.mode == MatchMode::Duel || party_mode(map.mode)) &&
         arsenal_.size() < kMaxWeapons) ||
        (map.mode == MatchMode::Search &&
         (arsenal_.size() != kMaxWeapons || !arsenal_.at(4).melee)))
        return false;
    auto& room = rooms_.front();
    if ((map.mode == MatchMode::Survival && room.peers.size() >= kMaxPlayers) ||
        (map.mode == MatchMode::Duel && room.game->player_count() > 2))
        return false;
    if (map.mode == MatchMode::Zombies && room.peers.size() > kMaxZombiePlayers)
        return false;
    if (!room.game->write_replay())
        return false;
    room.game->flush_review();
    room.game->flush_balance();
    room.game->save_stats();
    auto replacement = std::make_unique<ServerGame>(map, arsenal_);
    replacement->set_stats(stats_);
    replacement->set_balance_sink(balance_sink_);
    replacement->set_bot_config(config_);
    {
        // The game matches its initial map by name. A rotation may list the
        // same map in multiple modes, so put the chosen pair first.
        auto rotation = rotation_;
        std::rotate(rotation.begin(), rotation.begin() + (selected - rotation_.begin()),
                    rotation.end());
        rotation.front().mode = map.mode;
        replacement->set_map_rotation(std::move(rotation));
    }
    finish_reports(room);
    replacement->set_featured_maps(featured_);
    const auto count = coop_mode(map.mode) || coop_mode(room.game->mode())
                           ? 0u
                           : room.game->player_count() - room.peers.size();
    for (std::size_t i = 0; i < count; ++i)
        replacement->add_bot("bot" + std::to_string(i + 1));
    replacement->resume_players(*room.game, net);
    room.game = std::move(replacement);
    room.retired = false;
    room.recent_chat.clear();
    bind_archive(room);
    bind_review(room);
    grant_admins(room, net);
    room.stream.reset();
    return true;
}

bool RoomRouter::admin(std::string_view line, eng::IServerTransport& net) {
    eng::log::info("[console] {}", sanitize_chat(line));
    const auto command = parse_admin(line);
    if (!command)
        return false;
    switch (command->action) {
        case AdminAction::Drain:
            begin_drain(net);
            return true;
        case AdminAction::Status:
            for (const auto& room : rooms_) {
                if (room.closed)
                    continue;
                eng::log::info("room {} {} {} players on {}", room.number,
                               room.code.empty() ? "public" : "private", room.game->player_count(),
                               room.game->map_name());
                for (const auto& [peer, name] : room.names)
                    eng::log::info("  id {} '{}' {}", peer, name, net.remote_address(peer));
                for (const auto& [peer, name] : room.spectator_names)
                    eng::log::info("  spectator {} '{}' {}", peer, name, net.remote_address(peer));
            }
            return true;
        case AdminAction::Suspects:
            for (const auto& room : rooms_) {
                if (const auto report = room.game->suspects(); !report.empty())
                    eng::log::info("room {} suspects: {}", room.number, report);
            }
            return true;
        case AdminAction::Reports:
            for (const auto& report : reports_.reports()) {
                const auto item = report_item(report);
                eng::log::info("[console] {} / {}", item.title, item.detail);
            }
            return true;
        case AdminAction::Unban:
            return bans_.unban(command->text);
        case AdminAction::Say:
            for (const auto& room : rooms_) {
                announce(room.peers, net, command->text);
                announce(room.spectators, net, command->text);
            }
            return true;
        case AdminAction::Map:
            return !draining() && change_map(*command, net);
        case AdminAction::Bots:
            if (draining() || !first().set_bot_count(static_cast<std::size_t>(command->bots), net))
                return false;
            bots_ = command->bots;
            return true;
        case AdminAction::Kick:
        case AdminAction::Ban:
        case AdminAction::BanProfile:
        case AdminAction::Mute:
        case AdminAction::AdminAdd:
        case AdminAction::AdminRemove:
            return moderate(*command, ReportReason::Other, net);
    }
    return false;
}

void RoomRouter::remove_peer(Room& room, std::uint32_t peer, ModerationKind kind,
                             ReportReason reason, eng::IServerTransport& net) {
    removing_.insert(peer);
    notice(peer, kind, net, reason);
    if (room.spectators.contains(peer))
        room.leave_spectator(peer);
    else
        room.game->prevent_rejoin(peer);
    net.disconnect_after_send(peer);
}

bool RoomRouter::moderate(const AdminCommand& command, ReportReason reason,
                          eng::IServerTransport& net) {
    const auto id = command.id;
    if (removing_.contains(id))
        return false;
    for (auto& room : rooms_) {
        if (room.closed || !room.profiles.contains(id))
            continue;
        const auto& profile = room.profiles.at(id);
        switch (command.action) {
            case AdminAction::AdminAdd:
            case AdminAction::AdminRemove: {
                const bool enabled = command.action == AdminAction::AdminAdd;
                if (!reports_.set_admin(profile, enabled))
                    return false;
                notice(id, enabled ? ModerationKind::AdminGranted : ModerationKind::AdminRevoked,
                       net);
                return true;
            }
            case AdminAction::Mute:
                if (!room.muted.erase(id))
                    room.muted.insert(id);
                announce(room.spectators.contains(id) ? room.spectators : room.peers, net,
                         room.muted.contains(id) ? "An admin muted your chat and voice."
                                                 : "An admin restored your chat and voice.",
                         id);
                return true;
            case AdminAction::Kick:
                remove_peer(room, id, ModerationKind::Kicked, reason, net);
                return true;
            case AdminAction::Ban:
                if (!bans_.ban(net.remote_address(id), command.seconds, wall_seconds(), profile,
                               reason))
                    return false;
                break;
            case AdminAction::BanProfile:
                if (!bans_.ban_profile(profile, command.seconds, wall_seconds(), reason))
                    return false;
                break;
            default:
                return false;
        }
        remove_peer(room, id, ModerationKind::Banned, reason, net);
        return true;
    }
    return false;
}
}  // namespace game
