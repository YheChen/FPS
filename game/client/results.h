#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "game/client/scoreboard.h"
#include "game/shared/challenges.h"
#include "game/shared/profile.h"
#include "game/shared/protocol.h"

namespace game {

// A presentation award based only on the frozen summary. Prefer the winning
// side and use the same relative weights as profile XP. AI opponents in a
// co-op run never compete with the squad for MVP.
inline std::uint8_t match_mvp(MatchMode mode, const MatchSummaryMsg& summary) {
    if (free_for_all(mode) && summary.winner != kNoPlayer)
        return summary.winner;
    const MatchRow* best = nullptr;
    std::uint32_t leading = 0;
    for (const auto& row : summary.rows) {
        if (coop_mode(mode)) {
            if (row.team != Team::A ||
                (summary.escaped_mask && !zombie_escaped(summary.escaped_mask, row.id)))
                continue;
        } else if (summary.winner != kNoPlayer &&
                   static_cast<std::uint8_t>(row.team) != summary.winner)
            continue;

        auto objectives = row.objectives;
        if (mode == MatchMode::GunGame)
            objectives = 0;
        if (mode == MatchMode::Hardpoint)
            objectives /= 10;
        const auto points = mode == MatchMode::Zombies
                                ? 10u * row.kills + 150u * objectives
                                : profile_xp(row.kills, row.assists, objectives, false, false);
        if (!points && !row.damage && summary.winner == kNoPlayer)
            continue;
        if (!best || points > leading ||
            (points == leading &&
             (row.damage > best->damage || (row.damage == best->damage && row.id < best->id)))) {
            best = &row;
            leading = points;
        }
    }
    return best ? best->id : kNoPlayer;
}

struct ResultsLayout {
    float x;
    float y;
    float scale;
    float height;
    float vote;
    float row_height;
    float row_top;
};

// Only the origin is in screen pixels. The vote hit boxes and the last 54
// design units of buttons share the panel's scale, even with all 16 slots.
inline ResultsLayout results_layout(float width, float height, float ui_scale, std::size_t rows,
                                    bool spectator, bool series) {
    const float row_height = score_row_height(rows, 272);
    const float top = spectator ? 212.0f : 328.0f;
    const float vote = top + row_height * static_cast<float>(rows) + 24;
    const float panel = vote + (spectator && !series ? 0.0f : 112.0f) + 54;
    const float scale = std::min({ui_scale, width / 992, height / (panel + 32)});
    return {(width - 960 * scale) * 0.5f,
            (height - panel * scale) * 0.5f,
            scale,
            panel,
            vote,
            row_height,
            top};
}

// Absolute totals arrive on the reliable channel, including mid-match
// challenge rewards. Save the first and last values rather than trying to
// reconstruct server payouts from kills. Reopening only advances the clock.
class ResultsProgress {
public:
    void observe_xp(std::uint32_t xp) {
        latest_.xp = xp;
        if (!finished_ && (!start_.xp || xp < *start_.xp))
            start_.xp = xp;
    }

    void observe_challenges(const ChallengeProgress& progress) {
        latest_.goals = progress;
        if (finished_)
            return;
        if (!start_.goals)
            start_.goals = progress;
        else
            rotate_challenges(*start_.goals, progress.day);
    }

    void phase(MatchPhase phase) {
        if (phase != MatchPhase::Ended && finished_) {
            start_ = latest_;
            finished_ = false;
            played_ = false;
            seconds_ = 0;
        }
        if (phase == MatchPhase::Playing)
            played_ = true;
    }

    void finish() {
        if (finished_)
            return;
        end_ = latest_;
        finished_ = true;
    }

    // A late join starts directly in Ended. Even an identical slot and
    // name in the old summary cannot prove that this client played.
    bool participated() const { return finished_ && played_; }

    const MatchRow* personal(const MatchSummaryMsg& summary, std::uint8_t id,
                             std::string_view name) const {
        if (participated()) {
            for (const auto& row : summary.rows)
                if (row.id == id && row.name == name)
                    return &row;
        }
        return nullptr;
    }

    void advance(float dt) {
        if (participated() && std::isfinite(dt) && dt > 0)
            seconds_ = std::min(seconds_ + dt, kDuration);
    }

    struct Xp {
        std::uint32_t total;
        std::uint32_t gained;
        std::uint8_t level;
        float fill;
    };

    std::optional<Xp> xp() const {
        if (!participated() || !end_.xp || !start_.xp)
            return std::nullopt;
        const auto total = static_cast<std::uint32_t>(interpolate(*start_.xp, *end_.xp));
        const auto level = profile_level(total);
        const float fraction = level == kMaxProfileLevel
                                   ? 1.0f
                                   : static_cast<float>(total % kXpPerLevel) / kXpPerLevel;
        return Xp{total, total - *start_.xp, level, fraction};
    }

    struct Goal {
        std::string_view title;
        std::uint16_t count;
        std::uint16_t target;
        float fill;
        bool changed;
    };

    std::optional<Goal> goal(std::size_t slot) const {
        if (!participated() || !end_.goals || !start_.goals || !end_.goals->day ||
            slot >= kChallengeCount)
            return std::nullopt;
        const auto& def = challenge_definition(end_.goals->day, slot);
        const auto final = end_.goals->challenges[slot];
        const auto initial = std::min(start_.goals->challenges[slot], final);
        const auto value = interpolate(initial, final);
        return Goal{def.title, static_cast<std::uint16_t>(value), def.goal,
                    static_cast<float>(value) / def.goal, final > initial};
    }

private:
    double interpolate(double from, double to) const {
        const double remaining = 1.0 - static_cast<double>(seconds_) / kDuration;
        return to - (to - from) * remaining * remaining;
    }

    struct Totals {
        std::optional<std::uint32_t> xp;
        std::optional<ChallengeProgress> goals;
    };
    static constexpr float kDuration = 1.35f;
    Totals start_, latest_, end_;
    bool finished_ = false;
    bool played_ = false;
    float seconds_ = 0;
};

}  // namespace game
