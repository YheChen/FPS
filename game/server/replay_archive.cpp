#include "game/server/replay_archive.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "game/server/status.h"
#include "game/shared/objectives.h"
#include "game/shared/replay.h"

namespace game {
namespace {

namespace fs = std::filesystem;
constexpr std::size_t kRetained = 20;

// A fixed-width millisecond timestamp sorts chronologically on disk. Only
// files in this namespace belong to the archive, never a named --record.
bool archive_file(std::string_view name) {
    return name.size() == 20 && name.ends_with(".replay") &&
           name.find_first_not_of("0123456789") == 13;
}

bool regular_file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(path, ec));
}

bool remove_old(const fs::path& path) {
    std::error_code ec;
    fs::remove(path, ec);
    if (ec)
        eng::log::warn("Cannot retire replay '{}': {}", path.string(), ec.message());
    return !ec;
}

}  // namespace

ReplayArchive::ReplayArchive(fs::path directory, Access access)
    : directory_(std::move(directory)), access_(access) {
    std::error_code ec;
    if (access_ == Access::ReadWrite)
        fs::create_directories(directory_, ec);
    std::vector<std::string> names;
    for (fs::directory_iterator it(directory_, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (archive_file(name) && regular_file(it->path()))
            names.push_back(name);
    }
    if (ec) {
        if (access_ == Access::ReadWrite)
            eng::log::warn("Cannot index replays in '{}': {}", directory_.string(), ec.message());
        access_ = Access::ReadOnly;
        return;
    }

    std::sort(names.begin(), names.end(), std::greater<>{});
    for (const auto& name : names) {
        const auto path = directory_ / name;
        if (entries_.size() >= kRetained) {
            if (access_ == Access::ReadWrite)
                remove_old(path);
            continue;
        }
        auto& entry = entries_.emplace_back();
        entry.id = name.substr(0, 13);
        const auto size = fs::file_size(path, ec);
        if (!ec && size > 0 && size <= kMaxReplayBytes) {
            if (const auto replay = read_replay_file(path)) {
                entry.map = replay->map_path;
                entry.mode = match_mode_name(replay->mode);
                entry.ticks = replay->end_tick - replay->start_tick;
                entry.bytes = size;
            }
        }
    }
}

bool ReplayArchive::save(const Replay& replay) {
    if (access_ != Access::ReadWrite)
        return false;
    using namespace std::chrono;
    auto id =
        std::to_string(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
    // Several rooms can finish on the same tick, even across a restart.
    if (!entries_.empty() && id <= entries_.front().id)
        id = std::to_string(std::stoll(entries_.front().id) + 1);
    const auto name = id + ".replay";
    const auto path = directory_ / name;
    const auto pending = directory_ / (name + ".tmp");
    std::error_code ec;
    if (!archive_file(name) || fs::symlink_status(path, ec).type() != fs::file_type::not_found ||
        fs::symlink_status(pending, ec).type() != fs::file_type::not_found)
        return false;
    if (!write_replay_file(pending, replay)) {
        fs::remove(pending, ec);
        return false;
    }
    const auto bytes = fs::file_size(pending, ec);
    if (ec || bytes == 0 || bytes > kMaxReplayBytes) {
        fs::remove(pending, ec);
        return false;
    }
    fs::rename(pending, path, ec);
    if (ec) {
        fs::remove(pending, ec);
        return false;
    }
    if (entries_.size() == kRetained) {
        if (!remove_old(directory_ / (entries_.back().id + ".replay"))) {
            fs::remove(path, ec);
            return false;
        }
        entries_.pop_back();
    }
    entries_.insert(entries_.begin(),
                    Entry{id, replay.map_path, std::string(match_mode_name(replay.mode)),
                          replay.end_tick - replay.start_tick, bytes});
    return true;
}

std::string ReplayArchive::list_json() const {
    std::string result = "[";
    for (const auto& entry : entries_) {
        if (result.size() > 1)
            result += ',';
        result +=
            std::format(R"({{"id":"{}","map":{},"mode":"{}","ticks":{},"playable":{}}})", entry.id,
                        json_string(entry.map), entry.mode, entry.ticks, entry.bytes != 0);
    }
    result += ']';
    return result;
}

std::optional<std::ifstream> ReplayArchive::open(std::string_view id) const {
    const auto it = std::find_if(entries_.begin(), entries_.end(),
                                 [id](const Entry& entry) { return entry.id == id; });
    if (it == entries_.end() || it->bytes == 0)
        return std::nullopt;
    const auto path = directory_ / (it->id + ".replay");
    if (!regular_file(path))
        return std::nullopt;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != static_cast<std::streamoff>(it->bytes))
        return std::nullopt;
    return file;
}

std::optional<std::string> ReplayArchive::download(std::string_view id) const {
    auto file = open(id);
    if (!file)
        return std::nullopt;
    const auto size = static_cast<std::streamsize>(file->tellg());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!file->seekg(0).read(bytes.data(), size))
        return std::nullopt;
    return bytes;
}

}  // namespace game
