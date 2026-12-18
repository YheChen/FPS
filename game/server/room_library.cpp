#include "game/server/room_router.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/player_movement.h"

namespace game {
namespace {
constexpr auto kSecond = static_cast<std::uint64_t>(kTickRate);

void reply(std::uint32_t peer, const auto& message, eng::IServerTransport& net) {
    eng::ByteWriter writer;
    write(writer, message);
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
}
}  // namespace

void RoomRouter::handle_library(Room& room, std::uint32_t peer, const LibraryRequestMsg& msg,
                                eng::IServerTransport& net) {
    const auto& profile = room.profiles.at(peer);
    const auto key = profile.empty() ? "guest:" + net.remote_address(peer) : profile;
    const auto ready = [&] {
        switch (msg.action) {
            case LibraryAction::Newest:
            case LibraryAction::Popular:
                return allowed(browse_limits_, key, kSecond / 10);
            case LibraryAction::Download:
                return allowed(download_limits_, key, kSecond / 4);
            case LibraryAction::Publish:
                return allowed(publish_limits_, key, 5 * kSecond);
            case LibraryAction::Vote:
                return allowed(vote_limits_, key, kSecond);
            case LibraryAction::Report:
                return allowed(report_limits_, key, 30 * kSecond);
            case LibraryAction::Feature:
            case LibraryAction::Unfeature:
            case LibraryAction::Remove:
                return allowed(action_limits_, key, kSecond);
        }
        return false;
    };
    if (!ready()) {
        if (msg.action == LibraryAction::Publish && room.owner == peer)
            room.upload = {};
        auto& until = feedback_limits_[peer];
        if (moderation_tick_ >= until) {
            until = moderation_tick_ + kSecond / 10;
            reply(peer, LibraryResultMsg{msg.action, LibraryStatus::SlowDown, msg.map}, net);
        }
        return;
    }
    if (msg.action == LibraryAction::Newest || msg.action == LibraryAction::Popular) {
        room.library_views[peer] = msg;
        reply(peer, library_.list(msg.action, msg.page, profile), net);
        return;
    }
    const auto status = update_library(room, peer, msg, net);
    reply(peer, LibraryResultMsg{msg.action, status, msg.map}, net);
    if (msg.action == LibraryAction::Download)
        return;
    eng::log::info("[library] room {} peer {} action {} map {} status {}", room.number, peer,
                   static_cast<unsigned>(msg.action), msg.map, static_cast<unsigned>(status));
    if (msg.action >= LibraryAction::Remove && status == LibraryStatus::Ok)
        refresh_library(net);
}

LibraryStatus RoomRouter::update_library(Room& room, std::uint32_t peer,
                                         const LibraryRequestMsg& msg, eng::IServerTransport& net) {
    const auto& profile = room.profiles.at(peer);
    switch (msg.action) {
        case LibraryAction::Publish: {
            if (room.code.empty() || room.owner != peer)
                return LibraryStatus::Denied;
            if (room.game->phase() == MatchPhase::Playing || profile.empty()) {
                room.upload = {};
                return LibraryStatus::Denied;
            }
            const auto json = room.upload.take(msg.map);
            return library_.publish(profile, json, filter_);
        }
        case LibraryAction::Download: {
            const auto data = library_.json(msg.map);
            if (data.empty())
                return LibraryStatus::Missing;
            for (const auto& chunk : map_chunks(data))
                reply(peer, chunk, net);
            return LibraryStatus::Ok;
        }
        case LibraryAction::Vote: {
            if (!library_.find(msg.map))
                return LibraryStatus::Missing;
            const auto vote = room.eligible_votes.find(peer);
            if (vote == room.eligible_votes.end() || vote->second != msg.map || profile.empty())
                return LibraryStatus::Denied;
            return library_.vote(msg.map, profile);
        }
        case LibraryAction::Report: {
            const auto* entry = library_.find(msg.map);
            if (!entry)
                return LibraryStatus::Missing;
            PlayerReport report;
            report.time = static_cast<std::uint64_t>(wall_seconds());
            report.room = static_cast<std::uint32_t>(room.number);
            report.reason = msg.reason;
            report.map = msg.map;
            report.reporter = profile;
            report.target = library_.owner(msg.map);
            report.name = "Map " + entry->name.substr(0, kMaxNameLength - 4);
            const auto id = reports_.add(std::move(report));
            eng::log::info("[report] map {} reason {} report {}", msg.map,
                           report_reason_name(msg.reason), id);
            return id ? LibraryStatus::Ok : LibraryStatus::StorageError;
        }
        case LibraryAction::Remove:
        case LibraryAction::Feature:
        case LibraryAction::Unfeature:
            break;
        default:
            return LibraryStatus::Invalid;
    }

    // Never authorize from an old UI grant or the publication's author text.
    if (!reports_.admin(profile))
        return LibraryStatus::Denied;
    const bool remove = msg.action == LibraryAction::Remove;
    const bool feature = msg.action == LibraryAction::Feature;
    const auto* entry = library_.find(msg.map);
    if (!entry)
        return LibraryStatus::Missing;
    const bool rotation_changed = entry->featured != feature;
    const auto result = remove ? library_.remove(msg.map) : library_.feature(msg.map, feature);
    if (result != LibraryStatus::Ok)
        return result;
    if (rotation_changed)
        refresh_featured(&net);
    if (remove) {
        for (auto& current : rooms_) {
            std::erase_if(current.eligible_votes,
                          [&](const auto& item) { return item.second == msg.map; });
            if ((current.from_library || !current.game->shared_json().empty()) &&
                current.game->map_name() == msg.map) {
                current.retired = true;
                current.upload = {};
            }
        }
    }
    return LibraryStatus::Ok;
}

void RoomRouter::refresh_library(eng::IServerTransport& net) {
    // A removed or reordered entry must disappear from open pages. Preserve
    // each reader's page, sorting preference and personal vote flags.
    for (const auto& room : rooms_) {
        if (room.closed)
            continue;
        for (const auto& [peer, view] : room.library_views)
            if (!removing_.contains(peer))
                reply(peer, library_.list(view.action, view.page, room.profiles.at(peer)), net);
    }
}

void RoomRouter::finish_shared_match(Room& room) {
    const auto& path = room.game->map_name();
    if (room.retired || (!room.from_library && room.game->shared_json().empty()) ||
        !library_.find(path))
        return;
    if (!library_.played(path))
        eng::log::warn("Unable to save play count for shared map '{}'", path);
    // Late joiners at the results screen and spectators did not play.
    // Keep the last completed shared map across the intermission.
    for (auto peer : room.peers)
        if (!removing_.contains(peer) && !room.profiles.at(peer).empty() &&
            room.game->human_slot(peer))
            room.eligible_votes[peer] = path;
}

void RoomRouter::retire_map(Room& room, eng::IServerTransport& net) {
    // A live private game keeps its exact geometry until the result is final.
    // Never restart it from the in-memory copy after an admin removes it.
    RoomSettingsMsg settings{rotation_.front().name, rotation_.front().mode};
    settings.spectators = room.settings.spectators;
    if (!replace_game(room, settings, net)) {
        // More humans may have joined since starting on a two-seat operator map.
        settings.mode = MatchMode::Tdm;
        if (!replace_game(room, settings, net)) {
            room.game->hold_warmup(true);
            room.game->hold_intermission(true);
            return;
        }
    }
    room.settings = std::move(settings);
    room.competition = {};
    room.series_started = false;
    room.last_ready.clear();
    room.publish_competition(net, true);
}

}  // namespace game
