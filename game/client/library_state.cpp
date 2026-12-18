#include "game/client/library_state.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/shared/box_map.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

std::string failure(LibraryAction action, LibraryStatus status) {
    switch (status) {
        case LibraryStatus::Missing:
            return "This map is no longer available.";
        case LibraryStatus::Invalid:
            return "Invalid map. Check the layout and modes in the editor.";
        case LibraryStatus::Filtered:
            return "Choose another map name or author, save the slot and try again.";
        case LibraryStatus::Full:
            return "The map library is full.";
        case LibraryStatus::Limit:
            return action == LibraryAction::Publish ? "This profile has reached its map limit."
                                                    : "The featured list is full.";
        case LibraryStatus::Duplicate:
            return action == LibraryAction::Vote ? "You already voted for this map."
                                                 : "This map is already in the library.";
        case LibraryStatus::SlowDown:
            return "Please wait before trying again.";
        case LibraryStatus::StorageError:
            return "The server could not save the change.";
        case LibraryStatus::Denied:
            return action == LibraryAction::Vote
                       ? "Finish an online match on this map before voting."
                       : "The server declined this action.";
        case LibraryStatus::Ok:
            break;
    }
    return {};
}

}  // namespace

std::shared_ptr<const BoxMap> take_checked_map(MapTransfer& transfer, std::string_view path) {
    const auto json = transfer.take(path);
    if (json.empty())
        return {};
    std::string error;
    auto map = read_box_map(json, error);
    if (!map || !validate_box_map(*map).empty())
        return {};
    return std::make_shared<BoxMap>(std::move(*map));
}

RoomSettingsMsg library_setup(const LibraryEntry& entry, MatchMode mode, std::size_t humans) {
    RoomSettingsMsg setup{entry.map, mode};
    setup.ready_up = true;
    const std::size_t capacity = mode == MatchMode::Duel ? std::size_t{2} : kMaxPlayers;
    if (mode != MatchMode::Survival && humans < capacity)
        setup.bots = static_cast<std::uint8_t>(std::min<std::size_t>(5, capacity - humans));
    return setup;
}

const LibraryEntry* LibraryState::entry(std::string_view path) const {
    if (page_)
        for (const auto& item : page_->items)
            if (item.map == path)
                return &item;
    return nullptr;
}

void LibraryState::finished(std::string_view path) {
    if (path.starts_with(kCustomMapPrefix))
        completed_ = path;
}

bool LibraryState::can_vote(std::string_view path) const {
    const auto* item = entry(path);
    return !path.empty() && path == completed_ && path != voted_ && (!item || !item->voted);
}

bool LibraryState::begin(const LibraryRequestMsg& request, bool admin) {
    if (busy())
        return false;
    switch (request.action) {
        case LibraryAction::Newest:
        case LibraryAction::Popular:
        case LibraryAction::Publish:
            break;
        case LibraryAction::Vote:
            if (!can_vote(request.map))
                return false;
            break;
        case LibraryAction::Feature:
        case LibraryAction::Unfeature:
        case LibraryAction::Remove:
            if (!admin)
                return false;
            [[fallthrough]];
        case LibraryAction::Report:
        case LibraryAction::Download:
            if (!entry(request.map))
                return false;
            break;
    }
    pending_ = request;
    timeout_ = 12;
    return true;
}

void LibraryState::receive(LibraryPageMsg page) {
    // Feature and removal changes push a refresh to everyone viewing this
    // page. Never let a stale refresh change the requested order or index.
    if (pending_ && pending_->action <= LibraryAction::Popular) {
        if (pending_->action != page.order || pending_->page != page.page)
            return;
        pending_.reset();
    } else if (!page_ || page_->order != page.order || page_->page != page.page) {
        return;
    }
    page_ = std::move(page);
    if (preview_ && !entry(preview_path_)) {
        preview_.reset();
        preview_path_.clear();
    }
}

void LibraryState::receive(const LibraryResultMsg& result, MapTransfer& transfer) {
    if (!pending_ || pending_->action != result.action || pending_->map != result.map)
        return;
    pending_.reset();
    if (result.status == LibraryStatus::Missing ||
        (result.status == LibraryStatus::Ok && result.action == LibraryAction::Remove)) {
        if (page_)
            std::erase_if(page_->items, [&](const auto& row) { return row.map == result.map; });
        if (preview_path_ == result.map) {
            preview_.reset();
            preview_path_.clear();
        }
        if (completed_ == result.map)
            completed_.clear();
    }
    if (result.status != LibraryStatus::Ok) {
        if (result.action == LibraryAction::Vote && result.status == LibraryStatus::Duplicate)
            voted_ = result.map;
        message(failure(result.action, result.status));
        return;
    }
    switch (result.action) {
        case LibraryAction::Download: {
            const auto* row = entry(result.map);
            auto map = take_checked_map(transfer, result.map);
            if (!map || !row || map->name != row->name || map->author != row->author ||
                map->modes != row->modes) {
                message("Map verification failed. Refresh and try again.");
                return;
            }
            preview_path_ = result.map;
            preview_ = std::move(map);
            feedback_.clear();
            break;
        }
        case LibraryAction::Publish:
            message("Map published. Other players can now find it in Newest.");
            break;
        case LibraryAction::Vote:
            voted_ = result.map;
            if (page_)
                for (auto& row : page_->items)
                    if (row.map == result.map && !row.voted) {
                        row.voted = true;
                        if (row.votes < std::numeric_limits<std::uint32_t>::max())
                            ++row.votes;
                    }
            message("Upvote recorded.");
            break;
        case LibraryAction::Report:
            message("Map report sent for review.");
            break;
        case LibraryAction::Remove:
            message("Map removed.");
            break;
        case LibraryAction::Feature:
            message("Map featured for public matches.");
            break;
        case LibraryAction::Unfeature:
            message("Map removed from featured maps.");
            break;
        default:
            break;
    }
}

void LibraryState::message(std::string text) {
    feedback_ = std::move(text);
    remaining_ = 7;
}

void LibraryState::advance(float seconds) {
    if (remaining_ > 0 && (remaining_ -= seconds) <= 0)
        feedback_.clear();
    if (busy() && (timeout_ -= seconds) <= 0) {
        pending_.reset();
        message("No reply from the map library. Please try again.");
    }
}

}  // namespace game
