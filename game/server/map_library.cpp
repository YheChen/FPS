#include "game/server/map_library.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <istream>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "game/server/moderation.h"
#include "game/shared/box_map.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

bool profile_id(std::string_view id) {
    return id.size() == 40 && id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

LibraryEntry describe(std::string_view json, const BoxMap& map) {
    return {custom_map_path(json), map.name, map.author, map.modes, 0, 0, false, false};
}
}  // namespace

MapLibrary::MapLibrary(std::filesystem::path directory) : directory_(std::move(directory)) {
    if (directory_.empty())
        return;
    std::error_code ec;
    std::filesystem::create_directories(directory_, ec);
    if (ec) {
        eng::log::error("Cannot create shared map directory: {}", ec.message());
        return;
    }
    for (std::filesystem::directory_iterator it(directory_, ec), end;
         !ec && it != end && maps_.size() < kCapacity; it.increment(ec)) {
        const auto& path = it->path();
        if (path.extension() == ".fpsmap" && profile_id(path.stem().string()) &&
            !it->is_symlink(ec) && !ec && it->is_regular_file(ec) && !ec && !load(path))
            eng::log::warn("Ignoring invalid shared map '{}'", path.filename().string());
    }
    if (ec)
        eng::log::warn("Unable to read the entire shared map library: {}", ec.message());
}

std::filesystem::path MapLibrary::file(const Record& record) const {
    return directory_ / (record.entry.map.substr(kCustomMapPrefix.size(), 40) + ".fpsmap");
}

bool MapLibrary::at_limit(std::string_view profile) const {
    return std::count_if(maps_.begin(), maps_.end(), [&](const auto& entry) {
               return entry.second.publisher == profile;
           }) >= static_cast<std::ptrdiff_t>(kPerProfile);
}

std::size_t MapLibrary::featured_count() const {
    return static_cast<std::size_t>(std::count_if(
        maps_.begin(), maps_.end(), [](const auto& entry) { return entry.second.entry.featured; }));
}

bool MapLibrary::load(const std::filesystem::path& path) {
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) > kBoxMapBytes + 41 * kMaxVoters + 256 || ec)
        return false;
    std::ifstream input(path, std::ios::binary);
    return read_record(input, &path);
}

bool MapLibrary::read_record(std::istream& input, const std::filesystem::path* source) {
    std::string magic;
    Record record;
    std::uint32_t plays = 0;
    unsigned int featured = 0;
    std::size_t votes = 0, length = 0;
    if (!(input >> magic >> record.sequence >> record.publisher >> plays >> featured >> votes >>
          length) ||
        magic != "FPSMAP1" || !record.sequence ||
        record.sequence == std::numeric_limits<std::uint64_t>::max() ||
        !profile_id(record.publisher) || at_limit(record.publisher) || featured > 1 ||
        (featured && featured_count() >= kFeatured) || votes > kMaxVoters || length == 0 ||
        length > kBoxMapBytes || input.get() != '\n')
        return false;
    for (std::size_t n = 0; n < votes; ++n) {
        std::string voter;
        if (!std::getline(input, voter) || !profile_id(voter) ||
            !record.voters.insert(voter).second)
            return false;
    }
    std::string json(length, '\0');
    if (!input.read(json.data(), static_cast<std::streamsize>(length)) ||
        input.peek() != std::char_traits<char>::eof())
        return false;
    std::string error;
    auto map = read_box_map(json, error);
    if (!map || !validate_box_map(*map).empty())
        return false;
    record.entry = describe(json, *map);
    if (source && *source != file(record))
        return false;
    record.entry.plays = plays;
    record.entry.featured = featured != 0;
    record.entry.votes = static_cast<std::uint32_t>(votes);
    record.data = std::make_shared<const std::string>(std::move(json));
    sequence_ = std::max(sequence_, record.sequence);
    const auto key = record.entry.map;
    return maps_.emplace(key, std::move(record)).second;
}

