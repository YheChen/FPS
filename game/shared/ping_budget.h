#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "game/shared/protocol.h"

namespace game {

// The windows are independent. A sighting expires before its request
// leaves the rate window, while a location marker outlives that window.
class PingBudget {
public:
    bool request(std::uint32_t tick) {
        if (!vacancy(live_, tick))
            return false;
        const auto slot = vacancy(requests_, tick);
        if (!slot)
            return false;
        requests_[*slot] = Stamp{tick, 5 * 60};
        return true;
    }

    void publish(std::uint32_t tick, PingKind kind) {
        if (const auto slot = vacancy(live_, tick))
            live_[*slot] = Stamp{tick, ping_duration_ticks(kind)};
    }

private:
    struct Stamp {
        std::uint32_t start;
        std::uint32_t duration;
    };
    using Window = std::array<std::optional<Stamp>, kMaxLivePings>;
    static std::optional<std::size_t> vacancy(const Window& window, std::uint32_t tick) {
        for (std::size_t i = 0; i < window.size(); ++i)
            if (!window[i] || tick - window[i]->start >= window[i]->duration)
                return i;
        return std::nullopt;
    }
    Window requests_{};
    Window live_{};
};

}  // namespace game
