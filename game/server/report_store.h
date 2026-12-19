#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "game/shared/protocol.h"

namespace game {

struct PlayerReport {
    std::uint32_t id = 0;
    std::uint64_t time = 0;
    std::uint32_t room = 0;
    ReportReason reason = ReportReason::Other;
    std::string map, reporter, target, name, chat, replay;
};

AdminItem report_item(const PlayerReport& report);

// Local evidence only. A malformed file must never grant roles or be
// replaced with the partial results of a failed parse.
class ReportStore {
public:
    static constexpr std::size_t kCap = 128;
    ReportStore() = default;
    explicit ReportStore(const std::filesystem::path& directory);
    static bool valid_roles(std::istream& input) { return ReportStore{}.read_roles(input); }
    static bool valid_reports(std::istream& input) { return ReportStore{}.read_reports(input); }
    bool admin(std::string_view hash) const;
    bool set_admin(std::string_view hash, bool enabled);
    std::uint32_t add(PlayerReport report);
    const std::vector<PlayerReport>& reports() const { return reports_; }
    bool resolve(std::uint32_t id);
    void link_replay(std::string_view pending, std::string_view id);

private:
    bool read_roles(std::istream& input);
    bool read_reports(std::istream& input);
    bool save(const std::vector<PlayerReport>& rows, std::uint32_t next) const;
    std::uint32_t next_ = 1;
    std::filesystem::path roles_path_, reports_path_;
    bool roles_valid_ = true, reports_valid_ = true;
    std::set<std::string> admins_;
    std::vector<PlayerReport> reports_;
};

}  // namespace game
