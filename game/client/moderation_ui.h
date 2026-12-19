#pragma once

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <optional>

#include "game/shared/protocol.h"

namespace game {
class NetClient;
class ModerationState;
struct MenuPanel;

class ModerationScreen {
public:
    bool admin_open() const { return admin_; }
    void draw(ImVec2 origin, float scale, NetClient& net);

private:
    using Panel = MenuPanel;
    void report(const Panel& panel, NetClient& net);
    void browse(const Panel& panel, NetClient& net);
    void review(const Panel& panel, NetClient& net, const AdminItem& item);
    void load(NetClient& net, RemoteAction page, std::uint32_t index);

    std::size_t roster_page_ = 0;
    std::optional<std::uint8_t> target_;
    std::uint32_t revision_ = 0;
    ReportReason reason_ = ReportReason::Other;

    bool admin_ = false;
    RemoteAction page_ = RemoteAction::Players;
    std::uint32_t index_ = 0;
    std::optional<std::uint32_t> selected_;
    std::size_t detail_page_ = 0;
    std::size_t action_ = 0;
    std::size_t duration_ = 0;
};

void draw_moderation_feedback(const ModerationState& state, bool in_menu);

}  // namespace game
