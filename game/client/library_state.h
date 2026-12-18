#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "game/shared/box_map.h"
#include "game/shared/protocol.h"

namespace game {

// Every path into play or preview consumes the same hash-checked transfer.
std::shared_ptr<const BoxMap> take_checked_map(MapTransfer& transfer, std::string_view path);
RoomSettingsMsg library_setup(const LibraryEntry& entry, MatchMode mode, std::size_t humans);

// Retain a single page and one verified preview per connection. No library
// geometry is installed as a live arena until a separate launch or welcome.
class LibraryState {
public:
    bool busy() const { return pending_.has_value(); }
    const std::optional<LibraryPageMsg>& page() const { return page_; }
    const LibraryEntry* entry(std::string_view path) const;
    std::shared_ptr<const BoxMap> preview(std::string_view path) const {
        return preview_path_ == path ? preview_ : nullptr;
    }
    const std::string& feedback() const { return feedback_; }
    const std::string& completed() const { return completed_; }
    void finished(std::string_view path);
    bool can_vote(std::string_view path) const;

    bool begin(const LibraryRequestMsg& request, bool admin);
    void receive(LibraryPageMsg page);
    void receive(const LibraryResultMsg& result, MapTransfer& transfer);
    void advance(float seconds);

private:
    void message(std::string text);
    std::optional<LibraryRequestMsg> pending_;
    std::optional<LibraryPageMsg> page_;
    std::shared_ptr<const BoxMap> preview_;
    std::string preview_path_;
    std::string completed_;
    std::string voted_;
    std::string feedback_;
    float remaining_ = 0;
    float timeout_ = 0;
};

}  // namespace game
