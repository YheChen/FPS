#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "game/server/server_game.h"
#include "game/shared/protocol.h"

namespace game {
class WordFilter;

// Only server-generated digests ever name files. JSON, uploader, ordering
// and vote identities share one atomic record per published layout.
class MapLibrary {
public:
    static constexpr std::size_t kCapacity = 128;
    static constexpr std::size_t kPerProfile = 8;
    static constexpr std::size_t kFeatured = 3;
    static constexpr std::size_t kMaxVoters = 4096;
    MapLibrary() = default;
    explicit MapLibrary(std::filesystem::path directory);
    static bool valid_record(std::istream& input) { return MapLibrary{}.read_record(input); }
    LibraryStatus publish(std::string_view owner, std::string_view json, const WordFilter& filter);
    LibraryPageMsg list(LibraryAction order, std::uint16_t page, std::string_view profile) const;
    std::string_view json(std::string_view path) const;
    std::string_view owner(std::string_view path) const;
    const LibraryEntry* find(std::string_view path) const;
    LibraryStatus vote(std::string_view path, std::string_view profile);
    bool played(std::string_view path);
    LibraryStatus remove(std::string_view path);
    LibraryStatus feature(std::string_view path, bool enabled);
    std::vector<MapGeometry> featured() const;

private:
    struct Record {
        LibraryEntry entry;
        std::uint64_t sequence = 0;
        std::string publisher;
        std::shared_ptr<const std::string> data;
        std::set<std::string, std::less<>> voters;
    };

    bool load(const std::filesystem::path& path);
    bool read_record(std::istream& input, const std::filesystem::path* source = nullptr);
    bool save(const Record& record) const;
    std::filesystem::path file(const Record& record) const;
    bool at_limit(std::string_view profile) const;
    std::size_t featured_count() const;

    std::map<std::string, Record, std::less<>> maps_;
    std::filesystem::path directory_;
    std::uint64_t sequence_ = 0;
};
}  // namespace game
