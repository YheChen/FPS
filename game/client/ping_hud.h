#pragma once

namespace game {

class NetClient;
class PingWheel;

bool can_ping(const NetClient& net);
void draw_ping_wheel(const PingWheel& wheel);

}  // namespace game
