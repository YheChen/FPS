#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "game/shared/protocol.h"

namespace game {

// One server tick. Angles are raw input in radians. The server supplies the
// enemy under the unspread crosshair, visibility age (1 on first sight), and
// one outcome per hitscan shot, even for a shotgun.
struct AimSample {
    std::uint32_t tick = 0;
    float yaw = 0.0f;
    float pitch = 0.0f;
    std::uint8_t target = kNoPlayer;
    std::uint32_t visible_ticks = 0;
    bool trigger = false;
    bool fired = false;
    bool hit = false;
    bool head = false;
    float distance = 0.0f;    // metres to hit or intended target, zero if unknown
    float recoil_yaw = 0.0f;  // signed kick added by the previous tick's shot
    float recoil_pitch = 0.0f;
};

struct AimReport {
    int score = 0;
    bool flagged = false;
    std::string evidence;
    std::uint32_t shots = 0;
    std::uint32_t hits = 0;
};

// One per player per match. Sampling never allocates or affects simulation.
class AimReview {
public:
    void sample(const AimSample& input);
    void reset_life();
    AimReport report(std::span<const AimReview> peers = {}) const;

private:
    struct Examples {
        struct Range {
            std::uint32_t first;
            std::uint32_t last;
        };
        std::array<Range, 3> recent{};
        std::uint32_t count = 0;
        void add(std::uint32_t first, std::uint32_t last);
    };
    struct Band {
        std::uint32_t shots = 0;
        Examples hits;
        std::uint32_t heads = 0;
    };
    struct Turn {
        std::uint32_t tick;
        float speed;
        float normal;
    };
    std::optional<AimSample> previous_;
    std::optional<Turn> turn_;
    std::array<std::optional<std::uint32_t>, kMaxPlayers> acquired_{};

    float normal_ = 0.0f;
    Turn last_snap_{};
    Examples snaps_;
    Examples instant_;
    Examples triggers_;
    Examples cancelled_;
    std::uint32_t acquisitions_ = 0;
    std::uint64_t reaction_ticks_ = 0;
    std::uint32_t pulls_ = 0;
    std::uint32_t kicks_ = 0;
    std::uint32_t shots_ = 0;
    std::uint32_t hits_ = 0;
    std::array<Band, 3> bands_{};
};

}  // namespace game
