#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/core/log.h"
#include "engine/net/loopback.h"
#include "game/server/balance_archive.h"
#include "game/server/server_game.h"
#include "game/shared/bot.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace {
using game::BotSkill;
using game::MatchMode;

struct Match {
    const char* map;
    MatchMode mode;
    BotSkill skill;
};

// Bot decisions are deterministic. Use distinct matches even if several objectives
// are won early. The last six entries each run the full five-minute clock.
constexpr std::array kMatches{
    Match{"maps/arena01.glb", MatchMode::Domination, BotSkill::Normal},
    Match{"maps/arena02.glb", MatchMode::Hardpoint, BotSkill::Hard},
    Match{"maps/arena03.glb", MatchMode::Ctf, BotSkill::Hard},
    Match{"maps/arena04.glb", MatchMode::KillConfirmed, BotSkill::Normal},
    Match{"maps/arena01.glb", MatchMode::Ffa, BotSkill::Hard},
    Match{"maps/arena02.glb", MatchMode::Tdm, BotSkill::Normal},
    Match{"maps/arena03.glb", MatchMode::Ffa, BotSkill::Normal},
    Match{"maps/arena04.glb", MatchMode::Tdm, BotSkill::Hard},
    Match{"maps/arena01.glb", MatchMode::Tdm, BotSkill::Easy},
    Match{"maps/arena02.glb", MatchMode::Ffa, BotSkill::Easy},
};
constexpr auto kTargetTicks = static_cast<std::uint32_t>(30 * 60 * game::kTickRate);

game::Arsenal load_arsenal(const std::filesystem::path& root) {
    game::Arsenal arsenal;
    for (const auto* name : game::kWeaponNames) {
        const auto path = root / "weapons" / (std::string(name) + ".cfg");
        const auto text = eng::read_text_file(path);
        const auto weapon = text ? game::parse_weapon_config(*text) : std::nullopt;
        if (!weapon || weapon->name != name)
            throw std::runtime_error("Missing or invalid weapon config " + path.string());
        arsenal.weapons.push_back(*weapon);
    }
    if (!arsenal.at(game::kKnifeSlot).melee || !arsenal.at(game::kRocketSlot).rocket)
        throw std::runtime_error("Invalid knife or rocket launcher config");
    return arsenal;
}

game::MapGeometry load_map(eng::AssetCache& assets, const Match& match) {
    game::MapGeometry map;
    map.name = match.map;
    map.mode = match.mode;
    const auto* model = assets.model(map.name);
    if (!model)
        throw std::runtime_error("Cannot load " + map.name);
    std::string error;
    auto markers = game::parse_map_markers(model->nodes, error);
    if (!markers)
        throw std::runtime_error(map.name + ": " + error);
    map.markers = std::move(*markers);
    for (const auto& node : model->nodes) {
        if (node.mesh < 0)
            continue;
        const auto& mesh = model->meshes.at(static_cast<std::size_t>(node.mesh));
        for (const auto& primitive : mesh.primitives)
            map.meshes.emplace_back(primitive.mesh, node.transform);
    }
    return map;
}
}  // namespace

int main(int argc, char** argv) try {
    if (argc != 2 || std::string_view(argv[1]).empty()) {
        std::cerr << "Usage: fps_balance_sim DIR\n";
        return 1;
    }
    eng::log::set_level(eng::log::Level::Warn);
    const auto root = eng::find_assets_root();
    if (!root)
        throw std::runtime_error("Could not locate the assets/ directory");
    eng::AssetCache assets{*root, /*decode_images=*/false};
    const auto arsenal = load_arsenal(*root);
    game::BalanceArchive archive{std::filesystem::path{argv[1]}};
    const auto net = eng::make_loopback().server;  // Discard the client. Bots have no peers.
    std::uint32_t total = 0;
    for (const auto& match : kMatches) {
        bool saved = false;
        const auto server = std::make_unique<game::ServerGame>(load_map(assets, match), arsenal,
                                                               /*warmup=*/false);
        server->set_bot_config(game::bot_config_for(match.skill));
        if (!server->set_bot_count(6, *net))
            throw std::runtime_error("Could not add bots");
        server->set_balance_sink([&](std::string_view log) { saved = archive.save(log); });
        while (server->phase() != game::MatchPhase::Ended)
            server->tick(*net);
        if (!saved)
            throw std::runtime_error("Failed to archive match in " + std::string(argv[1]));
        total += server->current_tick();
        std::cout << match.map << ' ' << game::match_mode_name(match.mode) << ' '
                  << game::bot_skill_name(match.skill) << " ticks=" << server->current_tick()
                  << " total=" << total << std::endl;
        if (total >= kTargetTicks)
            return 0;
    }
    throw std::runtime_error("Completed matches fell short of 30 minutes");
} catch (const std::exception& error) {
    std::cerr << "fps_balance_sim: " << error.what() << '\n';
    return 1;
}
