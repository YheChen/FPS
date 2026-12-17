#if defined(__EMSCRIPTEN__)
// The WebAudio unlock handler runs on the first menu click. Its JS calls
// Module._ma_device__on_notification_unlocked by name. In the pinned release
// the definition lacks the C linkage used by the other WebAudio callbacks.
struct ma_device;
extern "C" void ma_device__on_notification_unlocked(ma_device*);
#endif

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <miniaudio.h>

#include "engine/audio/audio_engine.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/audio/audio_listener.h"
#include "engine/core/log.h"

namespace eng {

namespace {

// Attenuation policy for a ~45 m arena (arena01 is 40x40, arena02 48x32).
//
// Inverse-distance is the model to reach for: it is the physical law for a
// point source, and unlike the linear model it never reaches zero, so a shot
// across the map stays audible instead of dropping off a cliff at some
// arbitrary radius. The other two knobs are what adapt it to a room this
// size:
//
//  - min distance 5 m: no falloff at all inside that radius. A rifle going
//    off at arm's length should not be louder than one across the room by a
//    factor of fifty, and it also keeps the 1/d curve away from its
//    singularity at zero.
//  - max distance 60 m: past the longest diagonal of either arena (56.6 m and
//    57.7 m), so the curve is never clipped anywhere a player can stand.
//  - rolloff 0.5: half the physical rate. A true 1/d law puts the far corner
//    of the map at -21 dB, which is technically audible and practically
//    ignorable; halved, the far corner sits at 0.16 gain -- within a few
//    percent of the 0.15 floor the old hand-faked distance curve used, so
//    perceived loudness is roughly preserved while direction becomes real.
constexpr float kMinDistanceMeters = 5.0f;
constexpr float kMaxDistanceMeters = 60.0f;
constexpr float kRolloff = 0.5f;

// A ring buffer alone reports end-of-sound when it runs dry. This data
// source returns silence instead so the mixer can keep the same spatializer
// and resampler across successive packets and short network stalls.
struct VoiceStream {
    ma_data_source_base source{};  // first member for miniaudio's callbacks
    ma_pcm_rb ring{};
    ma_sound sound{};
    bool ready = false;

    static ma_result read(ma_data_source* data, void* output, ma_uint64 count,
                          ma_uint64* read_count) {
        auto& voice = *static_cast<VoiceStream*>(data);
        ma_uint64 received = 0;
        ma_data_source_read_pcm_frames(&voice.ring, output, count, &received);
        if (output && received < count) {
            auto* tail = ma_offset_pcm_frames_ptr(output, received, ma_format_s16, 1);
            ma_silence_pcm_frames(tail, count - received, ma_format_s16, 1);
        }
        *read_count = count;
        return MA_SUCCESS;
    }

    static ma_result format(ma_data_source* data, ma_format* type, ma_uint32* channels,
                            ma_uint32* rate, ma_channel* map, std::size_t capacity) {
        auto& voice = *static_cast<VoiceStream*>(data);
        return ma_data_source_get_data_format(&voice.ring, type, channels, rate, map, capacity);
    }

    bool open(ma_engine& engine) {
        static constexpr ma_data_source_vtable callbacks{read,    nullptr, format, nullptr,
                                                         nullptr, nullptr, 0};
        // The game thread writes whole blocks. The mixer reads at its own
        // device rate. Six blocks bound outstanding audio to 120 ms.
        if (ma_pcm_rb_init(ma_format_s16, 1, 6 * 960, nullptr, nullptr, &ring) != MA_SUCCESS)
            return false;
        ma_pcm_rb_set_sample_rate(&ring, 48000);
        const ma_data_source_config config{&callbacks};
        if (ma_data_source_init(&config, &source) != MA_SUCCESS) {
            ma_pcm_rb_uninit(&ring);
            return false;
        }
        if (ma_sound_init_from_data_source(&engine, &source, 0, nullptr, &sound) != MA_SUCCESS) {
            ma_data_source_uninit(&source);
            ma_pcm_rb_uninit(&ring);
            return false;
        }
        ready = true;
        // Keep a distant teammate intelligible even across a large map.
        ma_sound_set_attenuation_model(&sound, ma_attenuation_model_inverse);
        ma_sound_set_min_distance(&sound, kMinDistanceMeters);
        ma_sound_set_max_distance(&sound, 20.0f);
        ma_sound_set_rolloff(&sound, 0.25f);
        return true;
    }

    ~VoiceStream() {
        if (ready) {
            ma_sound_uninit(&sound);
            ma_data_source_uninit(&source);
            ma_pcm_rb_uninit(&ring);
        }
    }

