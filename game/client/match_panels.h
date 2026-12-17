#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include <string>

#include <glm/glm.hpp>

#include "game/shared/protocol.h"

namespace game {

class NetClient;

// Names are captured on receipt so a departing player cannot change the log.
struct KillFeedEntry {
    std::uint8_t killer;
    std::uint8_t victim;
    std::string killer_name;
    std::string victim_name;
    float ttl;
    bool headshot = false;
    std::string announcement{};  // Objective updates and team callouts.
    KillSource source = KillSource::Weapon;
};

struct ChatEntry {
    std::string name;
    std::string text;
    double received = 0.0;
    bool mine = false;
    bool server = false;
};

std::string match_player_name(const NetClient& net, std::uint8_t id);
glm::vec3 match_player_color(const NetClient& net, std::uint8_t id);

void draw_match_panels(const NetClient& net, const std::deque<KillFeedEntry>& feed,
                       bool scores_open);
void draw_match_chat(NetClient& net, const std::deque<ChatEntry>& log, double time, bool& open,
                     bool& focus_pending, std::span<char> input, bool scores_open);

}  // namespace game
