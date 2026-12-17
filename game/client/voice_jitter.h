#pragma once

#include <cstdint>
#include <map>
#include <optional>

#include "game/shared/protocol.h"

namespace game {

// Per-talker playout clock, in seconds. Sequence arithmetic is modulo 65536.
// An empty payload from pop() requests exactly one Opus loss-concealment
// frame. No result means silence or a frame that isn't due yet.
class VoiceJitter {
public:
    bool push(VoiceFrameMsg frame, double now);
    std::optional<VoiceFrameMsg> pop(double now);

private:
    std::map<std::uint16_t, VoiceFrameMsg> frames_;
    std::uint16_t next_ = 0;
    double due_ = 0;
    double last_arrival_ = -1;
    bool started_ = false;
};
}  // namespace game
