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
#include <fstream>

#include "engine/assets/paths.h"
#endif

namespace game {

Settings load_settings() {
#if defined(__EMSCRIPTEN__)
    std::array<char, 16384> saved{};
    if (fps_load_preferences(saved.data(), static_cast<int>(saved.size())))
        return parse_settings(saved.data());
#else
    if (const auto text = eng::read_text_file("fps_settings.cfg", false))
        return parse_settings(*text);
#endif
    return {};
}

void save_settings(const Settings& settings) {
    const std::string text = serialize_settings(settings);
#if defined(__EMSCRIPTEN__)
    if (!fps_store_preferences(text.c_str()))
        eng::log::warn("Settings could not be saved to browser storage");
#else
    std::ofstream file("fps_settings.cfg", std::ios::binary | std::ios::trunc);
    if (!(file << text))
        eng::log::warn("Could not save fps_settings.cfg");
#endif
}

}  // namespace game
