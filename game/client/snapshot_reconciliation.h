#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>

namespace game {

struct Arsenal;
enum class BuyItem : std::uint8_t;
struct InputCommand;
struct Loadout;
class NetClient;
struct PlayerClass;
struct PlayerState;
class Prediction;
class PreviousWeapon;
class ShotLedger;
struct TraversalEvent;
class WeaponInputHistory;

// A status can precede a spawn snapshot. Apply it before the first input
// tick of a new life so that shot prediction uses the right magazine.
struct WeaponSnapshots {
    const Arsenal& arsenal;
    Loadout& loadout;
    ShotLedger& shot_ledger;
    WeaponInputHistory& weapon_history;
    bool& shot_prediction_enabled;
    PreviousWeapon& previous_weapon;
    std::uint8_t& desired_slot;
    std::function<void(const PlayerClass&)> equip_class;
    std::function<void()> reset_controls;

    void apply(NetClient& net, std::uint32_t client_tick,
               std::optional<std::uint8_t> starting_weapon) const;
};

struct PredictionErrors {
    std::array<float, 240> history{};
    std::size_t cursor = 0;
    float last = 0.0f;

    void record(float meters);
};

// Process movement acknowledgements after the local input ticks and their
// combat events. The map owns Prediction and may replace it between frames.
struct PlayerSnapshots {
    PlayerState& player;
    PlayerState& previous_player;
    double& remote_render_tick;
    PredictionErrors& errors;
    std::function<void(const TraversalEvent&, const PlayerState&)> crossed;
    std::function<void(std::uint32_t, std::uint32_t, bool)> sync_scenery;

    struct Trace {
        std::uint32_t client_tick;
        bool doors;
        bool rocket;
        bool cover;
    };

    bool reset_on_pause(NetClient& net, Prediction& prediction, const WeaponSnapshots& weapons,
                        std::deque<InputCommand>& recent_commands, BuyItem& pending_buy) const;
    void apply(NetClient& net, Prediction& prediction, double dt, Trace trace) const;
};

}  // namespace game
