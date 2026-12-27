#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>

#include "game/shared/input_command.h"

namespace game {

inline constexpr int kStarvationJumpTicks = 6;

struct InputTiming {
    int missing = 0;
    int backlogged = 0;
};

// One command drives one server tick. Wait for the normal redundancy
// window on a gap and tolerate short bursts from jitter or 20/30 Hz renders.
// A longer backlog would otherwise persist even after both clocks run at
// exactly 60 Hz. Fold only repeats of an already applied button state.
// Preserve every edge (and its aim), purchases, switches and sequence gaps.
inline std::optional<InputCommand> pop_input(std::map<std::uint32_t, InputCommand>& pending,
                                             std::uint32_t acknowledged,
                                             const InputCommand& applied, InputTiming& timing) {
    if (pending.empty()) {
        timing = {};
        return std::nullopt;
    }
    if (pending.begin()->first != acknowledged + 1) {
        timing.backlogged = 0;
        if (++timing.missing < kStarvationJumpTicks)
            return std::nullopt;
    }
    timing.missing = 0;
    constexpr int grace = 3;
    timing.backlogged = pending.size() > 1 ? std::min(grace, timing.backlogged + 1) : 0;
    auto command = pending.begin()->second;
    pending.erase(pending.begin());
    const auto held = [&](const InputCommand& sample) {
        return sample.buttons == applied.buttons && sample.weapon_slot == applied.weapon_slot &&
               sample.purchase == BuyItem::None && applied.purchase == BuyItem::None;
    };
    if (timing.backlogged == grace && held(command)) {
        while (!pending.empty() && pending.begin()->first == command.sequence + 1 &&
               held(pending.begin()->second)) {
            command = pending.begin()->second;
            pending.erase(pending.begin());
        }
    }
    return command;
}
}  // namespace game
