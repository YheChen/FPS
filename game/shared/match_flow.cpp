#include "game/shared/match_flow.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/shared/rng.h"

namespace game {

bool Warmup::advance(bool human_a, bool human_b) {
    if (elapsed_ == 0 && !human_a && !human_b)
        return false;
    if (countdown_ == 0 && human_a && human_b)
        countdown_ = 600;
    ++elapsed_;
    return elapsed_ >= 3600 || (countdown_ > 0 && --countdown_ == 0);
}

std::uint16_t Warmup::seconds() const {
    if (elapsed_ == 0)
        return 0;
    const int ticks = std::min(3600 - elapsed_, countdown_ ? countdown_ : 3600);
    return static_cast<std::uint16_t>((ticks + 59) / 60);
}

void AssistTracker::hit(std::uint8_t attacker, float damage, std::uint32_t tick) {
    auto& hits = hits_[attacker];
    std::erase_if(hits, [tick](const Hit& entry) { return tick - entry.tick > 300; });
    if (!hits.empty() && hits.back().tick == tick)
        hits.back().damage += damage;
    else
        hits.push_back({tick, damage});
}

bool AssistTracker::earned(std::uint8_t attacker, std::uint32_t tick) const {
    float total = 0;
    for (const auto& entry : hits_[attacker])
        if (tick - entry.tick <= 300)
            total += entry.damage;
    return total >= 30.0f;
}

void award_accolades(MatchSummaryMsg& summary) {
    const MatchRow* damage = nullptr;
    const MatchRow* accuracy = nullptr;
    const MatchRow* objectives = nullptr;
    for (const auto& row : summary.rows) {
        if (!damage || row.damage > damage->damage ||
            (row.damage == damage->damage && row.id < damage->id))
            damage = &row;
        if (!objectives || row.objectives > objectives->objectives ||
            (row.objectives == objectives->objectives && row.id < objectives->id))
            objectives = &row;
        if (row.shots < 20)
            continue;
        // Compare exact fractions without rounding, even on a tied percentage.
        if (accuracy) {
            const auto a = std::uint64_t{row.hits} * accuracy->shots;
            const auto b = std::uint64_t{accuracy->hits} * row.shots;
            if (a < b || (a == b && row.id > accuracy->id))
                continue;
        }
        accuracy = &row;
    }
    summary.most_damage = damage ? damage->id : kNoPlayer;
    summary.best_accuracy = accuracy ? accuracy->id : kNoPlayer;
    summary.most_objectives = objectives ? objectives->id : kNoPlayer;
}

std::vector<std::size_t> vote_options(std::size_t count, std::size_t current, std::uint32_t tick) {
    std::vector<std::size_t> result(count);
    for (std::size_t i = 0; i < count; ++i) {
        result[i] = (current + 1 + i) % count;
        if (i > 1) {
            const auto other = 1 + hash_combine(tick, static_cast<std::uint32_t>(i)) % i;
            std::swap(result[i], result[other]);
        }
    }
    return result;
}

std::size_t winning_option(const VoteTallyMsg& tally) {
    const auto& choices = tally.choices;
    std::size_t best = 0;
    bool tied = false;
    for (std::size_t i = 1; i < choices.size(); ++i) {
        if (choices[i].votes > choices[best].votes) {
            best = i;
            tied = false;
        } else if (choices[i].votes == choices[best].votes) {
            tied = true;
        }
    }
    return tied ? 0 : best;
}

}  // namespace game
