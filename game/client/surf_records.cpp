#include "game/client/surf_records.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "engine/assets/paths.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/surf_ghost.h"
#include "game/shared/surf_run.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// Browser storage can be denied or full. Keep the session record in memory
// in that case. A malformed record must never escape into the frame loop.
// clang-format off
EM_JS(int, fps_surf_read, (const char* key, char* out, int limit), {
    try {
        const text = localStorage.getItem(UTF8ToString(key));
        if (!text || text.length > 4 * Math.ceil(limit / 3)) return 0;
        const bytes = atob(text);
        if (bytes.length > limit) return 0;
        for (let i = 0; i < bytes.length; i++) HEAPU8[out + i] = bytes.charCodeAt(i);
        return bytes.length;
    } catch (e) { return 0; }
});
EM_JS(int, fps_surf_write, (const char* key, const char* bytes, int count), {
    try {
        let data = "";
        for (let i = 0; i < count; i += 8192)
            data += String.fromCharCode.apply(null, HEAPU8.subarray(bytes + i, bytes + Math.min(i + 8192, count)));
        localStorage.setItem(UTF8ToString(key), btoa(data));
        return 1;
    } catch (e) { return 0; }
});
// clang-format on
#else
#include "game/client/user_data.h"
#endif

namespace game {
namespace {

std::span<const std::uint8_t> as_bytes(std::string_view data) {
    return {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()};
}

#if defined(__EMSCRIPTEN__)
std::string storage_key(std::uint64_t id) {
    return std::format("fps.surf.{:016x}", id);
}
#endif

}  // namespace

std::optional<SurfGhost> SurfRecords::load() const {
#if defined(__EMSCRIPTEN__)
    std::string bytes(kMaxSurfGhostBytes, '\0');
    const int count =
        fps_surf_read(storage_key(id_).c_str(), bytes.data(), static_cast<int>(bytes.size()));
    if (count <= 0)
        return std::nullopt;
    bytes.resize(static_cast<std::size_t>(count));
    return decode_surf_ghost(as_bytes(bytes), key_);
#else
    const auto bytes = profile_.read_surf(id_, kMaxSurfGhostBytes);
    if (!bytes)
        return std::nullopt;
    return decode_surf_ghost(as_bytes(*bytes), key_);
#endif
}

bool SurfRecords::store(const SurfGhost& ghost) const {
    const auto bytes = encode_surf_ghost(ghost);
    if (bytes.empty())
        return false;
    const auto* data = reinterpret_cast<const char*>(bytes.data());
#if defined(__EMSCRIPTEN__)
    return fps_surf_write(storage_key(id_).c_str(), data, static_cast<int>(bytes.size())) != 0;
#else
    return profile_.write_surf(id_, {data, bytes.size()});
#endif
}

std::optional<SurfGhostPose> SurfRecords::sample(float alpha) const {
    if (!visible_ || !fastest_ || tick_ == 0 || finished_)
        return std::nullopt;
    return sample_surf_ghost(*fastest_,
                             static_cast<float>(tick_ - 1) + std::clamp(alpha, 0.0f, 1.0f));
}

void SurfRecords::begin(const std::filesystem::path& map_file, std::string_view map_path,
                        const MapMarkers& markers) {
    tick_ = 0;
    finished_ = false;
    new_best_ = false;
    saved_ = false;
    fastest_.reset();
    attempt_ = {};
    key_ = {};
    if (markers.spawns.empty() || markers.surf_gates.empty() ||
        markers.surf_gates.size() > kMaxSurfGates)
        return;
    const auto data = eng::read_text_file(map_file, false);
    if (!data || data->empty())
        return;
    previous_ = {markers.spawns.front(), 0.0f};
    key_ = surf_ghost_key(map_path, as_bytes(*data), markers.surf_gates.size());
    id_ = key_.course ^ (static_cast<std::uint64_t>(key_.movement) << 32);
    fastest_ = load();
}

void SurfRecords::tick(const SurfRun& run, const PlayerState& rider, float yaw) {
    if (key_.gate_count == 0)
        return;
    tick_ = run.elapsed_ticks;
    if (finished_) {
        if (run.finished)
            return;
        // Keep the old splits on the finish screen. Switch opponents
        // only when the rider starts another attempt.
        if (new_best_)
            fastest_ = std::move(attempt_);
        attempt_ = {};
        new_best_ = false;
        saved_ = false;
        finished_ = false;
    }

    const SurfGhostPose current{rider.position, yaw};
    record_surf_ghost(attempt_, key_, run, previous_, current);
    previous_ = current;
    if (!run.finished)
        return;
    finished_ = true;
    if (!faster_surf_ghost(attempt_, best()))
        return;
    // Another tab may have just published a better time.
    if (auto other = load(); other && faster_surf_ghost(*other, best())) {
        fastest_ = std::move(other);
        if (!faster_surf_ghost(attempt_, best()))
            return;
    }
    new_best_ = true;
    saved_ = store(attempt_);
}

}  // namespace game
