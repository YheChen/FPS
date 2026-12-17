#include "game/client/voice_codec.h"

#include <opus.h>

#include <algorithm>
#include <array>
#include <cstddef>

#include "game/shared/protocol.h"

namespace game {
namespace {

constexpr int kRate = 48000;
constexpr int kSamples = static_cast<int>(VoicePcm{}.size());
constexpr int kBitrate = 20000;

}  // namespace

bool valid_voice_packet(std::span<const std::uint8_t> packet) {
    if (packet.empty() || packet.size() > kMaxVoiceBytes)
        return false;
    const auto bytes = static_cast<opus_int32>(packet.size());
    if (opus_packet_get_nb_channels(packet.data()) != 1 ||
        opus_packet_get_nb_samples(packet.data(), bytes, kRate) != kSamples)
        return false;

    // The duration header alone can look valid on a truncated packet.
    // Reject invalid length tables and empty subframes before buffering.
    std::array<opus_int16, 48> sizes{};
    const int count =
        opus_packet_parse(packet.data(), bytes, nullptr, nullptr, sizes.data(), nullptr);
    return count > 0 && std::all_of(sizes.begin(), sizes.begin() + count,
                                    [](opus_int16 size) { return size > 0; });
}

VoiceEncoder::VoiceEncoder()
    : encoder_(opus_encoder_create(kRate, 1, OPUS_APPLICATION_VOIP, nullptr),
               opus_encoder_destroy) {
    if (encoder_ && (opus_encoder_ctl(encoder_.get(), OPUS_SET_BITRATE(kBitrate)) != OPUS_OK ||
                     opus_encoder_ctl(encoder_.get(), OPUS_SET_VBR(0)) != OPUS_OK))
        encoder_.reset();
}

std::vector<std::uint8_t> VoiceEncoder::encode(const VoicePcm& pcm) {
    if (!encoder_)
        return {};
    std::vector<std::uint8_t> packet(kMaxVoiceBytes);
    const auto bytes = opus_encode(encoder_.get(), pcm.data(), kSamples, packet.data(),
                                   static_cast<opus_int32>(packet.size()));
    if (bytes <= 0)
        return {};
    packet.resize(static_cast<std::size_t>(bytes));
    return packet;
}

VoiceDecoder::VoiceDecoder()
    : decoder_(opus_decoder_create(kRate, 1, nullptr), opus_decoder_destroy) {}

bool VoiceDecoder::decode(std::span<const std::uint8_t> packet, VoicePcm& out) {
    if (!decoder_ || (!packet.empty() && !valid_voice_packet(packet)))
        return false;
    const auto* data = packet.empty() ? nullptr : packet.data();
    return opus_decode(decoder_.get(), data, static_cast<opus_int32>(packet.size()), out.data(),
                       kSamples, 0) == kSamples;
}

}  // namespace game
