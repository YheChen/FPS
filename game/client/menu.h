#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/platform/input.h"
#include "engine/rendering/texture.h"
#include "game/client/settings.h"
#include "game/shared/bot.h"
#include "game/shared/protocol.h"

namespace game {

enum class MenuContext { Lobby, Connecting, Practice, Match, Replay, Bots };
enum class MenuAction { None, Join, Practice, Resume, Leave, Quit, Reload, CancelRetry, Bots };

struct LocalMatchConfig {
    std::string map;
    MatchMode mode = MatchMode::Tdm;
    int bots = 5;
    BotSkill skill = BotSkill::Normal;
};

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
    const LocalMatchConfig& bots() const { return bots_; }

private:
    enum class Page { Play, Settings, Controls, Confirm, Bots };
    Page page_ = Page::Play;
    LocalMatchConfig bots_;
    std::vector<std::string> maps_;
    int preferences_ = 0;
    int controls_ = 0;
    std::optional<Action> capture_;
    std::optional<PadAction> pad_capture_;
    std::optional<eng::Texture2D> art_;
};

}  // namespace game
