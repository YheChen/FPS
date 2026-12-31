#include "game/client/user_data.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#include <cstdlib>
#endif

#include "game/shared/box_map.h"

namespace game {
namespace {
namespace fs = std::filesystem;

constexpr std::size_t kSettingsLimit = 64 * 1024;

fs::path settings_file(const fs::path& directory) {
    return directory.empty() ? fs::path{} : directory / "fps_settings.cfg";
}

fs::path map_file(const fs::path& directory, int slot) {
    if (directory.empty() || slot < 1 || slot > 8)
        return {};
    return directory / std::format("fps_map_{}.json", slot);
}

fs::path surf_file(const fs::path& directory, std::uint64_t id) {
    if (directory.empty())
        return {};
    return directory / std::format("fps_surf_{:016x}.ghost", id);
}

fs::file_type kind(const fs::path& path) {
    std::error_code ec;
    return path.empty() ? fs::file_type::not_found : fs::symlink_status(path, ec).type();
}

std::optional<std::string> read_bounded(const fs::path& path, std::size_t limit) {
    if (kind(path) != fs::file_type::regular)
        return {};
    std::ifstream in(path, std::ios::binary);
    std::string bytes(limit + 1, '\0');
    in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!in.eof() || in.bad())
        return {};
    bytes.resize(static_cast<std::size_t>(in.gcount()));
    return bytes;
}

// First write a private sibling. Only publish after a successful close.
// Import uses an exclusive link so two launches cannot replace each other's
// profile. A normal save replaces the previous complete file atomically.
bool publish(const fs::path& path, std::string_view bytes, bool replace) {
    if (path.empty())
        return false;
    const auto type = kind(path);
    if (type != fs::file_type::not_found && (!replace || type != fs::file_type::regular))
        return false;
    std::error_code ec;
    const auto directory = path.parent_path();
    const bool created = fs::create_directories(directory, ec);
    if (ec)
        return false;
#if defined(_WIN32)
    // Inherit the user's application data ACL. Never truncate a preexisting
    // temporary file or follow a link planted at its name.
    (void)created;
    auto temp = path;
    temp += std::format(".{}.tmp", _getpid());
    std::ofstream out(temp, std::ios::binary | std::ios::noreplace);
    if (!out)
        return false;
    out << bytes;
    out.close();
    const bool written = out.good();
#else
    if (created) {
        fs::permissions(directory, fs::perms::owner_all, fs::perm_options::replace, ec);
        if (ec)
            return false;
    }
    // mkstemp creates the file as 0600 before any profile bytes are written.
    auto temp = path.native() + ".XXXXXX";
    const int fd = ::mkstemp(temp.data());
    if (fd < 0)
        return false;
    const bool complete =
        ::write(fd, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size());
    const bool written = ::close(fd) == 0 && complete;
#endif
    if (written) {
        if (replace)
            fs::rename(temp, path, ec);
        else
            fs::create_hard_link(temp, path, ec);
    }
    const bool saved = written && !ec;
    if (!saved || !replace)
        fs::remove(temp, ec);
    return saved;
}

}  // namespace

UserData::UserData(const fs::path& preferences, const fs::path& working, const fs::path& redirect)
    : directory_(redirect.empty() ? preferences : redirect),
      legacy_(redirect.empty() ? working : fs::path{}) {}

fs::path UserData::settings_path() const {
    return settings_file(directory_);
}

fs::path UserData::map_path(int slot) const {
    return map_file(directory_, slot);
}

std::optional<std::string> UserData::read_settings() {
    const auto path = settings_path();
    const auto old = settings_file(legacy_);
    settings_access_ = Access::ReadOnly;
    last_settings_.clear();
    if (kind(path) == fs::file_type::regular) {
        auto text = read_bounded(path, kSettingsLimit);
        if (text) {
            last_settings_ = *text;
            settings_access_ = Access::Replace;
        }
        return text;
    }
    if (kind(old) == fs::file_type::not_found) {
        if (!path.empty() && kind(path) == fs::file_type::not_found)
            settings_access_ = Access::Create;
        return {};
    }

    // Import across volumes by copying to the destination first. If it is
    // unavailable, keep playing with the old settings in read-only mode.
    const auto text = read_bounded(old, kSettingsLimit);
    if (!text || !publish(path, *text, false))
        return text;
    if (read_bounded(path, kSettingsLimit) != text || read_bounded(old, kSettingsLimit) != text)
        return text;
    last_settings_ = *text;
    settings_access_ = Access::Replace;
    std::error_code ec;
    fs::remove(old, ec);
    return text;
}

bool UserData::write_settings(std::string_view text) {
    if (settings_access_ == Access::ReadOnly || text.empty() || text.size() > kSettingsLimit)
        return false;
    // Multiple installs use the same profile. An older session exiting after
    // a profile restore must not write its previous settings back over it.
    const bool replace = settings_access_ == Access::Replace;
    const auto path = settings_path();
    if (replace && read_bounded(path, kSettingsLimit) != last_settings_)
        return false;
    if (!publish(path, text, replace))
        return false;
    last_settings_ = text;
    settings_access_ = Access::Replace;
    return true;
}

std::optional<std::string> UserData::read_map(int slot) const {
    const auto path = map_path(slot);
    if (kind(path) != fs::file_type::not_found)
        return read_bounded(path, kBoxMapBytes);
    // Copy old editor slots on demand. Keep the original draft intact.
    const auto draft = read_bounded(map_file(legacy_, slot), kBoxMapBytes);
    if (draft)
        publish(path, *draft, false);
    return draft;
}

bool UserData::write_map(int slot, std::string_view json) const {
    return !json.empty() && json.size() <= kBoxMapBytes && publish(map_path(slot), json, true);
}

std::optional<std::string> UserData::read_surf(std::uint64_t id, std::size_t limit) const {
    return read_bounded(surf_file(directory_, id), limit);
}

bool UserData::write_surf(std::uint64_t id, std::string_view bytes) const {
    return !bytes.empty() && publish(surf_file(directory_, id), bytes, true);
}

}  // namespace game
