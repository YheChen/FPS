#include "game/client/voice_codec.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

#include "game/shared/protocol.h"

namespace {

game::VoicePcm tone() {
    game::VoicePcm pcm{};
    // Eight complete cycles of a 400 Hz tone per packet.
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        const double phase = 2.0 * std::numbers::pi * static_cast<double>(i) / 120.0;
        pcm[i] = static_cast<std::int16_t>(12000.0 * std::sin(phase));
    }
    return pcm;
}

bool audible(const game::VoicePcm& pcm) {
    return std::any_of(pcm.begin(), pcm.end(), [](std::int16_t sample) {
        return std::abs(static_cast<int>(sample)) > 500;
    });
}

TEST_CASE("voice encodes a 20 ms mono tone at 20 kbit/s and decodes it", "[voice][codec]") {
    game::VoiceEncoder encoder;
    game::VoiceDecoder decoder;
    const auto input = tone();
    for (int i = 0; i < 5; ++i) {
        const auto packet = encoder.encode(input);
        REQUIRE(packet.size() == 50);
        REQUIRE(game::valid_voice_packet(packet));
        game::VoicePcm output{};
        REQUIRE(decoder.decode(packet, output));
        CHECK(audible(output));
    }
    CHECK(encoder.encode({}).size() == 50);
}

TEST_CASE("voice conceals a lost interval and resumes at the next frame", "[voice][codec]") {
    game::VoiceEncoder encoder;
    game::VoiceDecoder decoder;
    const auto input = tone();
    game::VoicePcm output{};
    for (int i = 0; i < 5; ++i)
        REQUIRE(decoder.decode(encoder.encode(input), output));
    REQUIRE_FALSE(encoder.encode(input).empty());  // dropped in transit
    output.fill(0);
    REQUIRE(decoder.decode({}, output));
    CHECK(audible(output));
    output.fill(0);
    REQUIRE(decoder.decode(encoder.encode(input), output));
    CHECK(audible(output));
}

TEST_CASE("voice validates the Opus frame table, duration, channel count and size",
          "[voice][codec]") {
    game::VoiceDecoder decoder;
    game::VoicePcm output{};
    CHECK_FALSE(game::valid_voice_packet({}));
    const auto reject = [&](const std::vector<std::uint8_t>& packet) {
        CHECK_FALSE(game::valid_voice_packet(packet));
        CHECK_FALSE(decoder.decode(packet, output));
    };
    reject({0x08});        // 20 ms header without any frame data
    reject({0x02, 0x7f});  // two 10 ms frames declaring more bytes than are present
    reject({0x00, 0x7f});  // one 10 ms frame
    reject({0x10, 0x7f});  // one 40 ms frame
    reject({0x0c, 0x7f});  // stereo
    std::vector<std::uint8_t> oversized(game::kMaxVoiceBytes + 1, 0);
    oversized.front() = 0x08;
    reject(oversized);
}

}  // namespace
