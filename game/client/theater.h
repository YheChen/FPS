#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "engine/platform/input.h"
#include "game/client/theater_controls.h"
#include "game/shared/replay.h"
#if !defined(__EMSCRIPTEN__)
#include "game/server/replay_archive.h"
#endif

namespace game {

class Theater : public TheaterControls {
public:
    void refresh(const char* address);
    void cancel();
    bool library(float x, float y, float scale);
    const std::string& replay_map() const { return loaded_->map_path; }
    Replay take_replay();

    // Returns true when the viewer requests the session menu.
    bool draw(const Replay& replay, std::uint32_t tick, const ReplayNames& names,
              const eng::InputState& input);

private:
    void request(std::string id);
    void receive(const std::string& body);
#if defined(__EMSCRIPTEN__)
    std::string address_;
#else
    std::optional<ReplayArchive> archive_;
#endif
    std::vector<RecentMatch> entries_;
    std::size_t page_ = 0;
    std::string message_;
    bool fetching_ = false;
    std::string requested_id_;
    std::optional<Replay> loaded_;
};

}  // namespace game
