#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "game/shared/protocol.h"

namespace game {

enum class AdminAction { Status, Suspects, Kick, Ban, Unban, Mute, Say, Map, Bots, Drain };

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

    bool ban(std::string_view address, std::int64_t seconds, std::int64_t now,
             std::string_view profile = {});
    bool unban(std::string_view address);
    bool banned(std::string_view address, std::int64_t now, std::string_view profile = {}) const;

private:
    void save() const;

    std::filesystem::path path_;
    struct Ban {
        std::int64_t expiry = 0;
        std::set<std::string> profiles;
    };
    std::map<std::string, Ban> entries_;
};

class WordFilter {
public:
    WordFilter() = default;
    explicit WordFilter(const std::filesystem::path& path);

    bool matches(std::string_view text) const;
    std::string mask(std::string_view text) const;

private:
    std::set<std::string> words_;
};

}  // namespace game
