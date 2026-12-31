#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace game {

// Path selection is independent of SDL. A redirected run is isolated from
// both the normal profile and any old files in the working directory.
class UserData {
public:
    UserData(const std::filesystem::path& preferences, const std::filesystem::path& working,
             const std::filesystem::path& redirect = {});

    std::filesystem::path settings_path() const;
    std::filesystem::path map_path(int slot) const;
    std::optional<std::string> read_settings();
    bool write_settings(std::string_view text);
    std::optional<std::string> read_map(int slot) const;
    bool write_map(int slot, std::string_view json) const;
    std::optional<std::string> read_surf(std::uint64_t id, std::size_t limit) const;
    bool write_surf(std::uint64_t id, std::string_view bytes) const;

private:
    std::filesystem::path directory_;
    std::filesystem::path legacy_;
    // An unreadable profile must survive the client's automatic saves.
    enum class Access { ReadOnly, Create, Replace };
    Access settings_access_ = Access::ReadOnly;
    std::string last_settings_;
};

}  // namespace game
