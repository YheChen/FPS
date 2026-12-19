#include "game/server/report_store.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/core/log.h"
#include "game/shared/protocol.h"

namespace game {
namespace {
bool hash_ok(std::string_view key) {
    return key.size() == 40 && key.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

bool printable(std::string_view value) {
    return std::none_of(value.begin(), value.end(),
                        [](unsigned char c) { return c < 32 || c == 127; });
}

bool valid(const PlayerReport& row) {
    return row.id && row.time > 0 &&
           row.time <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) &&
           row.room && row.reason <= ReportReason::Other && !row.map.empty() &&
           row.map.size() <= 64 && (row.reporter.empty() || hash_ok(row.reporter)) &&
           (row.target.empty() || hash_ok(row.target)) && !row.name.empty() &&
           row.name.size() <= kMaxNameLength && row.chat.size() <= 360 && row.replay.size() <= 64 &&
           printable(row.map) && printable(row.name) && printable(row.chat) &&
           printable(row.replay);
}

template <class Write>
bool replace_file(const std::filesystem::path& path, Write write) {
    if (path.empty())
        return true;
    auto tmp = path;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    write(out);
    out.close();
    std::error_code error;
    if (out)
        std::filesystem::rename(tmp, path, error);
    if (error || !out) {
        eng::log::error("Cannot save '{}'", path.string());
        return false;
    }
    return true;
}

template <class Read>
bool load_file(const std::filesystem::path& path, Read read) {
    std::error_code error;
    if (!std::filesystem::exists(path, error) && !error)
        return true;
    if (std::filesystem::file_size(path, error) <= 256 * 1024 && !error) {
        std::ifstream file(path);
        if (file && read(file) && !file.bad())
            return true;
    }
    eng::log::error("Invalid or unavailable '{}', leaving file intact", path.string());
    return false;
}
}  // namespace

ReportStore::ReportStore(const std::filesystem::path& directory)
    : roles_path_(directory / "fps_admins.txt"), reports_path_(directory / "fps_reports.txt") {
    roles_valid_ =
        load_file(roles_path_, [this](std::istream& input) { return read_roles(input); });
    if (!roles_valid_)
        admins_.clear();
    reports_valid_ =
        load_file(reports_path_, [this](std::istream& input) { return read_reports(input); });
    if (!reports_valid_)
        reports_.clear();
}

bool ReportStore::read_roles(std::istream& input) {
    std::string line;
    while (std::getline(input, line)) {
        if (line.ends_with('\r'))
            line.pop_back();
        if (!hash_ok(line) || !admins_.insert(line).second || admins_.size() > 256)
            return false;
    }
    return !input.bad();
}

bool ReportStore::read_reports(std::istream& input) {
    std::string version;
    if (!(input >> version >> next_) || version != "FPSREPORT1" || !next_)
        return false;
    std::string line;
    if (!std::getline(input, line) || !line.empty())
        return false;
    auto last = next_;
    while (std::getline(input, line)) {
        std::istringstream in(line);
        PlayerReport row;
        unsigned int reason = 0;
        if (!(in >> row.id >> row.time >> row.room >> reason >> std::quoted(row.map) >>
              std::quoted(row.reporter) >> std::quoted(row.target) >> std::quoted(row.name) >>
              std::quoted(row.chat) >> std::quoted(row.replay)) ||
            !(in >> std::ws).eof() || reason > static_cast<unsigned int>(ReportReason::Other))
            return false;
        row.reason = static_cast<ReportReason>(reason);
        if (!valid(row) || row.id >= last || reports_.size() >= kCap)
            return false;
        last = row.id;
        reports_.push_back(std::move(row));
    }
    return !input.bad();
}

bool ReportStore::admin(std::string_view hash) const {
    return hash_ok(hash) && admins_.contains(std::string(hash));
}

bool ReportStore::set_admin(std::string_view hash, bool enabled) {
    if (!roles_valid_ || !hash_ok(hash))
        return false;
    auto updated = admins_;
    if (enabled)
        updated.insert(std::string(hash));
    else
        updated.erase(std::string(hash));
    if (updated.size() > 256 || !replace_file(roles_path_, [&](std::ostream& out) {
            for (const auto& key : updated)
                out << key << '\n';
        }))
        return false;
    admins_ = std::move(updated);
    return true;
}

bool ReportStore::save(const std::vector<PlayerReport>& rows, std::uint32_t next) const {
    return reports_valid_ && replace_file(reports_path_, [&](std::ostream& out) {
               out << "FPSREPORT1 " << next << '\n';
               for (const auto& row : rows)
                   out << row.id << ' ' << row.time << ' ' << row.room << ' '
                       << static_cast<unsigned int>(row.reason) << ' ' << std::quoted(row.map)
                       << ' ' << std::quoted(row.reporter) << ' ' << std::quoted(row.target) << ' '
                       << std::quoted(row.name) << ' ' << std::quoted(row.chat) << ' '
                       << std::quoted(row.replay) << '\n';
           });
}

std::uint32_t ReportStore::add(PlayerReport report) {
    report.id = next_;
    if (!valid(report) || next_ == std::numeric_limits<std::uint32_t>::max())
        return 0;
    auto updated = reports_;
    if (updated.size() == kCap)
        updated.pop_back();
    updated.insert(updated.begin(), std::move(report));
    if (!save(updated, next_ + 1))
        return 0;
    reports_ = std::move(updated);
    return next_++;
}

bool ReportStore::resolve(std::uint32_t id) {
    auto updated = reports_;
    if (!std::erase_if(updated, [id](const PlayerReport& row) { return row.id == id; }) ||
        !save(updated, next_))
        return false;
    reports_ = std::move(updated);
    return true;
}

void ReportStore::link_replay(std::string_view pending, std::string_view id) {
    if (pending.empty() || id.size() > 64 || !printable(id))
        return;
    auto updated = reports_;
    bool changed = false;
    for (auto& row : updated) {
        if (row.replay == pending) {
            row.replay = id;
            changed = true;
        }
    }
    if (changed && save(updated, next_))
        reports_ = std::move(updated);
}

AdminItem report_item(const PlayerReport& row) {
    // Keep full profile keys on disk. Prefixes distinguish duplicate display names.
    const auto code = [](const std::string& s) {
        return s.empty() ? std::string("guest") : s.substr(0, 8);
    };
    auto detail = std::format("Room {} / {} / time {} / {} reported {} / replay {} / chat {}",
                              row.room, row.map, row.time, code(row.reporter), code(row.target),
                              row.replay.empty() ? "unavailable" : row.replay,
                              row.chat.empty() ? "none" : row.chat);
    if (detail.size() > 600)
        detail.resize(600);
    return {row.id, std::format("#{} {} / {}", row.id, row.name, report_reason_name(row.reason)),
            std::move(detail)};
}

}  // namespace game