bool MapLibrary::save(const Record& record) const {
    if (directory_.empty())
        return true;
    const auto path = file(record);
    auto tmp = path;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << "FPSMAP1 " << record.sequence << ' ' << record.publisher << ' ' << record.entry.plays
        << ' ' << record.entry.featured << ' ' << record.voters.size() << ' ' << record.data->size()
        << '\n';
    for (const auto& voter : record.voters)
        out << voter << '\n';
    out << *record.data;
    out.close();
    if (!out)
        return false;
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

LibraryStatus MapLibrary::publish(std::string_view owner, std::string_view json,
                                  const WordFilter& filter) {
    if (!profile_id(owner))
        return LibraryStatus::Denied;
    if (json.empty() || json.size() > kBoxMapBytes)
        return LibraryStatus::Invalid;
    if (maps_.contains(custom_map_path(json)))
        return LibraryStatus::Duplicate;
    if (maps_.size() >= kCapacity || sequence_ >= std::numeric_limits<std::uint64_t>::max() - 1)
        return LibraryStatus::Full;
    if (at_limit(owner))
        return LibraryStatus::Limit;
    std::string error;
    auto map = read_box_map(json, error);
    if (!map)
        return LibraryStatus::Invalid;
    if (filter.matches(map->name) || filter.matches(map->author))
        return LibraryStatus::Filtered;
    if (!validate_box_map(*map).empty())
        return LibraryStatus::Invalid;
    Record record;
    record.entry = describe(json, *map);
    record.sequence = sequence_ + 1;
    record.publisher = owner;
    record.data = std::make_shared<const std::string>(json);
    if (!save(record))
        return LibraryStatus::StorageError;
    ++sequence_;
    const auto path = record.entry.map;
    maps_.emplace(path, std::move(record));
    return LibraryStatus::Ok;
}

LibraryPageMsg MapLibrary::list(LibraryAction order, std::uint16_t page,
                                std::string_view profile) const {
    std::vector<const Record*> rows;
    for (const auto& row : maps_)
        rows.push_back(&row.second);
    std::stable_sort(rows.begin(), rows.end(), [order](auto* a, auto* b) {
        if (order == LibraryAction::Popular && a->entry.votes != b->entry.votes)
            return a->entry.votes > b->entry.votes;
        return a->sequence > b->sequence;
    });
    const auto start = static_cast<std::size_t>(page) * kLibraryPageSize;
    const auto end = std::min(rows.size(), start + kLibraryPageSize);
    LibraryPageMsg reply{order, page, end < rows.size(), {}};
    for (auto i = start; i < end; ++i) {
        reply.items.push_back(rows[i]->entry);
        reply.items.back().voted = rows[i]->voters.contains(profile);
    }
    return reply;
}

const LibraryEntry* MapLibrary::find(std::string_view path) const {
    const auto it = maps_.find(path);
    return it == maps_.end() ? nullptr : &it->second.entry;
}

std::string_view MapLibrary::json(std::string_view path) const {
    const auto it = maps_.find(path);
    return it == maps_.end() ? std::string_view{} : std::string_view(*it->second.data);
}

std::string_view MapLibrary::owner(std::string_view path) const {
    const auto it = maps_.find(path);
    return it == maps_.end() ? std::string_view{} : std::string_view(it->second.publisher);
}

LibraryStatus MapLibrary::vote(std::string_view path, std::string_view profile) {
    if (!profile_id(profile))
        return LibraryStatus::Denied;
    auto it = maps_.find(path);
    if (it == maps_.end())
        return LibraryStatus::Missing;
    auto& record = it->second;
    if (record.voters.contains(profile))
        return LibraryStatus::Duplicate;
    if (record.voters.size() >= kMaxVoters)
        return LibraryStatus::Full;
    const auto inserted = record.voters.emplace(profile).first;
    if (!save(record)) {
        record.voters.erase(inserted);
        return LibraryStatus::StorageError;
    }
    ++record.entry.votes;
    return LibraryStatus::Ok;
}

bool MapLibrary::played(std::string_view path) {
    auto it = maps_.find(path);
    if (it == maps_.end())
        return false;
    auto& record = it->second;
    if (record.entry.plays == std::numeric_limits<std::uint32_t>::max())
        return true;
    ++record.entry.plays;
    if (save(record))
        return true;
    --record.entry.plays;
    return false;
}

LibraryStatus MapLibrary::feature(std::string_view path, bool enabled) {
    auto it = maps_.find(path);
    if (it == maps_.end())
        return LibraryStatus::Missing;
    auto& record = it->second;
    if (record.entry.featured == enabled)
        return LibraryStatus::Ok;
    if (enabled && featured_count() >= kFeatured)
        return LibraryStatus::Limit;
    // A duel's two-seat rule is incompatible with general public rooms.
    if (enabled && record.entry.modes.size() == 1 && record.entry.modes.front() == MatchMode::Duel)
        return LibraryStatus::Invalid;
    record.entry.featured = enabled;
    if (!save(record)) {
        record.entry.featured = !enabled;
        return LibraryStatus::StorageError;
    }
    return LibraryStatus::Ok;
}

LibraryStatus MapLibrary::remove(std::string_view path) {
    auto it = maps_.find(path);
    if (it == maps_.end())
        return LibraryStatus::Missing;
    if (!directory_.empty()) {
        std::error_code ec;
        std::filesystem::remove(file(it->second), ec);
        if (ec)
            return LibraryStatus::StorageError;
    }
    maps_.erase(it);
    return LibraryStatus::Ok;
}

std::vector<MapGeometry> MapLibrary::featured() const {
    std::vector<MapGeometry> result;
    for (const auto& [path, record] : maps_) {
        if (!record.entry.featured)
            continue;
        std::string error;
        auto map = read_box_map(*record.data, error);
        MapGeometry geometry;
        if (!map || !validate_box_map(*map, &geometry.markers).empty())
            continue;
        const auto mode = std::find_if(map->modes.begin(), map->modes.end(),
                                       [](auto m) { return m != MatchMode::Duel; });
        if (mode == map->modes.end())
            continue;
        geometry.name = path;
        geometry.mode = *mode;
        geometry.meshes = box_meshes(*map);
        geometry.custom = std::make_shared<BoxMap>(std::move(*map));
        geometry.shared_json = record.data;
        result.push_back(std::move(geometry));
    }
    return result;
}
}  // namespace game
