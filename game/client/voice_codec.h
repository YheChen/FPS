#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

struct OpusEncoder;
struct OpusDecoder;

namespace game {

// A single 20 ms interval at 48 kHz, signed mono PCM.
using VoicePcm = std::array<std::int16_t, 960>;

// Check packet framing without decoding out-of-order audio.
bool valid_voice_packet(std::span<const std::uint8_t> packet);

class VoiceEncoder {
public:
    VoiceEncoder();
    // An empty result means the frame could not be encoded.
    std::vector<std::uint8_t> encode(const VoicePcm& pcm);

private:
    std::unique_ptr<OpusEncoder, void (*)(OpusEncoder*)> encoder_;
};

// Each speaker needs a separate decoder with its own prediction history.
class VoiceDecoder {
public:
    VoiceDecoder();
    // Pass an empty span to conceal one missing frame at playout time.
    bool decode(std::span<const std::uint8_t> packet, VoicePcm& out);

private:
    std::unique_ptr<OpusDecoder, void (*)(OpusDecoder*)> decoder_;
};

}  // namespace game
