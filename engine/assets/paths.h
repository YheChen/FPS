#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eng {

// Canonicalizes an asset-relative path: backslashes to slashes, leading
// "./" and "/" stripped, "." segments removed. Does NOT touch case and does
// not resolve "..", which is rejected by asset loading (no escaping the
// asset root). Pure function.
std::string normalize_asset_path(std::string_view path);

// True if the normalized path tries to escape the asset root ("..").
bool asset_path_escapes_root(std::string_view normalized);

// Pure search order for a packaged executable and a development tree.
// An empty argument omits that part of the search.
std::vector<std::filesystem::path> asset_root_candidates(const std::filesystem::path& executable,
                                                         std::filesystem::path working_dir);

// Prefer assets beside the executable, then in a macOS app's Resources,
// then search the working directory and up to five ancestors.
std::optional<std::filesystem::path> find_assets_root();

// An explicit starting directory searches only that directory and its
// ancestors, without consulting the running executable.
std::optional<std::filesystem::path> find_assets_root(const std::filesystem::path& start);

// Reads an entire file as text. Returns nullopt on failure.
//
// `required` only controls the logging: an asset that should be there and is
// not is an error worth seeing, but a settings file that does not exist yet
// is just a first run, and logging that as an error trains people to ignore
// errors (and fails the browser smoke check, which reads them).
std::optional<std::string> read_text_file(const std::filesystem::path& path, bool required = true);

}  // namespace eng
