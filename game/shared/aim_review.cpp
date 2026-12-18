#include "game/shared/aim_review.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <sstream>

#include "game/shared/bot.h"

namespace game {
namespace {

// Require a thirty percentage point lead with a sample on BOTH sides.
// Pool shots in the same band so a player with one lucky hit has little weight.
bool above_peers(std::uint32_t successes, std::uint32_t total, std::uint32_t other_successes,
                 std::uint32_t other_total) {
    return total >= 12 && other_total >= 12 &&
           10ull * successes * other_total >=
               10ull * other_successes * total + 3ull * total * other_total;
}

}  // namespace

void AimReview::Examples::add(std::uint32_t first, std::uint32_t last) {
    recent[count % recent.size()] = {first, last};
    ++count;
}

void AimReview::reset_life() {
    previous_.reset();
    turn_.reset();
    acquired_ = {};
}

void AimReview::sample(const AimSample& input) {
    if (previous_ && input.tick - previous_->tick != 1)
        reset_life();

    if (previous_) {
        const float yaw = shortest_angle_delta(previous_->yaw, input.yaw);
        const float pitch = input.pitch - previous_->pitch;
        const float speed = std::hypot(yaw, pitch);
        // At 60 Hz even Deadly turns at most 0.133 rad per axis per tick.
        // Compare with the player's own two-second moving average BEFORE
        // folding in this turn. A fast turn gets credit for at most one hit.
        if (speed >= 0.5f && speed >= 4.0f * normal_)
            turn_ = Turn{input.tick, speed, normal_};
        normal_ += (speed - normal_) / 120.0f;
        if (turn_ && input.tick - turn_->tick > 2)
            turn_.reset();

        // A held automatic crossing a hitbox or coming off cooldown isn't
        // a fresh decision to shoot. Count only edges that fired a round.
        if (input.trigger && !previous_->trigger && input.fired) {
            ++pulls_;
            if (input.target < kMaxPlayers && input.target != previous_->target)
                triggers_.add(previous_->tick, input.tick);
        }

        // Ignore flat rows in the pattern and saturated kicks. Require the
        // inverse vector on BOTH axes to within 20 microradians.
        if (previous_->fired && std::hypot(input.recoil_yaw, input.recoil_pitch) >= 0.0002f) {
            ++kicks_;
            if (std::hypot(yaw + input.recoil_yaw, pitch + input.recoil_pitch) <= 0.00002f)
                cancelled_.add(previous_->tick, input.tick);
        }
    }

    // A target may leave and re-enter the crosshair many times while it
    // remains visible. Only the first acquisition measures reaction time.
    if (input.target < kMaxPlayers && input.visible_ticks > 0) {
        const auto delay = input.visible_ticks - 1;
        const auto first_seen = input.tick - delay;
        if (acquired_[input.target] != first_seen) {
            acquired_[input.target] = first_seen;
            ++acquisitions_;
            reaction_ticks_ += delay;
            if (delay == 0)
                instant_.add(first_seen, input.tick);
        }
    }

    if (input.fired) {
        ++shots_;
        if (input.hit) {
            ++hits_;
            if (turn_) {
                last_snap_ = *turn_;
                snaps_.add(turn_->tick - 1, input.tick);
                turn_.reset();
            }
        }
        if (input.distance > 0.0f) {
            auto& band = bands_[input.distance < 10.0f ? 0 : input.distance < 25.0f ? 1 : 2];
            ++band.shots;
            if (input.hit) {
                band.hits.add(input.tick, input.tick);
                if (input.head)
                    ++band.heads;
            }
        }
    }
    previous_ = input;
}

AimReport AimReview::report(std::span<const AimReview> peers) const {
    AimReport result;
    result.shots = shots_;
    result.hits = hits_;
    std::ostringstream out;
    const auto examples = [&](const Examples& events) {
        const auto count = std::min<std::size_t>(events.count, events.recent.size());
        for (std::size_t i = 0; i < count; ++i) {
            const auto& range = events.recent[(events.count - count + i) % events.recent.size()];
            out << (i == 0 ? " ticks=[" : ",") << range.first << '-' << range.last;
        }
        if (count)
            out << ']';
    };
    out << "snap=" << snaps_.count << '/' << hits_;
    examples(snaps_);
    if (snaps_.count)
        out << " last_mrad/tick=" << std::lround(last_snap_.speed * 1000.0f)
            << " normal=" << std::lround(last_snap_.normal * 1000.0f);
    out << " trigger=" << triggers_.count << '/' << pulls_;
    examples(triggers_);
    out << " recoil=" << cancelled_.count << '/' << kicks_;
    examples(cancelled_);
    out << " instant=" << instant_.count << '/' << acquisitions_;
    if (acquisitions_)
        out << " mean_reaction_ticks=" << reaction_ticks_ / acquisitions_;
    examples(instant_);

    // Mechanical patterns require both repetition and consistency. Perfect
    // tracking or a favourable matchup can raise a score but cannot flag it.
    if (snaps_.count >= 6 && 2 * snaps_.count >= hits_)
        result.score += 60;
    if (triggers_.count >= 12 && 10 * triggers_.count >= 9 * pulls_)
        result.score += 60;
    if (cancelled_.count >= 12 && 10 * cancelled_.count >= 9 * kicks_)
        result.score += 60;
    if (instant_.count >= 6 && 4 * instant_.count >= 3 * acquisitions_)
        result.score += 10;

    bool accurate = false;
    bool headshots = false;
    constexpr std::array names{"<10m", "10-25m", "25+m"};
    for (std::size_t i = 0; i < bands_.size(); ++i) {
        const auto& band = bands_[i];
        if (!band.shots)
            continue;
        std::uint32_t shots = 0;
        std::uint32_t hits = 0;
        std::uint32_t heads = 0;
        for (const auto& peer : peers) {
            if (&peer == this)
                continue;
            shots += peer.bands_[i].shots;
            hits += peer.bands_[i].hits.count;
            heads += peer.bands_[i].heads;
        }
        out << ' ' << names[i] << " hits=" << band.hits.count << '/' << band.shots
            << " head=" << band.heads << '/' << band.hits.count << " peers=" << hits << '/' << shots
            << ',' << heads << '/' << hits;
        examples(band.hits);
        accurate |= above_peers(band.hits.count, band.shots, hits, shots);
        headshots |= above_peers(band.heads, band.hits.count, heads, hits);
    }
    if (accurate)
        result.score += 5;
    if (headshots)
        result.score += 5;
    result.score = std::min(result.score, 100);
    result.flagged = result.score >= 60;
    result.evidence = out.str();
    return result;
}

}  // namespace game
