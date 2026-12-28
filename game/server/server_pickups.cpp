#include "game/server/server_game.h"

#include <cstddef>

#include <glm/glm.hpp>

#include "game/shared/pickups.h"

namespace game {

void ServerGame::step_pickups(eng::IServerTransport& net) {
    // Resolve all touches after combat. A full player does not consume an
    // item, so another player touching it on this tick can still use it.
    for (std::size_t i = 0; i < markers_.pickups.size(); ++i) {
        auto& timer = pickup_ticks_[i];
        if (timer > 0 && --timer > 0)
            continue;
        const auto& item = markers_.pickups[i];
        for (auto& slot : players_) {
            if (!slot || !slot->alive || glm::distance(slot->state.position, item.position) > 1.1f)
                continue;
            if (collect_pickup(item.kind, slot->health, slot->loadout, slot->arsenal)) {
                timer = item.respawn_ticks;
                if (item.kind == PickupKind::Ammo)
                    send_weapon_status(*slot, net);
                break;
            }
        }
    }
}

}  // namespace game
