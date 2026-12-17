#include "game/client/web_maps.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

#include <filesystem>
#include <string>
#include <vector>

namespace game {
namespace {

struct Package {
    const char* path;
    const char* digest;
};
constexpr Package packages[] = {
#include "web_packages.inc"
};

// Keep the game loop responsive. Never hold a WASM heap view over an
// await, or accept an address or file path supplied by the network.
// clang-format off
EM_JS(void, fps_download_map, (const char* name, const char* digest), {
    const path = UTF8ToString(name);
    const expected = UTF8ToString(digest);
    const abort = new AbortController();
    const timeout = setTimeout(() => abort.abort(), 15000);
    const label = document.createElement('div');
    label.setAttribute('role', 'status');
    label.style.cssText = 'position:fixed;inset:0;display:grid;place-items:center;' +
        'background:rgba(7,14,22,.86);color:#ffd34e;font:bold 20px system-ui;z-index:20';
    label.textContent = 'Loading ' + path.split('/').pop().slice(0,-4).toUpperCase() + '…';
    document.body.appendChild(label);
    Module.mapState = 0;
    (async () => {
        try {
            const response = await fetch(path, {redirect:'error', signal:abort.signal});
            const cap = 8 * 1024 * 1024;
            if (!response.ok || Number(response.headers.get('content-length')) > cap) throw Error();
            const reader = response.body.getReader();
            const chunks = [];
            let size = 0;
            for (;;) {
                const part = await reader.read();
                if (part.done) break;
                size += part.value.byteLength;
                if (size > cap) throw Error();
                chunks.push(part.value);
            }
            const data = await new Blob(chunks).arrayBuffer();
            if (crypto.subtle) {
                const hash = await crypto.subtle.digest('SHA-256', data);
                const hex = Array.from(new Uint8Array(hash), n => n.toString(16).padStart(2,'0')).join("");
                if (hex !== expected) throw Error();
            }
            FS.mkdirTree('/assets/maps');
            FS.writeFile('/assets/' + path, new Uint8Array(data));
            Module.mapState = 1;
        } catch {
            abort.abort();
            Module.mapState = -1;
        } finally {
            clearTimeout(timeout);
            label.remove();
        }
    })();
});
// clang-format on
}  // namespace

std::vector<std::string> web_map_names() {
    std::vector<std::string> paths;
    for (const auto& package : packages)
        paths.emplace_back(package.path);
    return paths;
}

bool WebMaps::request(const std::string& path) {
    path_ = path;
    for (const auto& package : packages) {
        if (path == package.path) {
            if (std::filesystem::is_regular_file("/assets/" + path))
                return false;
            state_ = State::Loading;
            fps_download_map(package.path, package.digest);
            return true;
        }
    }
    state_ = State::Failed;
    return true;
}

WebMaps::State WebMaps::poll() {
    if (state_ == State::Loading) {
        const int status = EM_ASM_INT({ return Module.mapState; });
        if (status == 0)
            return State::Loading;
        state_ = status < 0 ? State::Failed : State::Ready;
    }
    const auto result = state_;
    state_ = State::Ready;
    return result;
}

std::string WebMaps::error() const {
    return "Cannot load " + path_ + ". Go online or choose a saved arena.";
}
}  // namespace game
#endif
