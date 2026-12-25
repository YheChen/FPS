#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>

#include <glm/glm.hpp>

namespace eng {

class PhysicsWorld;

enum class SoundKind { Other, Footstep, Gunfire, Zombie };

// IDs belong to the issuing engine. A stopped or expired sound is safe
// to query and never refers to another instance of the same file.
struct SoundHandle {
    std::uint64_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(const SoundHandle&) const = default;
};

struct PlayingSound {
    glm::vec3 position{};
    float loudness = 0.0f;
    SoundKind kind = SoundKind::Other;
    float hearing_range = 60.0f;
};

// Sound playback on miniaudio. Decoded sound effects are cached by
// path; each play() spawns an independent instance. miniaudio mixes on its
// own audio thread; this class must only be used from the main thread.
class AudioEngine {
public:
    static std::optional<AudioEngine> create();

    ~AudioEngine();
    AudioEngine(AudioEngine&&) noexcept;
    AudioEngine& operator=(AudioEngine&&) noexcept;
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Where the player's ears are, in world space. `forward` and `up` use the
    // engine convention (+Y up, -Z forward, right-handed), which is also
    // miniaudio's default, so they go straight through unflipped -- see
    // audio_listener.h. Drive this from the camera every frame.
    void set_listener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up);

    // Plays a WAV/MP3/FLAC file at the given volume (0..1), unspatialized:
    // same in both ears, no distance falloff. This is the right call for
    // sounds that happen TO the listener rather than somewhere near them --
    // their own weapon, their own death, hit confirmation, UI. Panning those
    // makes the player's own head seem to be somewhere else.
    // Loads and caches on first use; failures are logged and swallowed
    // (sound is never fatal).
    //
    // `pitch` resamples playback (1.0 = as recorded, 1.05 = 5% up and 5%
    // shorter). It exists for the sounds that repeat: a footstep set of four
    // samples gives itself away within seconds when the same file comes back
    // bit-identical, and a few percent of pitch either way costs nothing and
    // makes the repeat inaudible. Do not use it to transpose -- a sound
    // designed at one pitch stops being that sound.
    void play(const std::filesystem::path& path, float volume = 1.0f, float pitch = 1.0f,
              bool muffled = false);

    // Plays the same file positioned at `position` in world space: panned and
    // attenuated against the listener. For anything that happens elsewhere in
    // the arena, where the direction is the information. Playback starts in
    // update() using this frame's ears. A sound outside hearing_range drops
    // out of the mix, even if the listener moves mid-sample.
    void play_at(const std::filesystem::path& path, const glm::vec3& position, float volume = 1.0f,
                 float pitch = 1.0f, SoundKind kind = SoundKind::Other, float hearing_range = 60.0f,
                 bool muffled = false);

    // Music uses the streaming decoder. Announcements replace the previous
    // line and never feed positional cues. The browser can suspend playback
    // until the first gesture. Retry the menu loop once ready() becomes true.
    bool ready() const;
    SoundHandle play_music(const std::filesystem::path& path, bool loop = false,
                           float fade_in_seconds = 0.0f);
    SoundHandle announce(const std::filesystem::path& path);
    bool playing(SoundHandle handle) const;
    void stop(SoundHandle handle, float fade_out_seconds = 0.0f);
    void set_music_volume(float volume);
    void set_announcer_volume(float volume);

    // One 20 ms block of mono, 48 kHz speech. Each speaker has a continuous
    // spatial stream. Stop it on mute or disconnect to discard queued speech.
    void play_voice(std::uint8_t id, std::span<const std::int16_t, 960> pcm, glm::vec3 position,
                    float volume);
    void stop_voice(std::uint8_t id);

    // Call once per render frame after set_listener() and play_at().
    void update(const PhysicsWorld& world, float dt);

    // Live positioned effects, excluding speech. Loudness is the nominal
    // gain after distance, occlusion, master volume and flash attenuation.
    // The span is valid until the next update().
    std::span<const PlayingSound> playing_sounds() const;

    // Master volume multiplier (0..1) applied to all sounds.
    void set_master_volume(float volume);

    // Temporary low-pass and attenuation applied after all sounds are mixed.
    void set_muffle(float amount);

private:
    AudioEngine();
    // Shared body of play()/play_at(); a non-null `position` is what makes an
    // instance spatial.
    void start(const std::filesystem::path& path, float volume, float pitch,
               const glm::vec3* position, SoundKind kind, float hearing_range, bool muffled);

    SoundHandle start_track(const std::filesystem::path& path, bool music, bool loop,
                            float fade_in_seconds);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace eng
