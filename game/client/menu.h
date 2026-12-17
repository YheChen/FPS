#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "engine/rendering/texture.h"

namespace game {

struct Settings {
    float sensitivity = 0.002f;  // radians per pixel
    float fov_degrees = 70.0f;
    float volume = 1.0f;
    std::string name = "player";
    std::string last_ip = "127.0.0.1";
};

enum class MenuContext { Lobby, Connecting, Practice, Match, Replay };
enum class MenuAction { None, Join, Practice, Resume, Leave, Quit, Reload, CancelRetry };

struct MenuStatus {
    MenuContext context;
    std::string_view message;
    int attempts = 0;
    float retry_seconds = 0;
};

class Menu {
public:
    explicit Menu(const std::filesystem::path& assets);

    MenuAction draw(const MenuStatus& status, Settings& settings, std::span<char> name,
                    std::span<char> address);
    void reset() { page_ = Page::Play; }
    bool back();  // true if a subpage consumed Escape
    const char* page_name(bool paused) const;

private:
    enum class Page { Play, Settings, Controls, Confirm };
    Page page_ = Page::Play;
    std::optional<eng::Texture2D> art_;
};

}  // namespace game
