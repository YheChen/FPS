#pragma once

#include <imgui.h>

#include <cstddef>
#include <optional>
#include <string>

#include "game/shared/protocol.h"

namespace game {
class NetClient;
struct MenuPanel;
struct BoxMap;

enum class LibraryChoice { None, Back, Private, Bots };

class LibraryScreen {
public:
    void open(NetClient& net, const BoxMap* publish, bool new_room);
    LibraryChoice draw(ImVec2 origin, float scale, NetClient& net);
    const RoomSettingsMsg& setup() const { return setup_; }

private:
    void browse(const MenuPanel& panel, NetClient& net);
    LibraryChoice detail(const MenuPanel& panel, NetClient& net, const LibraryEntry& item);

    bool publishing_ = false;
    bool upload_failed_ = false;
    double room_ready_ = 0;
    std::string selected_;
    std::size_t mode_ = 0;
    std::optional<LibraryAction> confirm_;
    ReportReason reason_ = ReportReason::Other;
    RoomSettingsMsg setup_;
};

void draw_library_feedback(const NetClient& net);

}  // namespace game