    void enqueue(std::span<const std::int16_t, 960> pcm) {
        // Capacity and every committed write are whole multiples of a block,
        // so a write never straddles the end. Drop overflow without blocking.
        ma_uint32 count = 960;
        void* destination = nullptr;
        if (ma_pcm_rb_acquire_write(&ring, &count, &destination) == MA_SUCCESS && count == 960) {
            std::copy(pcm.begin(), pcm.end(), static_cast<std::int16_t*>(destination));
            ma_pcm_rb_commit_write(&ring, count);
        }
    }
};

}  // namespace

struct AudioEngine::Impl {
    ma_engine engine{};
    bool engine_ready = false;

    // Only the target crosses threads. The mixer owns all filter history and
    // the stable Impl address survives moves of the AudioEngine handle.
    std::atomic<float> muffle{0.0f};
    std::array<float, MA_MAX_CHANNELS> low{};

    static void filter(void* context, float* output, ma_uint64 frames) {
        auto& audio = *static_cast<Impl*>(context);
        const float amount = audio.muffle.load(std::memory_order_relaxed);
        if (amount == 0)
            return;
        const auto channels = ma_engine_get_channels(&audio.engine);
        // One pole near 600 Hz at 48 kHz. Blend toward a quieter, band-limited
        // signal even for sounds already playing when the effect starts.
        for (ma_uint64 i = 0; i < frames; ++i) {
            for (ma_uint32 ch = 0; ch < channels; ++ch) {
                float& history = audio.low[ch];
                history += 0.075f * (*output - history);
                *output += amount * (0.2f * history - *output);
                ++output;
            }
        }
    }

    // Mirrors what was last pushed into miniaudio's listener. Kept so a
    // spatial play can report where the sound landed relative to the ears
    // without reading back through miniaudio's atomics.
    glm::vec3 listener_position{0.0f};
    glm::vec3 listener_forward{0.0f, 0.0f, -1.0f};
    glm::vec3 listener_up{0.0f, 1.0f, 0.0f};

    // Decoded templates, keyed by path string.
    std::unordered_map<std::string, std::unique_ptr<ma_sound>> templates;
    // Live one-shot instances; culled in update().
    std::vector<std::unique_ptr<ma_sound>> playing;
    std::unordered_map<std::uint8_t, VoiceStream> voices;

