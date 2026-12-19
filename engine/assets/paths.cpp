#include "engine/assets/paths.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "engine/core/log.h"

namespace eng {

std::string normalize_asset_path(std::string_view path) {
    std::string slashes(path);
    for (char& c : slashes) {
        if (c == '\\') {
            c = '/';
        }
    }

    std::vector<std::string_view> segments;
    std::string_view rest = slashes;
    while (!rest.empty()) {
        const std::size_t sep = rest.find('/');
        const std::string_view segment = rest.substr(0, sep);
        rest = (sep == std::string_view::npos) ? std::string_view{} : rest.substr(sep + 1);
        if (segment.empty() || segment == ".") {
            continue;
        }
        segments.push_back(segment);
    }

    std::string out;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) {
            out += '/';
        }
        out += segments[i];
    }
    return out;
}

bool asset_path_escapes_root(std::string_view normalized) {
    std::string_view rest = normalized;
    while (!rest.empty()) {
        const std::size_t sep = rest.find('/');
        const std::string_view segment = rest.substr(0, sep);
        rest = (sep == std::string_view::npos) ? std::string_view{} : rest.substr(sep + 1);
        if (segment == "..") {
            return true;
        }
    }
    return false;
}

std::vector<std::filesystem::path> asset_root_candidates(const std::filesystem::path& executable,
                                                         std::filesystem::path working_dir) {
    std::vector<std::filesystem::path> roots;
    if (executable.has_parent_path()) {
        const auto bin = executable.parent_path();
        roots.push_back(bin / "assets");
        const auto contents = bin.parent_path();
        if (bin.filename() == "MacOS" && contents.filename() == "Contents" &&
            contents.parent_path().extension() == ".app") {
            roots.push_back(contents / "Resources" / "assets");
        }
    }
    for (int depth = 0; depth < 6 && !working_dir.empty(); ++depth) {
        const auto candidate = working_dir / "assets";
        if (std::ranges::find(roots, candidate) == roots.end())
            roots.push_back(candidate);
        const auto parent = working_dir.parent_path();
        if (parent == working_dir)
            break;
        working_dir = parent;
    }
    return roots;
}

namespace {

std::filesystem::path executable_path() {
#if defined(__EMSCRIPTEN__)
    return {};  // The browser mounts its preload bundle under /assets.
#elif defined(_WIN32)
    // Use the wide API so install directories keep their original characters.
    // The extended-length Win32 path limit includes the terminator.
    constexpr DWORD capacity = 32768;
    std::wstring path(capacity, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), capacity);
    if (!length || length == capacity)
        return {};
    path.resize(length);
    return path;
#elif defined(__APPLE__)
    std::uint32_t size = 1024;
    std::vector<char> path(size);
    if (_NSGetExecutablePath(path.data(), &size) != 0) {
        path.resize(size);
        if (_NSGetExecutablePath(path.data(), &size) != 0)
            return {};
    }
    // dyld can return a path through a symlink. Resources live in the bundle
    // containing the actual executable.
    std::error_code ec;
    const auto actual = std::filesystem::canonical(path.data(), ec);
    return ec ? std::filesystem::path{path.data()} : actual;
#elif defined(__linux__)
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec);
#else
    return {};
#endif
}

std::optional<std::filesystem::path> first_directory(
    const std::vector<std::filesystem::path>& roots) {
    std::error_code ec;
    for (const auto& path : roots)
        if (std::filesystem::is_directory(path, ec))
            return path;
    return std::nullopt;
}

}  // namespace

std::optional<std::filesystem::path> find_assets_root() {
    std::error_code ec;
    // Even an inaccessible working directory must not hide a packaged game.
    const auto cwd = std::filesystem::current_path(ec);
    return first_directory(asset_root_candidates(executable_path(), cwd));
}

std::optional<std::filesystem::path> find_assets_root(const std::filesystem::path& start) {
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(start, ec);
    if (ec)
        return std::nullopt;
    return first_directory(asset_root_candidates({}, absolute));
}

std::optional<std::string> read_text_file(const std::filesystem::path& path, bool required) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (required) {
            log::error("Failed to open '{}'", path.string());
        } else {
            log::debug("No '{}' (optional)", path.string());
        }
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return std::move(buffer).str();
}

}  // namespace eng
