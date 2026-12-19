#include "tests/fuzz/cases.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/assets/gltf_loader.h"
#include "engine/net/byte_buffer.h"
#include "engine/net/websocket_parser.h"
#include "game/client/settings.h"
#include "game/client/theater_controls.h"
#if defined(FPS_TEST_VOICE)
#include "game/client/voice_codec.h"
#endif
#include "game/server/moderation.h"
#include "game/server/server_records.h"
#include "game/server/stats_store.h"
#include "game/shared/box_map.h"
#include "game/shared/map_share.h"
#include "game/shared/profile.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"
#include "game/shared/weapon.h"

namespace fps_test {
bool exercise(std::string_view family, std::span<const std::uint8_t> input) {
    const std::string_view text =
        input.empty() ? std::string_view{}
                      : std::string_view{reinterpret_cast<const char*>(input.data()), input.size()};
    if (family == "messages") {
        game::decode_message(input);
        eng::ByteReader r(input);
        if (game::read_message_type(r) == game::MessageType::MapChunk) {
            game::MapTransfer transfer;
            transfer.receive(r);
            transfer.take({});
        }
    } else if (family == "websocket") {
        eng::exercise_websocket_parser(input);
    } else if (family == "voice") {
        eng::ByteReader r(input);
        if (game::read_message_type(r) == game::MessageType::VoiceFrame) {
            const auto frame = game::read_voice_frame(r);
#if defined(FPS_TEST_VOICE)
            if (frame && game::valid_voice_packet(frame->opus)) {
                game::VoicePcm out{};
                game::VoiceDecoder{}.decode(frame->opus, out);
            }
#else
            (void)frame;
#endif
        }
    } else if (family == "maps") {
        const auto check = [](std::string_view json) {
            std::string error;
            if (auto map = game::read_box_map(json, error))
                game::validate_box_map(*map);
        };
        check(text);
        if (auto unpacked = game::decode_map_code(text))
            check(*unpacked);
    } else if (family == "replay") {
        game::decode_replay(input);
    } else if (family == "settings") {
        game::parse_settings(text);
        game::parse_weapon_config(text);
        game::parse_name_card_colors(text);
    } else if (family == "stats") {
        game::StatsStore::deserialize(std::vector<std::uint8_t>(input.begin(), input.end()));
    } else if (family == "listing") {
        game::parse_recent_matches(text);
    } else if (family == "gltf") {
        eng::load_gltf(input);
    } else if (family == "records") {
        game::parse_admin(text);
        game::check_server_records(text);
    } else
        return false;
    return true;
}
}  // namespace fps_test
