#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "game/shared/protocol.h"

namespace game {

enum class AdminAction {
    Status,
    Suspects,
    Kick,
    Ban,
    Unban,
    Mute,
    Say,
    Map,
    Bots,
    Drain,
    Reports,
    AdminAdd,
    AdminRemove,
    BanProfile
};

struct AdminCommand {
    AdminAction action = AdminAction::Status;
    std::uint32_t id = 0;      // server-wide peer id
    std::int64_t seconds = 0;  // a ban without a duration lasts until unban
    std::string text;          // unban address, announcement or map name
    std::optional<MatchMode> mode;
    int bots = 0;
};

std::optional<AdminCommand> parse_admin(std::string_view line);

// Owned by the dedicated server. Only stdin can feed the console, and an
// unfinished line must never hold up a simulation tick.
class AdminConsole {
public:
    std::vector<std::string> poll_console();

private:
    std::string pending_;
    bool closed_ = false;
};

// Times are Unix seconds supplied by the host, outside the simulation. A
// default-constructed store is memory-only. With a file, each change is
// saved immediately. A disk failure is logged and leaves enforcement live.
class BanStore {
public:
    BanStore() = default;
    explicit BanStore(std::filesystem::path path);
    static bool valid_records(std::istream& input) { return BanStore{}.read_records(input); }

    bool ban(std::string_view address, std::int64_t seconds, std::int64_t now,
             std::string_view profile = {}, ReportReason reason = ReportReason::Other);
    bool ban_profile(std::string_view profile, std::int64_t seconds, std::int64_t now,
                     ReportReason reason = ReportReason::Other);
    std::optional<ReportReason> ban_reason(std::string_view address, std::int64_t now,
                                           std::string_view profile = {}) const;
    AdminPageMsg list(std::int64_t now, std::uint32_t index) const;
    bool unban_id(std::uint32_t id);
    bool unban(std::string_view address);
    bool banned(std::string_view address, std::int64_t now, std::string_view profile = {}) const;

private:
    bool read_records(std::istream& input);
    bool add(std::string key, std::int64_t seconds, std::int64_t now, std::string_view profile,
             ReportReason reason);
    void save() const;

    std::filesystem::path path_;
    struct Ban {
        std::uint32_t id = 0;
        std::int64_t expiry = 0;
        ReportReason reason = ReportReason::Other;
        std::set<std::string> profiles;
    };
    std::uint32_t next_id_ = 1;
    std::map<std::string, Ban> entries_;
};

class WordFilter {
public:
    WordFilter() = default;
    explicit WordFilter(const std::filesystem::path& path);
    static bool valid_words(std::istream& input) { return WordFilter{}.read_words(input); }

    bool matches(std::string_view text) const;
    std::string mask(std::string_view text) const;
    // Display names also catch disguised words. Guests can play without ranking.
    bool blocked_name(std::string_view name) const;
    bool rankable_name(std::string_view name) const;

private:
    bool read_words(std::istream& input, const std::filesystem::path* source = nullptr);
    std::set<std::string> words_;
    // Keep the reported slurs off public boards even without a word list.
    std::set<std::string> name_words_{"nigga", "nigger"};
};

}  // namespace game
