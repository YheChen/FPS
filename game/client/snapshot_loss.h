#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "game/shared/protocol.h"

namespace game {

// Percentage of recent scheduled snapshots that did not reach simulation.
// Transport byte counts cannot distinguish missing packets from quiet play.
// A late or undecodable delta is also a lost update for interpolation.
class SnapshotLoss {
public:
    void observe(std::uint32_t tick) {
        if (previous_ && tick > *previous_) {
            const auto gap = tick - *previous_;
            if (gap % kSnapshotDivisor == 0) {
                const auto slots = std::min<std::size_t>(gap / kSnapshotDivisor, samples_.size());
                for (std::size_t i = 1; i < slots; ++i)
                    record(true);
                record(false);
            }
        }
        if (!previous_ || tick > *previous_)
            previous_ = tick;
    }

    std::optional<unsigned> percent() const {
        if (!count_)
            return std::nullopt;
        return static_cast<unsigned>((100 * missing_ + count_ / 2) / count_);
    }

private:
    void record(bool missing) {
        if (samples_[cursor_])
            --missing_;
        samples_[cursor_] = missing;
        if (missing)
            ++missing_;
        count_ = std::min(count_ + 1, samples_.size());
        cursor_ = (cursor_ + 1) % samples_.size();
    }

    std::optional<std::uint32_t> previous_;
    std::array<bool, 100> samples_{};
    std::size_t count_ = 0;
    std::size_t cursor_ = 0;
    std::size_t missing_ = 0;
};
}  // namespace game
