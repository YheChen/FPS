#include "game/server/moderation.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <istream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include "game/shared/protocol.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <conio.h>
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#include <cerrno>
#endif

#include "engine/core/log.h"
#include "engine/net/transport.h"
#include "game/shared/objectives.h"

namespace game {
namespace {

constexpr std::size_t kMaxLine = 512;

bool valid_hash(std::string_view hash) {
    return hash.size() == 40 &&
           hash.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

std::string_view take_word(std::string_view& text) {
    const auto word = text.substr(0, text.find_first_of(" \t"));
    text = trim(text.substr(word.size()));
    return word;
}

template <class T>
bool number(std::string_view text, T& value) {
    if (text.empty() || text.front() == '-')
        return false;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

// One bounded read per poll. Reading to the next newline here can stall a
// match if a pipe (including docker attach) has only written half a command.
std::size_t read_stdin(std::span<char> buffer, bool& closed) {
#if defined(_WIN32)
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    const DWORD type = GetFileType(input);
    if (type == FILE_TYPE_CHAR) {
        DWORD mode = 0;
        if (!GetConsoleMode(input, &mode)) {  // e.g. NUL
            closed = true;
            return 0;
        }
        std::size_t count = 0;
        for (std::size_t i = 0; i < buffer.size() && _kbhit() != 0; ++i) {
            const int key = _getch();
            if (key == 0 || key == 0xE0) {
                _getch();  // second byte of a function or arrow key
                continue;
            }
            _putch(key);
            if (key == '\r')
                _putch('\n');
            if (key == '\b') {
                _putch(' ');
                _putch('\b');
            }
            buffer[count++] = key == '\r' ? '\n' : static_cast<char>(key);
        }
        return count;
    }
    DWORD available = static_cast<DWORD>(buffer.size());
    if (type == FILE_TYPE_PIPE) {
        if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) {
            closed = true;
            return 0;
        }
        if (available == 0)
            return 0;
    } else if (type != FILE_TYPE_DISK) {
        closed = true;
        return 0;
    }
    DWORD bytes = 0;
    const auto limit = std::min(available, static_cast<DWORD>(buffer.size()));
    if (!ReadFile(input, buffer.data(), limit, &bytes, nullptr) || bytes == 0)
        closed = true;
    return bytes;
#else
    pollfd input{STDIN_FILENO, POLLIN, 0};
    const int ready = ::poll(&input, 1, 0);
    if (ready <= 0) {
        closed = ready < 0 && errno != EINTR;
        return 0;
    }
    const auto bytes = ::read(input.fd, buffer.data(), buffer.size());
    if (bytes <= 0) {
        closed = bytes == 0 || (errno != EINTR && errno != EAGAIN);
        return 0;
    }
    return static_cast<std::size_t>(bytes);
#endif
}

// Byte-for-byte folding keeps every matching span at the same position in
// the original text. Punctuation, spacing and unlisted words stay intact.
constexpr std::string_view kWordChars = "abcdefghijklmnopqrstuvwxyz0123456789";

std::string fold(std::string_view text) {
    std::string result{text};
    for (auto& c : result) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        else if (c == '0')
            c = 'o';
        else if (c == '1')
            c = 'i';
        else if (c == '3')
            c = 'e';
        else if (c == '@')
            c = 'a';
        else if (c == '$')
            c = 's';
    }
    return result;
}

}  // namespace

std::optional<AdminCommand> parse_admin(std::string_view line) {
    if (line.size() > kMaxLine)
        return std::nullopt;
    if (line.ends_with('\r'))
        line.remove_suffix(1);
    if (std::any_of(line.begin(), line.end(),
                    [](unsigned char c) { return (c < ' ' && c != '\t') || c == 0x7F; }))
        return std::nullopt;

    AdminCommand command;
    line = trim(line);
    const auto verb = take_word(line);
    if (verb == "status") {
        command.action = AdminAction::Status;
    } else if (verb == "drain") {
        command.action = AdminAction::Drain;
    } else if (verb == "suspects") {
        command.action = AdminAction::Suspects;
    } else if (verb == "reports") {
        command.action = AdminAction::Reports;
    } else if (verb == "admin") {
        const auto subcommand = take_word(line);
        if ((subcommand != "add" && subcommand != "remove") || !number(take_word(line), command.id))
            return std::nullopt;
        command.action = subcommand == "add" ? AdminAction::AdminAdd : AdminAction::AdminRemove;
    } else if (verb == "kick" || verb == "mute" || verb == "ban" || verb == "banprofile") {
        if (!number(take_word(line), command.id))
            return std::nullopt;
        if (verb == "ban" || verb == "banprofile") {
            command.action = verb == "ban" ? AdminAction::Ban : AdminAction::BanProfile;
            if (!line.empty()) {
                std::uint32_t minutes = 0;
                if (!number(take_word(line), minutes) || minutes == 0)
                    return std::nullopt;
                command.seconds = static_cast<std::int64_t>(minutes) * 60;
            }
        } else {
            command.action = verb == "kick" ? AdminAction::Kick : AdminAction::Mute;
        }
    } else if (verb == "unban") {
        command.action = AdminAction::Unban;
        const auto key = take_word(line);
        command.text = valid_hash(key) ? std::string(key) : eng::normalize_address(key);
        if (command.text.empty())
            return std::nullopt;
    } else if (verb == "say") {
        if (line.empty() || line.size() > kMaxChatLength ||
            line.find('\t') != std::string_view::npos)
            return std::nullopt;
        command.action = AdminAction::Say;
        command.text = line;
        return command;
    } else if (verb == "map") {
        command.action = AdminAction::Map;
        command.text = take_word(line);
        if (command.text.empty() || command.text.size() > 64)  // MapChangeMsg
            return std::nullopt;
        if (!line.empty()) {
            command.mode = match_mode_from_name(take_word(line));
            if (!command.mode)
                return std::nullopt;
        }
    } else if (verb == "bots") {
        command.action = AdminAction::Bots;
        if (!number(take_word(line), command.bots) || command.bots > kMaxPlayers)
            return std::nullopt;
    } else {
        return std::nullopt;
    }
    if (!line.empty())
        return std::nullopt;
    return command;
}

std::vector<std::string> AdminConsole::poll_console() {
    std::vector<std::string> lines;
    if (closed_)
        return lines;
    std::array<char, 1024> buffer;
    const auto count = read_stdin(buffer, closed_);
    for (const char c : std::string_view{buffer.data(), count}) {
        if (c == '\n') {
            lines.push_back(std::move(pending_));
            pending_.clear();
        } else if (pending_.size() <= kMaxLine) {
            // Keep one extra byte so the parser rejects an oversized line
            // in its entirety, even if the prefix is a valid command.
            if (c == '\b') {
                if (!pending_.empty())
                    pending_.pop_back();
            } else {
                pending_ += c;
            }
        }
    }
    if (closed_ && !pending_.empty())
        lines.push_back(std::move(pending_));
    return lines;
}

BanStore::BanStore(std::filesystem::path path) : path_(std::move(path)) {
    if (path_.empty())
        return;
    std::error_code ec;
    if (!std::filesystem::exists(path_, ec) && !ec)
        return;
    std::ifstream file(path_);
    if (!read_records(file)) {
        // Preserve valid rows in memory and leave the original for recovery.
        eng::log::error("Cannot read all bans from '{}', saving disabled", path_.string());
        path_.clear();
    }
}

bool BanStore::read_records(std::istream& file) {
    bool valid = file.good();
    std::string line;
    while (std::getline(file, line)) {
        if (line.ends_with('\r'))
            line.pop_back();
        auto rest = trim(line);
        const auto key = take_word(rest);
        const auto address = valid_hash(key) ? std::string(key) : eng::normalize_address(key);
        Ban entry;
        entry.id = next_id_++;
        if (address.empty() || !number(take_word(rest), entry.expiry)) {
            valid = false;
            continue;
        }
        // Legacy files have no reason token after the expiry.
        if (rest.starts_with("reason=")) {
            unsigned int reason = 0;
            if (!number(take_word(rest).substr(7), reason) ||
                reason > static_cast<unsigned int>(ReportReason::Other)) {
                valid = false;
                continue;
            }
            entry.reason = static_cast<ReportReason>(reason);
        }
        while (!rest.empty()) {
            const auto hash = take_word(rest);
            if (valid_hash(hash))
                entry.profiles.emplace(hash);
            else
                valid = false;
        }
        if (!entries_.emplace(address, std::move(entry)).second)
            valid = false;
    }
    return valid && !file.bad();
}

void BanStore::save() const {
    if (path_.empty())
        return;
    auto temporary = path_;
    temporary += ".tmp";
    std::ofstream file(temporary);
    for (const auto& [address, entry] : entries_) {
        file << address << ' ' << entry.expiry
             << " reason=" << static_cast<unsigned int>(entry.reason);
        for (const auto& hash : entry.profiles)
            file << ' ' << hash;
        file << '\n';
    }
    file.close();
    if (!file) {
        eng::log::error("Cannot write bans to '{}'", temporary.string());
        return;
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path_, ec);
    if (ec)
        eng::log::error("Cannot replace '{}': {}", path_.string(), ec.message());
}

bool BanStore::ban(std::string_view address, std::int64_t seconds, std::int64_t now,
                   std::string_view profile, ReportReason reason) {
    return add(eng::normalize_address(address), seconds, now, profile, reason);
}

bool BanStore::ban_profile(std::string_view profile, std::int64_t seconds, std::int64_t now,
                           ReportReason reason) {
    return valid_hash(profile) && add(std::string(profile), seconds, now, {}, reason);
}

bool BanStore::add(std::string key, std::int64_t seconds, std::int64_t now,
                   std::string_view profile, ReportReason reason) {
    if (key.empty() || reason > ReportReason::Other || (!profile.empty() && !valid_hash(profile)) ||
        seconds < 0 || now < 0 || seconds > std::numeric_limits<std::int64_t>::max() - now)
        return false;
    std::erase_if(entries_, [now](const auto& entry) {
        return entry.second.expiry != 0 && entry.second.expiry <= now;
    });
    // A ten-minute vote kick must not shorten an administrator's ban.
    const auto expiry = seconds == 0 ? 0 : now + seconds;
    auto [it, inserted] = entries_.try_emplace(key);
    auto& ban = it->second;
    if (inserted)
        ban.id = next_id_++;
    if (inserted || expiry == 0 || (ban.expiry != 0 && expiry > ban.expiry)) {
        ban.expiry = expiry;
        ban.reason = reason;
    }
    if (!profile.empty())
        ban.profiles.emplace(profile);
    save();
    return true;
}

bool BanStore::unban(std::string_view address) {
    const bool profile = valid_hash(address);
    const auto key = profile ? std::string(address) : eng::normalize_address(address);
    bool removed = entries_.erase(key) != 0;
    if (profile) {
        for (auto& entry : entries_)
            removed |= entry.second.profiles.erase(key) != 0;
    }
    if (!removed)
        return false;
    save();
    return true;
}

bool BanStore::unban_id(std::uint32_t id) {
    if (!std::erase_if(entries_, [id](const auto& entry) { return entry.second.id == id; }))
        return false;
    save();
    return true;
}

AdminPageMsg BanStore::list(std::int64_t now, std::uint32_t index) const {
    AdminPageMsg page{RemoteAction::Bans, index, false, {}};
    if (index > kLastAdminPage)
        return page;
    auto skip = static_cast<std::size_t>(index) * kAdminPageSize;
    for (const auto& [key, ban] : entries_) {
        if (ban.expiry && ban.expiry <= now)
            continue;
        if (skip != 0) {
            --skip;
            continue;
        }
        if (page.items.size() == kAdminPageSize) {
            page.more = index < kLastAdminPage;
            break;
        }
        // IDs identify this specific entry for the lifetime of the process.
        // Expose neither network addresses nor full profile identifiers.
        const auto subject = valid_hash(key) ? "Profile " + key.substr(0, 8)
                                             : std::format("Address ban #{}", ban.id);
        const auto remaining = ban.expiry ? std::format("{} seconds left", ban.expiry - now)
                                          : std::string("permanent");
        page.items.push_back(
            {ban.id, subject,
             std::format("{} / {} / {} associated profiles", report_reason_name(ban.reason),
                         remaining, ban.profiles.size())});
    }
    return page;
}

bool BanStore::banned(std::string_view address, std::int64_t now, std::string_view profile) const {
    return ban_reason(address, now, profile).has_value();
}

std::optional<ReportReason> BanStore::ban_reason(std::string_view address, std::int64_t now,
                                                 std::string_view profile) const {
    const auto key = eng::normalize_address(address);
    const std::string hash(profile);
    for (const auto& [ip, ban] : entries_) {
        if ((ip == key || (!hash.empty() && (ip == hash || ban.profiles.contains(hash)))) &&
            (ban.expiry == 0 || now < ban.expiry))
            return ban.reason;
    }
    return std::nullopt;
}

WordFilter::WordFilter(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        eng::log::warn("Cannot open word list '{}'", path.string());
        return;
    }
    read_words(file, &path);
}

bool WordFilter::read_words(std::istream& file, const std::filesystem::path* source) {
    bool valid = file.good();
    std::string line;
    while (std::getline(file, line)) {
        if (line.ends_with('\r'))
            line.pop_back();
        const auto word = fold(trim(line));
        if (word.empty() || word.starts_with('#'))
            continue;
        if (word.find_first_not_of(kWordChars) != std::string::npos) {
            valid = false;
            if (source)
                eng::log::warn("Expected a single word per line in '{}'", source->string());
            continue;
        }
        words_.insert(word);
    }
    return valid && !file.bad();
}

bool WordFilter::matches(std::string_view text) const {
    return mask(text) != text;
}

std::string WordFilter::mask(std::string_view text) const {
    std::string result{text};
    const auto lower = fold(text);
    auto start = lower.find_first_of(kWordChars);
    while (start != std::string::npos) {
        const auto end = std::min(lower.find_first_not_of(kWordChars, start), lower.size());
        if (words_.contains(lower.substr(start, end - start)))
            result.replace(start, end - start, end - start, '*');
        start = lower.find_first_of(kWordChars, end);
    }
    return result;
}

}  // namespace game
