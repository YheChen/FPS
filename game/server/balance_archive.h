#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace game {

// One writer for all rooms. Retire whole matches after 30 days or when the
// newest logs fill the byte budget, including files from previous runs.
class BalanceArchive {
public:
    explicit BalanceArchive(std::filesystem::path directory,
                            std::uintmax_t max_bytes = 128 * 1024 * 1024);

    bool save(std::string_view jsonl);
    void prune();  // Also called while the server is idle.

private:
    std::filesystem::path directory_;
    std::uintmax_t max_bytes_;
};

}  // namespace game
