#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

#include "engine/platform/input.h"
#include "engine/rendering/texture.h"
#include "game/client/settings.h"

namespace game {

enum class MenuContext { Lobby, Connecting, Practice, Match, Replay };
enum class MenuAction { None, Join, Practice, Resume, Leave, Quit, Reload, CancelRetry };

struct MenuStatus {
    MenuContext context;
    std::string_view message;
    int attempts = 0;
    float retry_seconds = 0;
    bool touch = false;
};

class Menu {
public:
    explicit Menu(const std::filesystem::path& assets);

    MenuAction draw(const MenuStatus& status, Settings& settings, std::span<char> name,
                    std::span<char> address, const eng::InputState& input);
    void reset() {
        page_ = Page::Play;
        capture_.reset();
        pad_capture_.reset();
    }
    bool capturing() const { return capture_.has_value() || pad_capture_.has_value(); }
    bool back();  // true if a subpage consumed Escape
    const char* page_name(bool paused) const;

private:
    enum class Page { Play, Settings, Controls, Confirm };
    Page page_ = Page::Play;
    int preferences_ = 0;
    int controls_ = 0;
    std::optional<Action> capture_;
    std::optional<PadAction> pad_capture_;
    std::optional<eng::Texture2D> art_;
};

}  // namespace game
