#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include <string>

#include <glm/glm.hpp>

#include "game/shared/protocol.h"

namespace game {

struct HudBindings;

class NetClient;

// Capture names and emblems on receipt so slot reuse cannot change the log.
struct KillFeedEntry {
    std::uint8_t killer;
    std::uint8_t victim;
    std::string killer_name;
    std::string victim_name;
    float ttl;
    bool headshot = false;
    std::string announcement{};  // Objective updates and team callouts.
    KillSource source = KillSource::Weapon;
    std::uint8_t killer_emblem = 0;
    std::uint8_t victim_emblem = 0;
};

struct ChatEntry {
    std::string name;
    std::string text;
    double received = 0.0;
    bool mine = false;
    bool server = false;
};

glm::vec3 match_player_color(const NetClient& net, std::uint8_t id);

void draw_match_panels(NetClient& net, const std::deque<KillFeedEntry>& feed, bool scores_open,
                       bool rating_order, bool touch_scores, const HudBindings& hints);
void draw_match_chat(NetClient& net, const std::deque<ChatEntry>& log, double time, bool& open,
                     bool& focus_pending, std::span<char> input, bool scores_open,
                     const HudBindings& hints);

}  // namespace game
