#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "game/shared/protocol.h"

namespace game {

// Server histories contain only what a particular recipient could see.
// A client inserts only successfully decoded snapshots. Both sides keep
// the last 32 actual frames, even if some ticks were lost in transit.
class SnapshotHistory {
public:
    std::span<const Snapshot> frames() const { return frames_; }
    std::uint32_t latest() const { return latest_; }

    void remember(Snapshot snapshot) {
        if (snapshot.server_tick == 0 || snapshot.server_tick <= latest_)
            return;
        latest_ = snapshot.server_tick;
        if (frames_.size() < kSnapshotHistory) {
            if (frames_.empty())
                frames_.reserve(kSnapshotHistory);
            frames_.push_back(std::move(snapshot));
        } else {
            frames_[next_] = std::move(snapshot);
            next_ = (next_ + 1) % kSnapshotHistory;
        }
    }

    // Only fresh input can select a baseline. Zero explicitly asks for
    // resynchronisation. An invented tick cannot poison the high-water
    // mark and a delayed acknowledgement cannot wind it backwards.
    void acknowledge(std::uint32_t input, std::uint32_t tick) {
        if (input <= last_input_)
            return;
        last_input_ = input;
        if (tick == 0) {
            ack_ = 0;
        } else if (tick > ack_ && find(tick)) {
            ack_ = tick;
        }
    }

    const Snapshot* baseline() const { return find(ack_); }

private:
    const Snapshot* find(std::uint32_t tick) const {
        if (tick != 0) {
            for (const auto& frame : frames_)
                if (frame.server_tick == tick)
                    return &frame;
        }
        return nullptr;
    }

    std::vector<Snapshot> frames_;
    std::size_t next_ = 0;
    std::uint32_t latest_ = 0;
    std::uint32_t ack_ = 0;
    std::uint32_t last_input_ = 0;
};

}  // namespace game