    ~Impl() {
        voices.clear();
        // Instances must die before their templates, templates before engine.
        for (auto& sound : playing) {
            ma_sound_uninit(sound.get());
        }
        playing.clear();
        for (auto& [path, sound] : templates) {
            ma_sound_uninit(sound.get());
        }
        templates.clear();
        if (engine_ready) {
            ma_engine_uninit(&engine);
        }
    }
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {}

std::optional<AudioEngine> AudioEngine::create() {
    AudioEngine audio;
    auto config = ma_engine_config_init();
    config.onProcess = Impl::filter;
    config.pProcessUserData = audio.impl_.get();
    if (ma_engine_init(&config, &audio.impl_->engine) != MA_SUCCESS) {
        log::error("miniaudio engine init failed (no audio device?)");
        return std::nullopt;
    }
    audio.impl_->engine_ready = true;
    log::info("Audio engine initialized");
    return audio;
}

AudioEngine::~AudioEngine() = default;
AudioEngine::AudioEngine(AudioEngine&&) noexcept = default;
AudioEngine& AudioEngine::operator=(AudioEngine&&) noexcept = default;

void AudioEngine::set_listener(const glm::vec3& position, const glm::vec3& forward,
                               const glm::vec3& up) {
    if (!impl_->engine_ready) {
        return;
    }
    impl_->listener_position = position;
    impl_->listener_forward = forward;
    impl_->listener_up = up;
    // No axis flip: miniaudio's listener is right-handed with -Z forward by
    // default (ma_handedness_right), the same convention as eng::Camera.
    ma_engine_listener_set_position(&impl_->engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&impl_->engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&impl_->engine, 0, up.x, up.y, up.z);
}

void AudioEngine::play(const std::filesystem::path& path, float volume, float pitch) {
    start(path, volume, pitch, nullptr);
}

void AudioEngine::play_at(const std::filesystem::path& path, const glm::vec3& position,
                          float volume, float pitch) {
    start(path, volume, pitch, &position);
}

void AudioEngine::play_voice(std::uint8_t id, std::span<const std::int16_t, 960> pcm,
                             glm::vec3 position, float volume) {
    const auto [it, inserted] = impl_->voices.try_emplace(id);
    auto& voice = it->second;
    if (inserted && !voice.open(impl_->engine)) {
        log::warn("Audio: failed to open voice stream {}", id);
        impl_->voices.erase(it);
        return;
    }
    ma_sound_set_position(&voice.sound, position.x, position.y, position.z);
    ma_sound_set_volume(&voice.sound, std::clamp(volume, 0.0f, 1.0f));
    voice.enqueue(pcm);
    if (inserted)
        ma_sound_start(&voice.sound);
}

void AudioEngine::stop_voice(std::uint8_t id) {
    impl_->voices.erase(id);
}

void AudioEngine::start(const std::filesystem::path& path, float volume, float pitch,
                        const glm::vec3* position) {
    if (!impl_->engine_ready) {
        return;
    }
    const std::string key = path.string();

    ma_sound* source = nullptr;
    if (const auto it = impl_->templates.find(key); it != impl_->templates.end()) {
        source = it->second.get();
    } else {
        // The template is never started, so its own spatialization flag is
        // irrelevant; ma_sound_init_copy takes the instance's flags.
        auto loaded = std::make_unique<ma_sound>();
        const ma_result result = ma_sound_init_from_file(
            &impl_->engine, key.c_str(), MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION,
            nullptr, nullptr, loaded.get());
        if (result != MA_SUCCESS) {
            log::error("Audio: failed to load '{}' (ma_result {})", key, static_cast<int>(result));
            return;
        }
        source = loaded.get();
        impl_->templates.emplace(key, std::move(loaded));
    }

    // The cast is not decoration: miniaudio's sound flags are enumerators,
    // and GCC's -Wextra rejects a conditional whose arms are an enum and a
    // plain integer. Both arms have to be ma_uint32.
    const ma_uint32 no_spatialization = static_cast<ma_uint32>(MA_SOUND_FLAG_NO_SPATIALIZATION);
    const ma_uint32 flags = position != nullptr ? ma_uint32{0} : no_spatialization;
    auto instance = std::make_unique<ma_sound>();
    if (ma_sound_init_copy(&impl_->engine, source, flags, nullptr, instance.get()) != MA_SUCCESS) {
        log::warn("Audio: failed to instance '{}'", key);
        return;
    }
    if (position != nullptr) {
        // Position before start, so the very first mixed frame is already
        // panned; a shot that begins centred and slides into place clicks.
        ma_sound_set_position(instance.get(), position->x, position->y, position->z);
        ma_sound_set_attenuation_model(instance.get(), ma_attenuation_model_inverse);
        ma_sound_set_min_distance(instance.get(), kMinDistanceMeters);
        ma_sound_set_max_distance(instance.get(), kMaxDistanceMeters);
        ma_sound_set_rolloff(instance.get(), kRolloff);

        // Trace, not debug: one line per gunshot is far too much for normal
        // play, but it is the only way to check the left/right sign of a
        // running client from the outside. The local coordinates come from
        // the same maths miniaudio pans with (audio_listener.h), so "right"
        // here is what the right speaker gets.
        const glm::vec3 local = listener_space(impl_->listener_position, impl_->listener_forward,
                                               impl_->listener_up, *position);
        log::trace(
            "Audio 3D '{}' emitter ({:.2f}, {:.2f}, {:.2f}) listener ({:.2f}, {:.2f}, {:.2f}) "
            "forward ({:.2f}, {:.2f}, {:.2f}) -> local ({:.2f}, {:.2f}, {:.2f}) {} {} {:.2f} m",
            key, position->x, position->y, position->z, impl_->listener_position.x,
            impl_->listener_position.y, impl_->listener_position.z, impl_->listener_forward.x,
            impl_->listener_forward.y, impl_->listener_forward.z, local.x, local.y, local.z,
            local.x >= 0.0f ? "right" : "left", local.z <= 0.0f ? "front" : "behind",
            glm::length(local));
    }
    ma_sound_set_volume(instance.get(), volume);
    // Guarded rather than clamped: a pitch of zero stalls the resampler and
    // the instance never reaches its end, so it would sit in `playing`
    // forever. Anything outside a musically sane range is a caller bug, and
    // playing it straight is the most debuggable answer.
    if (pitch > 0.0f && pitch != 1.0f) {
        ma_sound_set_pitch(instance.get(), pitch);
    }
    ma_sound_start(instance.get());
    impl_->playing.push_back(std::move(instance));
}

void AudioEngine::set_master_volume(float volume) {
    if (impl_->engine_ready) {
        ma_engine_set_volume(&impl_->engine, volume);
    }
}

void AudioEngine::set_muffle(float amount) {
    impl_->muffle.store(std::clamp(amount, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AudioEngine::update() {
    std::erase_if(impl_->playing, [](const std::unique_ptr<ma_sound>& sound) {
        if (ma_sound_at_end(sound.get()) != 0) {
            ma_sound_uninit(sound.get());
            return true;
        }
        return false;
    });
}

}  // namespace eng
