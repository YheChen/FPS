#include "game/server/vote_kick.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

constexpr auto kVoteDuration = static_cast<std::uint32_t>(30 * kTickRate);
constexpr auto kVoteCooldown = static_cast<std::uint32_t>(5 * 60 * kTickRate);
constexpr std::size_t kMinHumans = 3;

bool same_name(std::string_view a, std::string_view b) {
    // Fold ASCII only. Leave UTF-8 bytes intact and avoid locale dependence.
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return std::ranges::equal(a, b, {}, lower, lower);
}

}  // namespace

std::optional<VoteKickResult> VoteKick::command(std::uint32_t peer, std::string_view text,
                                                const std::map<std::uint32_t, std::string>& humans,
                                                std::optional<std::uint32_t> owner,
                                                std::uint32_t now) {
    const auto action = text.substr(0, text.find(' '));
    if (action != "/votekick" && action != "/yes" && action != "/no")
        return std::nullopt;
    if (!humans.contains(peer))
        return VoteKickResult{"Only players in this room can vote."};
    expire(now);
    if (action == "/votekick") {
        const auto name = sanitize_chat(text.substr(action.size()));
        if (name.empty())
            return VoteKickResult{"Use /votekick <name>."};
        std::optional<std::uint32_t> target;
        for (const auto& [id, candidate] : humans) {
            if (!same_name(sanitize_chat(candidate), name))
                continue;
            if (target)
                return VoteKickResult{"More than one player has that name."};
            target = id;
        }
        if (!target)
            return VoteKickResult{"No player with that name in this room."};
        if (*target == peer)
            return VoteKickResult{"You can't kick yourself."};
        const auto display = sanitize_chat(humans.at(*target));
        if (owner == peer) {
            active_.reset();
            return VoteKickResult{std::format("The room host kicked {}.", display), true, target};
        }
        if (active_)
            return VoteKickResult{"A kick vote is already running."};
        if (humans.size() < kMinHumans)
            return VoteKickResult{"Kick votes need at least three human players."};
        if (const auto last = last_start_.find(peer);
            last != last_start_.end() && now - last->second < kVoteCooldown)
            return VoteKickResult{"You can start a kick vote once every 5 minutes."};
        last_start_[peer] = now;
        active_ = Ballot{peer, *target, now, {{peer, true}}};
        return VoteKickResult{
            std::format("Kick {}? Vote /yes or /no within 30 seconds. The caller voted yes.",
                        display),
            true};
    }

    if (action != text)
        return VoteKickResult{"Vote with /yes or /no."};
    if (!active_)
        return VoteKickResult{"No kick vote is running."};
    const auto target = active_->target;
    if (peer == target)
        return VoteKickResult{"You can't vote on your own kick."};
    if (!active_->votes.emplace(peer, action == "/yes").second)
        return VoteKickResult{"You have already voted."};

    const auto display = sanitize_chat(humans.at(target));
    const auto yes = static_cast<std::size_t>(
        std::ranges::count_if(active_->votes, [](const auto& entry) { return entry.second; }));
    const auto voters = humans.size() - 1;  // The target has no ballot.
    const auto needed = voters / 2 + 1;
    if (yes >= needed) {
        active_.reset();
        return VoteKickResult{std::format("Vote passed. {} was kicked.", display), true, target};
    }
    if (yes + (voters - active_->votes.size()) < needed) {
        active_.reset();
        return VoteKickResult{std::format("Vote to kick {} failed.", display), true};
    }
    return VoteKickResult{
        std::format("Kick {}? {}/{} yes votes needed. Vote /yes or /no.", display, yes, needed),
        true};
}

bool VoteKick::expire(std::uint32_t now) {
    if (!active_ || now - active_->started < kVoteDuration)
        return false;
    active_.reset();
    return true;
}

bool VoteKick::disconnect(std::uint32_t peer, std::size_t remaining_humans) {
    last_start_.erase(peer);
    if (!active_)
        return false;
    if (active_->initiator == peer || active_->target == peer || remaining_humans < kMinHumans) {
        active_.reset();
        return true;
    }
    active_->votes.erase(peer);
    return false;
}

}  // namespace game
