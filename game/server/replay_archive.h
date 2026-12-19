#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace game {

struct Replay;

// One index for all public rooms. The client may browse the same directory
// locally without creating it or removing files.
class ReplayArchive {
public:
    enum class Access { ReadOnly, ReadWrite };
    explicit ReplayArchive(std::filesystem::path directory, Access access = Access::ReadOnly);

    // Return the filename only after the replay is durably in the index.
    bool save(const Replay& replay, std::string* filename = nullptr);
    // Local operator evidence lives outside the public index and retention limit.
    bool save_review(const Replay& replay, std::string_view evidence,
                     std::string_view map_json = {});
    std::string list_json() const;
    // Only an exact ID in this index can be opened. The server streams
    // the file, while the native theater needs its bytes all at once.
    std::optional<std::ifstream> open(std::string_view id) const;
    std::optional<std::string> download(std::string_view id) const;

private:
    struct Entry {
        std::string id;
        std::string map;
        std::string mode;
        std::uint32_t ticks = 0;
        std::uintmax_t bytes = 0;  // Zero means unsupported or damaged.
    };

    std::filesystem::path directory_;
    Access access_;
    std::vector<Entry> entries_;  // Newest first.
};

}  // namespace game
