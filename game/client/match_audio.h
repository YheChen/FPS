#pragma once

#include <filesystem>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/audio/audio_engine.h"
#include "game/client/announcer.h"
#include "game/client/zombie_audio.h"

namespace game {

class NetClient;
struct Settings;

// First-person sounds stay centred. Positional sounds are mixed after
// the frame's listener transform is known. The effects slider is live.
struct EffectAudio {
    eng::AudioEngine* mixer;
    std::filesystem::path folder;
    const Settings& settings;

    void play(const char* name, float volume = 1.0f, float pitch = 1.0f) const;
    void play_at(const char* name, const glm::vec3& position, float volume = 1.0f,
                 float pitch = 1.0f, eng::SoundKind kind = eng::SoundKind::Other,
                 float range = 60.0f) const;
    void gunshot(const char* name, bool suppressed, const glm::vec3* source = nullptr) const;
};

struct MapMarkers;
class ReplaySession;

class HordeAudio {
public:
    void update(NetClient* net, const ReplaySession* playback, bool paused,
                const MapMarkers& arena_markers, const glm::vec3& listener,
                const EffectAudio& sounds);

private:
    ZombieAmbience zombie_ambience;
    ReplayZombieAudio replay_zombie_audio;
};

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
