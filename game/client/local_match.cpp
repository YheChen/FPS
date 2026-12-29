#include "game/client/local_match.h"

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "engine/assets/gltf_loader.h"
#include "engine/core/log.h"
#include "engine/core/time.h"
#include "engine/net/loopback.h"
#include "engine/net/transport.h"
#include "game/client/surf_practice.h"
#include "game/server/server_game.h"
#include "game/shared/box_map.h"
#include "game/shared/house_rules.h"
#include "game/shared/map_geometry.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"
#include "game/shared/zombies.h"

namespace game {

struct LocalMatch::State {
    State(const MapGeometry& map, const Arsenal& arsenal,
          std::unique_ptr<eng::IServerTransport> host, HouseRules rules)
        // Public warmup waits for humans on both teams. Only one can join here.
        : server(map, arsenal, false, rules), net(std::move(host)) {}

    ServerGame server;
    std::unique_ptr<eng::IServerTransport> net;
    std::vector<eng::NetEvent> events;
    eng::FixedTimestep step{1.0 / kTickRate};
    std::size_t bot_count = 0;
};

LocalMatch::LocalMatch() = default;
LocalMatch::~LocalMatch() = default;

std::unique_ptr<eng::IClientTransport> LocalMatch::start(
    const std::string& path, const eng::GltfModel& arena, const MapMarkers& markers,
    const Arsenal& arsenal, MatchMode mode, int bots, BotSkill skill, std::string& error,
    std::shared_ptr<const BoxMap> custom, HouseRules rules) {
    stop();
    error.clear();
    if (!valid_rules(rules, mode)) {
        error = "Check the house rules for this mode.";
        return nullptr;
    }
    // Zombies bots are allies. The horde has its own pool.
    const bool coop = coop_mode(mode);
    if (mode == MatchMode::Zombies && (bots < 0 || bots > kMaxZombieBots)) {
        error = "Choose solo or up to three bot teammates for Zombies.";
        return nullptr;
    }
    if (!coop && (bots < 1 || bots >= kMaxPlayers)) {
        error = "Choose between 1 and " + std::to_string(kMaxPlayers - 1) + " bots";
        return nullptr;
    }
    if (is_surf_map(path)) {
        error = "Open this course from Surf in the lobby.";
        return nullptr;
    }
    if (path == "maps/showcase.glb") {
        error = "The rooftop showcase is for practice only";
        return nullptr;
    }
    if (const auto issue = marker_error(markers, mode)) {
        error = path + ": " + *issue;
        return nullptr;
    }
    if ((round_mode(mode) || mode == MatchMode::GunGame || coop || party_mode(mode)) &&
        (arsenal.size() != kMaxWeapons || !arsenal.at(kKnifeSlot).melee)) {
        error = "This mode requires the full arsenal, including the knife";
        return nullptr;
    }

    // Build collision and navigation from the same world-space primitives
    // the client just loaded. ServerGame owns the result after construction.
    MapGeometry map;
    map.name = path;
    map.custom = std::move(custom);
    map.mode = mode;
    map.markers = markers;
    map.meshes = map.custom ? box_meshes(*map.custom) : map_meshes(arena);

    auto pair = eng::make_loopback();
    auto state = std::make_unique<State>(map, arsenal, std::move(pair.server), rules);
    if (mode == MatchMode::Survival) {
        // Wave enemies join after the local player, under server control.
        eng::log::info("Local {} on '{}'", match_mode_name(mode), path);
    } else {
        if (mode == MatchMode::Zombies)
            state->server.allow_zombie_teammates();
        state->server.set_bot_config(bot_config_for(skill));
        for (int i = 1; i <= bots; ++i) {
            if (!state->server.add_bot("bot" + std::to_string(i))) {
                error = "Could not add bots to the local match";
                return nullptr;
            }
        }
        state->bot_count = state->server.player_count();
        eng::log::info("Local match on '{}': {} bots, skill {}", path, bots, bot_skill_name(skill));
    }
    state_ = std::move(state);
    return std::move(pair.client);
}

void LocalMatch::rematch() {
    if (state_)
        state_->server.request_local_rematch();
}

void LocalMatch::stop() {
    state_.reset();
}

void LocalMatch::advance(double frame_seconds) {
    if (!state_)
        return;
    auto& state = *state_;
    state.events.clear();
    state.net->poll(state.events);
    for (const auto& event : state.events)
        state.server.handle_event(event, *state.net);

    // Even a delayed hello must reach the match before its first tick.
    if (state.server.player_count() <= state.bot_count)
        return;
    state.step.advance(frame_seconds);
    while (state.step.consume_tick())
        state.server.tick(*state.net);
}

}  // namespace game
