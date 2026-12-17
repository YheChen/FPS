#include "game/client/voice_jitter.h"

#include <utility>

namespace game {

bool VoiceJitter::push(VoiceFrameMsg frame, double now) {
    // Keep at most 12 packets (240 ms). A long gap, a new push-to-talk
    // burst, or a stalled render loop should never replay a backlog.
    const auto ahead = static_cast<std::uint16_t>(frame.sequence - next_);
    if (now - last_arrival_ > 0.24 || (ahead >= 12 && ahead < 0x8000)) {
        frames_.clear();
        next_ = frame.sequence;
        due_ = now + 0.06;
        started_ = false;
    } else if (ahead >= 0x8000) {
        // While prebuffering, the first received frame might be #2 or #3.
        // After playout starts a late frame must never rewind the decoder.
        if (started_ || static_cast<std::uint16_t>(next_ - frame.sequence) > 2)
            return false;
        for (const auto& entry : frames_)
            if (static_cast<std::uint16_t>(entry.first - frame.sequence) >= 12)
                return false;
        next_ = frame.sequence;
    }
    if (!frames_.try_emplace(frame.sequence, std::move(frame)).second)
        return false;
    last_arrival_ = now;
    return true;
}

std::optional<VoiceFrameMsg> VoiceJitter::pop(double now) {
    if (now - last_arrival_ > 0.24)
        frames_.clear();
    if (frames_.empty() || now < due_)
        return std::nullopt;

    started_ = true;
    due_ += 0.02;
    const auto sequence = next_++;
    if (auto node = frames_.extract(sequence))
        return std::move(node.mapped());
    // A later packet is already queued. Conceal this hole, but don't
    // synthesize a tail of packets after a talker releases the key.
    return VoiceFrameMsg{frames_.begin()->second.player_id, sequence, {}};
}

}  // namespace game
