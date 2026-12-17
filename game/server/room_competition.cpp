#include "game/server/room_router.h"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "engine/net/byte_buffer.h"
#include "game/shared/map_markers.h"
#include "game/shared/series.h"

namespace game {
namespace {

constexpr std::uint32_t kReadyCooldownTicks = 15;

// Late joins need the precise remaining ticks. Everyone else gets a reliable
// update on each whole second, including activation and expiry.
bool sync_pause(CompetitionStateMsg& state, const ServerGame& game) {
    const auto team = game.pause_team();
    const auto ticks = game.pause_ticks();
    const bool changed =
        team != state.pause_team || (ticks != state.pause_ticks && ticks % 60 == 0);
    state.pause_team = team;
    state.pause_ticks = ticks;
    return changed;
}

}  // namespace

CompetitionStateMsg RoomRouter::competition_for(const RoomSettingsMsg& settings) const {
    CompetitionStateMsg state;
    if (settings.best_of) {
        // The same arena can occur in several modes in the public rotation.
        // Here the owner fixes the mode for the whole series.
        for (const auto& entry : rotation_) {
            if (entry.name.size() > 64 || marker_error(entry.markers, settings.mode) ||
                std::find(state.maps.begin(), state.maps.end(), entry.name) != state.maps.end())
                continue;
            state.maps.push_back(entry.name);
            if (state.maps.size() == kMaxSeriesMaps)
                break;
        }
        state.stage = state.maps.size() > settings.best_of ? SeriesStage::Ban : SeriesStage::Pick;
    }
    return state;
}

void RoomRouter::Room::send_competition(std::uint32_t peer, eng::IServerTransport& net) const {
    // Send the empty state too when the owner switches all rules off.
    eng::ByteWriter writer;
    write(writer, competition);
    net.send(peer, writer.data(), eng::NetChannel::Reliable, true);
}

void RoomRouter::Room::publish_competition(eng::IServerTransport& net, bool include_settings) {
    for (const auto member : peers) {
        if (include_settings)
            send_info(member, net);
        send_competition(member, net);
    }
    stream.competition(competition);
}

void RoomRouter::Room::drop_competitor(std::uint32_t peer, eng::IServerTransport& net) {
    last_ready.erase(peer);
    const auto slot = game->human_slot(peer);
    if (!slot)
        return;
    if (settings.pauses && game->phase() == MatchPhase::Playing && game->pause_ticks() == 0) {
        // A technical pause is immediate even during a Search round, and
        // never extends an existing pause or uses another tactical charge.
        game->pause_match(game->team_for(*slot), true);
        sync_pause(competition, *game);
        publish_competition(net);
    } else if ((competition.ready & ready_bit(*slot)) != 0) {
        competition.ready ^= ready_bit(*slot);
        publish_competition(net);
    }
}

void RoomRouter::competition_action(Room& room, std::uint32_t peer,
                                    const CompetitionActionMsg& action,
                                    eng::IServerTransport& net) {
    const auto slot = room.game->human_slot(peer);
    if (!slot)
        return;
    const auto team = room.game->team_for(*slot);
    const auto phase = room.game->phase();
    auto& state = room.competition;
    switch (action.action) {
        case CompetitionAction::Ready: {
            if (!room.settings.ready_up || phase != MatchPhase::Warmup ||
                veto_in_progress(state.stage))
                return;
            const auto now = room.game->current_tick();
            if (const auto last = room.last_ready.find(peer);
                last != room.last_ready.end() && now - last->second < kReadyCooldownTicks)
                return;
            room.last_ready[peer] = now;
            state.ready ^= ready_bit(*slot);
            break;
        }
        case CompetitionAction::Map:
            if (phase == MatchPhase::Warmup)
                select_series_map(room, team, action.map, net);
            return;
        case CompetitionAction::Pause:
            if (!room.settings.pauses || phase != MatchPhase::Playing || !spend_pause(state, team))
                return;
            room.game->pause_match(team);
            sync_pause(state, *room.game);
            break;
        case CompetitionAction::Resume:
            // The creator cannot cancel a queued pause before it starts.
            if (peer != room.owner || phase != MatchPhase::Playing || state.pause_ticks == 0)
                return;
            room.game->resume_match();
            sync_pause(state, *room.game);
            break;
    }
    room.publish_competition(net);
}

void RoomRouter::select_series_map(Room& room, Team team, std::uint8_t map,
                                   eng::IServerTransport& net) {
    auto& state = room.competition;
    if (!choose_series_map(state, room.settings.best_of, team, map))
        return;
    if (state.stage == SeriesStage::Playing && state.maps[state.picks.front()] != room.settings.map)
        load_series_map(room, net);
    else
        room.publish_competition(net);
}

void RoomRouter::load_series_map(Room& room, eng::IServerTransport& net) {
    auto& state = room.competition;
    auto settings = room.settings;
    const auto index = next_series_index(state);
    settings.map = state.maps[state.picks[index]];
    if (!replace_game(room, settings, net, true))
        return;
    room.settings = std::move(settings);
    state.index = index;
    state.pauses.fill(kPausesPerMap);
    state.ready = 0;
    room.last_ready.clear();
    sync_pause(state, *room.game);
    room.publish_competition(net, true);
}

void RoomRouter::prepare_competition(Room& room, eng::IServerTransport& net) {
    if (!room.settings.best_of && !room.settings.ready_up)
        return;
    const auto& state = room.competition;
    if (room.game->phase() == MatchPhase::Ended && state.stage == SeriesStage::Playing &&
        room.game->intermission_ticks() <= 1)
        load_series_map(room, net);
    if (room.game->phase() != MatchPhase::Warmup)
        return;

    // Evaluate the current roster after the entire event batch. A late
    // join in the same poll as the last Ready must also opt in.
    std::uint16_t humans = 0;
    bool human_turn = false;
    for (const auto peer : room.peers) {
        if (const auto slot = room.game->human_slot(peer)) {
            humans |= ready_bit(*slot);
            if (room.game->team_for(*slot) == state.turn)
                human_turn = true;
        }
    }
    // Bots choose the first legal option for an unrepresented side. In a
    // human-only room, wait for that side to arrive.
    if (veto_in_progress(state.stage) && !human_turn && room.settings.bots && humans) {
        for (std::uint8_t map = 0; map < state.maps.size(); ++map) {
            if (series_map_available(state, map)) {
                select_series_map(room, state.turn, map, net);
                break;
            }
        }
    }
    room.game->hold_warmup(veto_in_progress(state.stage) ||
                           (room.settings.ready_up && !everyone_ready(humans, state.ready)));
}

void RoomRouter::Room::update_competition(MatchPhase before, eng::IServerTransport& net) {
    bool changed = settings.pauses && sync_pause(competition, *game);
    const auto after = game->phase();
    if (before != after) {
        if (after == MatchPhase::Playing) {
            series_started = competition.stage == SeriesStage::Playing;
            changed = changed || competition.ready != 0;
            competition.ready = 0;
        } else if (after == MatchPhase::Ended && competition.stage == SeriesStage::Playing) {
            score_series_map(competition, game->team_winner());
            changed = true;
        } else if (after == MatchPhase::Warmup) {
            // Single matches restart in the same ServerGame.
            competition = {};
            last_ready.clear();
            changed = settings.pauses || settings.ready_up;
        }
    }
    if (changed)
        publish_competition(net);
}

}  // namespace game
