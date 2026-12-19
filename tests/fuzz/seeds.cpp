#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include "engine/net/byte_buffer.h"
#include "game/client/settings.h"
#include "game/client/voice_codec.h"
#include "game/server/stats_store.h"
#include "game/shared/box_map.h"
#include "game/shared/map_share.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"
#include "game/shared/weapon.h"
#include "tests/fuzz/cases.h"
#include "tests/fuzz/message_seeds.h"

namespace {
namespace fs = std::filesystem;
void save(const fs::path& file, std::span<const std::uint8_t> bytes) {
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out || bytes.empty())
        throw std::runtime_error("Failed to seed " + file.string());
}
void save(const fs::path& file, std::string_view text) {
    save(file, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2)
        return 2;
    const fs::path root(argv[1]);
    for (auto name : fps_test::kFamilies)
        fs::create_directories(root / name);
    fs::copy(fs::path(FPS_CORPUS_ROOT) / "seeds", root,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    for (const auto& packet : game::message_seeds()) {
        if (!game::decode_message(packet))
            throw std::runtime_error("Seed packet is invalid");
        save(root / "messages" / std::to_string(packet.front()), packet);
    }
    game::VoiceEncoder encoder;
    eng::ByteWriter w;
    game::write(w, game::VoiceFrameMsg{game::kNoPlayer, 0, encoder.encode({})});
    save(root / "voice/silence", w.data());
    game::Replay replay;
    replay.map_path = "maps/arena01.glb";
    replay.arsenal.weapons.resize(game::kMaxWeapons);
    save(root / "replay/match", game::encode_replay(replay));
    const auto json = game::write_box_map(game::starter_box_map());
    save(root / "maps/courtyard", json);
    save(root / "maps/share", game::encode_map_code(json).value());
    save(root / "settings/defaults", game::serialize_settings({}));
    game::StatsStore stats;
    stats.record_kill("Scout");
    save(root / "stats/player", stats.serialize());
    save(
        root / "listing/matches",
        R"([{"id":"1780000000000","map":"maps/arena01.glb","mode":"ctf","ticks":36000,"playable":true}])");
    std::cout << "Seeded " << fps_test::kFamilies.size() << " parser families\n";
}
