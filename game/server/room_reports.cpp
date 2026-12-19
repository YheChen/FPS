#include "game/server/room_router.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/server/replay_archive.h"
#include "game/shared/objectives.h"
#include "game/shared/player_movement.h"
#include "game/shared/secure_random.h"

namespace game {
namespace {
constexpr auto kSecond = static_cast<std::uint64_t>(kTickRate);

std::string pending_id() {
    // This key is persisted while a match is live. Don't link an interrupted
    // match to a later run that happens to reuse its room number and tick.
    std::array<std::uint8_t, 8> bytes{};
    if (!secure_random(bytes))
        return {};
    std::string key = "pending-";
    for (auto byte : bytes)
        key += std::format("{:02x}", byte);
    return key;
}

void send_reliable(std::uint32_t peer, const auto& msg, eng::IServerTransport& net) {
    eng::ByteWriter writer;
    write(writer, msg);
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
}

std::string_view action_name(RemoteAction action) {
    switch (action) {
        case RemoteAction::Players:
            return "players";
        case RemoteAction::Reports:
            return "reports";
        case RemoteAction::Bans:
            return "bans";
        case RemoteAction::Maps:
            return "maps";
        case RemoteAction::Warn:
            return "warn";
        case RemoteAction::Kick:
            return "kick";
        case RemoteAction::Mute:
            return "mute";
        case RemoteAction::Ban:
            return "ban";
        case RemoteAction::BanProfile:
            return "banprofile";
        case RemoteAction::Unban:
            return "unban";
        case RemoteAction::Map:
            return "map";
        case RemoteAction::Resolve:
            return "resolve";
    }
    return "unknown";
}
}  // namespace

void RoomRouter::enable_archive(ReplayArchive& archive) {
    archive_ = &archive;
    for (auto& room : rooms_)
        if (room.code.empty())
            bind_archive(room);
}

void RoomRouter::bind_archive(Room& room) {
    if (!archive_) {
        if (replay_sink_)
            room.game->set_replay_sink(replay_sink_);
        return;
    }
    room.archived_replay = std::make_shared<std::string>();
    room.game->set_replay_sink([file = room.archived_replay, archive = archive_,
                                sink = replay_sink_](const Replay& replay) {
        if (!archive->save(replay, file.get()))
            eng::log::warn("Failed to archive public replay for '{}'", replay.map_path);
        if (sink)
            sink(replay);
    });
}

void RoomRouter::finish_reports(Room& room) {
    if (room.pending_replay.empty())
        return;
    // A failed save, map reset or interrupted match has no archive entry.
    reports_.link_replay(room.pending_replay, *room.archived_replay);
    room.pending_replay.clear();
}

void RoomRouter::flush_reports() {
    for (auto& room : rooms_)
        finish_reports(room);
}

void RoomRouter::notice(std::uint32_t peer, ModerationKind kind, eng::IServerTransport& net,
                        ReportReason reason) {
    send_reliable(peer, ModerationNoticeMsg{kind, reason}, net);
}

void RoomRouter::grant_admins(const Room& room, eng::IServerTransport& net) const {
    for (const auto& [peer, profile] : room.profiles)
        if (reports_.admin(profile) && !removing_.contains(peer))
            notice(peer, ModerationKind::AdminGranted, net);
}

bool RoomRouter::allowed(Cooldowns& limits, const std::string& key, std::uint64_t ticks) {
    const auto it = limits.find(key);
    if (it != limits.end() ? it->second > moderation_tick_ : limits.size() >= 2048)
        return false;
    limits[key] = moderation_tick_ + ticks;
    return true;
}

void RoomRouter::reject_action(std::uint32_t peer, ModerationKind kind,
                               eng::IServerTransport& net) {
    // Bound both logging and feedback for unauthorized or repeated requests.
    auto& until = feedback_limits_[peer];
    if (moderation_tick_ < until)
        return;
    until = moderation_tick_ + kSecond;
    eng::log::info("[moderation] peer {} {}", peer,
                   kind == ModerationKind::Denied ? "denied" : "rate limited");
    notice(peer, kind, net);
}

void RoomRouter::handle_report(Room& room, std::uint32_t peer, const ReportPlayerMsg& msg,
                               eng::IServerTransport& net) {
    // A disconnect and replacement may have arrived before this reliable request.
    const auto player = msg.peer;
    if (player == peer || !room.peers.contains(player) || removing_.contains(player) ||
        room.game->human_slot(player) != msg.player_id) {
        reject_action(peer, ModerationKind::Denied, net);
        return;
    }
    const auto& profile = room.profiles.at(peer);
    if (!allowed(report_limits_, profile.empty() ? "guest:" + net.remote_address(peer) : profile,
                 30 * kSecond)) {
        reject_action(peer, ModerationKind::SlowDown, net);
        return;
    }
    PlayerReport row;
    row.time = static_cast<std::uint64_t>(wall_seconds());
    row.room = static_cast<std::uint32_t>(room.number);
    row.reason = msg.reason;
    row.map = room.game->map_name();
    row.reporter = profile;
    row.target = room.profiles.at(player);
    row.name = room.names.at(player);
    if (const auto chat = room.recent_chat.find(player); chat != room.recent_chat.end()) {
        for (auto it = chat->second.rbegin(); it != chat->second.rend(); ++it) {
            if (row.chat.size() + it->size() + 3 > 360)
                break;
            row.chat = row.chat.empty() ? *it : *it + " | " + row.chat;
        }
    }
    if (room.archived_replay && room.code.empty()) {
        if (room.game->phase() == MatchPhase::Playing) {
            if (room.pending_replay.empty())
                room.pending_replay = pending_id();
            row.replay = room.pending_replay;
        } else if (room.game->phase() == MatchPhase::Ended) {
            row.replay = *room.archived_replay;
        }
    }
    const auto id = reports_.add(std::move(row));
    eng::log::info("[report] room {} peer {} target {} reason {} report {}", room.number, peer,
                   player, report_reason_name(msg.reason), id);
    if (id)
        notice(peer, ModerationKind::Reported, net, msg.reason);
    else
        notice(peer, ModerationKind::Denied, net);
}

AdminPageMsg RoomRouter::admin_page(RemoteAction page, std::uint32_t index) const {
    std::vector<AdminItem> rows;
    switch (page) {
        case RemoteAction::Players:
            for (const auto& room : rooms_) {
                if (room.closed)
                    continue;
                for (const auto& [peer, profile] : room.profiles) {
                    if (removing_.contains(peer))
                        continue;
                    const bool watching = room.spectators.contains(peer);
                    rows.push_back({peer,
                                    watching ? room.spectator_names.at(peer) : room.names.at(peer),
                                    std::format("Room {} / {} / {}{}", room.number,
                                                watching ? "spectator" : "player",
                                                profile.empty() ? "guest" : profile.substr(0, 8),
                                                room.muted.contains(peer) ? " / muted" : "")});
                }
            }
            break;
        case RemoteAction::Reports:
            for (const auto& report : reports_.reports())
                rows.push_back(report_item(report));
            break;
        case RemoteAction::Bans:
            return bans_.list(wall_seconds(), index);
        case RemoteAction::Maps:
            for (std::size_t i = 0; i < rotation_.size(); ++i)
                rows.push_back({static_cast<std::uint32_t>(i), rotation_[i].name,
                                std::string(match_mode_name(rotation_[i].mode))});
            break;
        default:
            break;
    }
    const auto start = static_cast<std::size_t>(index) * kAdminPageSize;
    const auto end = std::min(rows.size(), start + kAdminPageSize);
    AdminPageMsg msg{page, index, index < kLastAdminPage && end < rows.size(), {}};
    for (auto i = start; i < end; ++i)
        msg.items.push_back(std::move(rows[i]));
    return msg;
}

bool RoomRouter::apply_admin(const AdminRequestMsg& msg, eng::IServerTransport& net) {
    AdminCommand command;
    command.id = msg.target;
    command.seconds = static_cast<std::int64_t>(msg.minutes) * 60;
    switch (msg.action) {
        case RemoteAction::Map:
            if (draining() || msg.target >= rotation_.size())
                return false;
            command.text = rotation_[msg.target].name;
            command.mode = rotation_[msg.target].mode;
            return change_map(command, net);
        case RemoteAction::Resolve:
            return reports_.resolve(msg.target);
        case RemoteAction::Unban:
            return bans_.unban_id(msg.target);
        case RemoteAction::Warn:
            for (const auto& room : rooms_) {
                if (!room.closed && room.profiles.contains(msg.target) &&
                    !removing_.contains(msg.target)) {
                    notice(msg.target, ModerationKind::Warned, net, msg.reason);
                    return true;
                }
            }
            return false;
        case RemoteAction::Kick:
            command.action = AdminAction::Kick;
            break;
        case RemoteAction::Mute:
            command.action = AdminAction::Mute;
            break;
        case RemoteAction::Ban:
            command.action = AdminAction::Ban;
            break;
        case RemoteAction::BanProfile:
            command.action = AdminAction::BanProfile;
            break;
        default:
            return false;
    }
    return moderate(command, msg.reason, net);
}

void RoomRouter::handle_admin(Room& room, std::uint32_t peer, const AdminRequestMsg& msg,
                              eng::IServerTransport& net) {
    const auto& profile = room.profiles.at(peer);
    if (!reports_.admin(profile)) {
        reject_action(peer, ModerationKind::Denied, net);
        return;
    }
    const bool listing = msg.action <= RemoteAction::Maps;
    if (!allowed(listing ? page_limits_ : action_limits_, profile,
                 listing ? kSecond / 10 : kSecond)) {
        reject_action(peer, ModerationKind::SlowDown, net);
        return;
    }
    const bool targets_peer =
        msg.action >= RemoteAction::Warn && msg.action <= RemoteAction::BanProfile;
    const bool ok = listing || ((!targets_peer || msg.target != peer) && apply_admin(msg, net));
    eng::log::info("[admin] peer {} {} target {} reason {} minutes {} {}", peer,
                   action_name(msg.action), msg.target, report_reason_name(msg.reason), msg.minutes,
                   ok ? "ok" : "denied");
    if (listing)
        send_reliable(peer, admin_page(msg.action, msg.target), net);
    else
        notice(peer, ok ? ModerationKind::Done : ModerationKind::Denied, net);
}
}  // namespace game
