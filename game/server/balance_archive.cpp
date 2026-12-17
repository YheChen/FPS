#include "game/server/balance_archive.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/core/log.h"

namespace game {
namespace {

namespace fs = std::filesystem;

struct LogFile {
    fs::path path;
    fs::file_time_type modified;
    std::uintmax_t bytes;
};

// The directory can also hold operator files. Only our exact millisecond
// names, including interrupted writes, belong to the retention policy.
std::optional<std::int64_t> match_id(std::u8string_view name) {
    if (!name.starts_with(u8"balance-") || !name.ends_with(u8".jsonl") || name.size() != 27)
        return std::nullopt;
    std::int64_t id = 0;
    for (const auto digit : name.substr(8, 13)) {
        if (digit < u8'0' || digit > u8'9')
            return std::nullopt;
        id = id * 10 + (digit - u8'0');
    }
    return id;
}

// Reserve space before writing even a temporary file. If we cannot account
// for every log or cannot evict one, refuse to grow the archive.
std::optional<fs::path> make_room(const fs::path& directory, std::uintmax_t budget) {
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec || !fs::is_directory(fs::symlink_status(directory, ec)))
        return std::nullopt;

    using namespace std::chrono;
    std::int64_t next = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    std::vector<LogFile> files;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        auto name = it->path().filename().u8string();
        const bool pending = name.ends_with(u8".tmp");
        if (pending)
            name.resize(name.size() - 4);
        const auto id = match_id(name);
        if (!id)
            continue;
        const auto status = it->symlink_status(ec);
        if (ec)
            return std::nullopt;
        if (!fs::is_regular_file(status))
            continue;
        if (pending) {
            files.push_back({it->path(), fs::file_time_type::min(), 0});
            continue;
        }
        // Rooms can finish on the same tick, even across a restart.
        next = std::max(next, *id + 1);
        const auto modified = it->last_write_time(ec);
        if (ec)
            return std::nullopt;
        const auto bytes = it->file_size(ec);
        if (ec)
            return std::nullopt;
        files.push_back({it->path(), modified, bytes});
    }
    if (ec)
        return std::nullopt;

    std::sort(files.begin(), files.end(), [](const LogFile& a, const LogFile& b) {
        return a.modified == b.modified ? a.path > b.path : a.modified > b.modified;
    });
    const auto cutoff = fs::file_time_type::clock::now() - days{30};
    for (const auto& file : files) {
        if (file.modified > cutoff && file.bytes <= budget) {
            budget -= file.bytes;
            continue;
        }
        budget = 0;  // Retire everything older, even if a smaller log would fit.
        fs::remove(file.path, ec);
        if (ec)
            return std::nullopt;
    }
    const fs::path name = std::format("balance-{:013}.jsonl", next);
    if (!match_id(name.u8string()))
        return std::nullopt;
    return directory / name;
}

}  // namespace

BalanceArchive::BalanceArchive(fs::path directory, std::uintmax_t max_bytes)
    : directory_(std::move(directory)), max_bytes_(max_bytes) {
    // A trailing slash or dot would make symlink_status follow a directory link.
    while (directory_.has_relative_path() && directory_.has_parent_path() &&
           (directory_.filename().empty() || directory_.filename() == "."))
        directory_ = directory_.parent_path();
    prune();
}

void BalanceArchive::prune() {
    if (!make_room(directory_, max_bytes_))
        eng::log::warn("Cannot prune the balance archive");
}

bool BalanceArchive::save(std::string_view jsonl) {
    if (jsonl.empty() || jsonl.size() > max_bytes_) {
        prune();
        return false;
    }
    const auto path = make_room(directory_, max_bytes_ - jsonl.size());
    if (!path)
        return false;
    auto pending = *path;
    pending += ".tmp";
    std::ofstream file(pending, std::ios::binary | std::ios::noreplace);
    if (!file)
        return false;
    file << jsonl;
    file.close();

    // A hard link publishes the complete match without replacing an existing
    // destination. A crash here leaves a removable .tmp.
    std::error_code ec;
    if (file.good())
        fs::create_hard_link(pending, *path, ec);
    const bool published = file.good() && !ec;
    fs::remove(pending, ec);
    return published;
}

}  // namespace game
