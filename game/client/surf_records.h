#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "game/client/settings_store.h"
#include "game/shared/surf_ghost.h"
#include "game/shared/surf_run.h"

namespace game {

struct MapMarkers;
struct PlayerState;

// A personal best is local to this device. The player state is read only.
// The previous run stays available for comparisons through the finish.
class SurfRecords {
public:
#if !defined(__EMSCRIPTEN__)
    explicit SurfRecords(const UserData& profile = user_data()) : profile_(profile) {}
#endif
    void begin(const std::filesystem::path& map_file, std::string_view map_path,
               const MapMarkers& markers);
    void tick(const SurfRun& run, const PlayerState& rider, float yaw);
    void toggle() { visible_ = !visible_; }
    bool visible() const { return visible_; }
    bool new_best() const { return new_best_; }
    bool saved() const { return saved_; }
    const SurfGhost* best() const { return fastest_ ? &*fastest_ : nullptr; }
    std::optional<SurfGhostPose> sample(float alpha) const;

private:
#if !defined(__EMSCRIPTEN__)
    const UserData& profile_;
#endif
    std::optional<SurfGhost> load() const;
    bool store(const SurfGhost& ghost) const;

    SurfGhostKey key_{};
    std::uint64_t id_ = 0;
    std::optional<SurfGhost> fastest_;
    SurfGhost attempt_;
    SurfGhostPose previous_{};
    std::uint32_t tick_ = 0;
    bool finished_ = false;
    bool visible_ = true;
    bool new_best_ = false;
    bool saved_ = false;
};

}  // namespace game
