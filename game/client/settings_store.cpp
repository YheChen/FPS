#include "game/client/settings_store.h"

#include <string>

#include "engine/core/log.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

#include <array>

// Privacy settings can deny even reads. Treat an inaccessible store as a
// temporary session and never let a JS exception abort the frame.
// clang-format off
EM_JS(int, fps_load_preferences, (char* out, int capacity), {
    try {
        const saved = localStorage.getItem("fps.settings.v1");
        if (saved && saved.length < capacity && lengthBytesUTF8(saved) < capacity) {
            stringToUTF8(saved, out, capacity);
            return 1;
        }
    } catch (error) {}
    return 0;
});
EM_JS(int, fps_store_preferences, (const char* encoded), {
    try {
        localStorage.setItem("fps.settings.v1", UTF8ToString(encoded));
        return 1;
    } catch (error) {
        return 0;
    }
});
// clang-format on
#else
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <filesystem>
#include <string_view>
#include <system_error>

#include "game/client/user_data.h"
#endif

namespace game {

#if !defined(__EMSCRIPTEN__)
namespace {

std::filesystem::path from_utf8(std::string_view text) {
    // SDL paths are UTF-8 even when the native filesystem uses wide paths.
    return std::filesystem::path{std::u8string(text.begin(), text.end())};
}

UserData resolve_user_data() {
    if (const auto* redirect = SDL_getenv("FPS_USER_DATA_DIR"); redirect && *redirect)
        return UserData{{}, {}, from_utf8(redirect)};

    std::filesystem::path directory;
    if (auto* preferences = SDL_GetPrefPath("FPS", "FPS")) {
        directory = from_utf8(preferences);
        SDL_free(preferences);
    } else {
        eng::log::warn("User data folder unavailable. Settings are read-only.");
    }
    std::error_code ec;
    const auto working = std::filesystem::current_path(ec);
    return UserData{directory, working};
}

}  // namespace

UserData& user_data() {
    static auto data = resolve_user_data();
    return data;
}
#endif

Settings load_settings() {
    Settings settings;
#if defined(__EMSCRIPTEN__)
    std::array<char, 16384> saved{};
    if (fps_load_preferences(saved.data(), static_cast<int>(saved.size())))
        settings = parse_settings(saved.data());
#else
    if (const auto text = user_data().read_settings())
        settings = parse_settings(*text);
#endif
    // A browser tab can be closed before the first menu change.
    if (ensure_profile(settings))
        save_settings(settings);
    return settings;
}

void save_settings(const Settings& settings) {
    const std::string text = serialize_settings(settings);
#if defined(__EMSCRIPTEN__)
    if (!fps_store_preferences(text.c_str()))
        eng::log::warn("Settings could not be saved to browser storage");
#else
    if (!user_data().write_settings(text))
        eng::log::warn("Could not save fps_settings.cfg. Previous settings retained.");
#endif
}

}  // namespace game
