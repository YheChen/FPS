#pragma once

#include <filesystem>
#include <string_view>

#include "engine/audio/audio_engine.h"
#include "game/client/announcer.h"

namespace game {

class NetClient;
struct Settings;

// Own playback rather than simulation time. Menu, practice, and live sessions
// share a mixer. Pending calls never follow a player out of a match.
class MatchAudio {
public:
    explicit MatchAudio(const std::filesystem::path& assets);
    void observe(const NetClient& client);
    void objective(const ObjectiveEventMsg& event) { announcements_.objective(event); }
    void update(eng::AudioEngine* mixer, const Settings& settings, bool lobby, float dt);
    void leave(eng::AudioEngine* mixer);
    void draw_caption(bool shopping) const;

private:
    std::filesystem::path folder_;
    Announcer announcements_;
    MatchMode mode_ = MatchMode::Tdm;
    eng::SoundHandle loop_;
    eng::SoundHandle line_;
    eng::SoundHandle sting_;
    float caption_time_ = 0;
    float retry_ = 0;
    std::string_view caption_;
};

}  // namespace game
