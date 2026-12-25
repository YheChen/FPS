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

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, fps_audio_running, (int index), {
    return miniaudio.get_device_by_index(index).webaudio.state === "running";
});
// clang-format on
#endif

#include "engine/audio/audio_engine.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "engine/audio/audio_listener.h"
#include "engine/audio/mix.h"
#include "engine/audio/nearest_sounds.h"
#include "engine/audio/occlusion.h"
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

bool playback_running(ma_engine& engine) {
    auto* device = ma_engine_get_device(&engine);
    if (!ma_device_is_started(device))
        return false;
#if defined(__EMSCRIPTEN__)
    // miniaudio can report "started" while the browser still requires
    // a user gesture. Never let sounds pile up or cue during suspension.
    return device->pContext->backend == ma_backend_webaudio &&
           fps_audio_running(device->webaudio.deviceIndex) != 0;
#else
    return true;
#endif
}

// Each positioned sound feeds a pass-through control node, then an LPF,
// then the engine endpoint. Reconfiguring a filter from the render thread
// would race the mixer. Publish only the frequency and change coefficients
// on the mixer immediately before it processes the same block. Reinit with
// unchanged channel count and order keeps the filter history and heap.
struct SpatialFilter {
    ma_node_base control{};  // first member for the node callback
    ma_lpf_node lowpass{};
    ma_lpf_config config{};
    std::atomic<float> cutoff{0.0f};
    bool ready = false;

    glm::vec3 position{};
    float volume = 0.0f;
    SoundOcclusion occlusion;
    float max_cutoff = 24000.0f;

    static void process(ma_node* node, const float**, ma_uint32*, float**, ma_uint32*) {
        auto& filter = *static_cast<SpatialFilter*>(node);
        const float hz = filter.cutoff.load(std::memory_order_relaxed);
        if (filter.config.cutoffFrequency != hz) {
            filter.config.cutoffFrequency = hz;
            ma_lpf_node_reinit(&filter.config, &filter.lowpass);
        }
    }

    bool attach(ma_sound& sound) {
        auto* engine = ma_sound_get_engine(&sound);
        if (!engine)
            return false;
        auto* graph = ma_engine_get_node_graph(engine);
        if (!graph)
            return false;
        const auto channels = ma_engine_get_channels(engine);
        const auto rate = ma_engine_get_sample_rate(engine);
        static constexpr ma_node_vtable callbacks{process, nullptr, 1, 1, MA_NODE_FLAG_PASSTHROUGH};
        auto node = ma_node_config_init();
        node.vtable = &callbacks;
        node.pInputChannels = &channels;
        node.pOutputChannels = &channels;
        if (ma_node_init(graph, &node, nullptr, &control) != MA_SUCCESS)
            return false;

        const float open = occlusion_cutoff(0.0f, static_cast<float>(rate));
        cutoff.store(open, std::memory_order_relaxed);
        const auto lpf = ma_lpf_node_config_init(channels, rate, open, 2);
        config = lpf.lpf;
        if (ma_lpf_node_init(graph, &lpf, nullptr, &lowpass) != MA_SUCCESS) {
            ma_node_uninit(&control, nullptr);
            return false;
        }
        ready = true;
        return ma_node_attach_output_bus(&sound, 0, &control, 0) == MA_SUCCESS &&
               ma_node_attach_output_bus(&control, 0, &lowpass, 0) == MA_SUCCESS &&
               ma_node_attach_output_bus(&lowpass, 0, ma_engine_get_endpoint(engine), 0) ==
                   MA_SUCCESS;
    }

    ~SpatialFilter() {
        if (ready) {
            ma_lpf_node_uninit(&lowpass, nullptr);
            ma_node_uninit(&control, nullptr);
        }
    }

    void update(ma_sound& sound, const PhysicsWorld& world, glm::vec3 listener, float dt) {
        const bool first = !occlusion.sampled;
        update_occlusion(occlusion, world, listener, position, dt);
        const auto rate = ma_engine_get_sample_rate(ma_sound_get_engine(&sound));
        cutoff.store(
            std::min(max_cutoff, occlusion_cutoff(occlusion.amount, static_cast<float>(rate))),
            std::memory_order_relaxed);
        ma_sound_set_volume(&sound, volume * occlusion_gain(occlusion.amount));
        if (first)
            ma_sound_start(&sound);
    }
};

// File-backed music and announcements never occupy a spatial effect
// slot. Each instance and the group it feeds must stay at a stable address.
struct Track {
    ma_sound sound{};
    bool initialized = false;
    bool music = false;

    bool active() const {
        return initialized && ma_sound_is_playing(&sound) && !ma_sound_at_end(&sound);
    }

    ~Track() {
        if (initialized)
            ma_sound_uninit(&sound);
    }
};

ma_uint64 fade_milliseconds(float seconds) {
    if (!(seconds > 0.0f))
        return 0;
    return static_cast<ma_uint64>(std::min(seconds, 60.0f) * 1000.0f);
}

struct OneShot {
    ma_sound sound{};
    bool ready = false;
    std::optional<SpatialFilter> filter;
    bool positioned = false;
    SoundKind kind = SoundKind::Other;
    float hearing_range = kMaxDistanceMeters;
    std::string trace_path;

    ~OneShot() {
        if (ready)
            ma_sound_uninit(&sound);
    }
};

// A ring buffer alone reports end-of-sound when it runs dry. This data
// source returns silence instead so the mixer can keep the same spatializer
// and resampler across successive packets and short network stalls.
struct VoiceStream {
    ma_data_source_base source{};  // first member for miniaudio's callbacks
    ma_pcm_rb ring{};
    ma_sound sound{};
    SpatialFilter filter;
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
        if (ma_sound_init_from_data_source(&engine, &source, MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT,
                                           nullptr, &sound) != MA_SUCCESS) {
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
        return filter.attach(sound);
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

    ma_sound_group music{};
    ma_sound_group announcer{};
    bool groups_ready = false;
    MusicDuck duck;
    std::uint64_t next_id = 1;
    std::unordered_map<std::uint64_t, Track> tracks;

    bool open_groups() {
        if (ma_sound_group_init(&engine, 0, nullptr, &music) != MA_SUCCESS)
            return false;
        if (ma_sound_group_init(&engine, 0, nullptr, &announcer) != MA_SUCCESS) {
            ma_sound_group_uninit(&music);
            return false;
        }
        groups_ready = true;
        return true;
    }

    // Only the target crosses threads. The mixer owns all filter history and
    // the stable Impl address survives moves of the AudioEngine handle.
    std::atomic<float> muffle{0.0f};
    std::array<float, MA_MAX_CHANNELS> low{};
    MixLimiter limiter;

    static void filter(void* context, float* output, ma_uint64 frames) {
        auto& audio = *static_cast<Impl*>(context);
        const float amount = audio.muffle.load(std::memory_order_relaxed);
        const auto channels = ma_engine_get_channels(&audio.engine);
        const std::span<float> samples{output, static_cast<std::size_t>(frames) * channels};
        if (amount > 0.0f) {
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
        audio.limiter.process(samples, channels, ma_engine_get_sample_rate(&audio.engine));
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
    std::vector<std::unique_ptr<OneShot>> playing;
    std::vector<PlayingSound> audible;
    std::unordered_map<std::uint8_t, VoiceStream> voices;

    ~Impl() {
        tracks.clear();
        if (groups_ready) {
            ma_sound_group_uninit(&announcer);
            ma_sound_group_uninit(&music);
        }
        voices.clear();
        // Instances must die before their templates, templates before engine.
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
    if (!audio.impl_->open_groups())
        log::warn("Audio: music and announcer groups unavailable");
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

void AudioEngine::play(const std::filesystem::path& path, float volume, float pitch, bool muffled) {
    start(path, volume, pitch, nullptr, SoundKind::Other, 0.0f, muffled);
}

void AudioEngine::play_at(const std::filesystem::path& path, const glm::vec3& position,
                          float volume, float pitch, SoundKind kind, float hearing_range,
                          bool muffled) {
    start(path, volume, pitch, &position, kind, hearing_range, muffled);
}

bool AudioEngine::ready() const {
    return impl_->groups_ready && playback_running(impl_->engine);
}

void AudioEngine::set_music_volume(float volume) {
    if (impl_->groups_ready)
        ma_sound_group_set_volume(&impl_->music, std::clamp(volume, 0.0f, 1.0f));
}

void AudioEngine::set_announcer_volume(float volume) {
    if (impl_->groups_ready)
        ma_sound_group_set_volume(&impl_->announcer, std::clamp(volume, 0.0f, 1.0f));
}

SoundHandle AudioEngine::play_music(const std::filesystem::path& path, bool loop,
                                    float fade_in_seconds) {
    return start_track(path, true, loop, fade_in_seconds);
}

SoundHandle AudioEngine::announce(const std::filesystem::path& path) {
    return start_track(path, false, false, 0.0f);
}

SoundHandle AudioEngine::start_track(const std::filesystem::path& path, bool music, bool loop,
                                     float fade_in_seconds) {
    if (!ready())
        return {};
    // Set looping before the decoder fills the first two stream pages,
    // including for short tracks that fit entirely inside that window.
    auto config = ma_sound_config_init_2(&impl_->engine);
#if defined(_WIN32)
    config.pFilePathW = path.c_str();
#else
    config.pFilePath = path.c_str();
#endif
    config.flags =
        MA_SOUND_FLAG_NO_SPATIALIZATION | (music ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE);
    config.isLooping = loop ? MA_TRUE : MA_FALSE;
    config.pInitialAttachment = music ? &impl_->music : &impl_->announcer;

    const SoundHandle handle{impl_->next_id++};
    auto& track = impl_->tracks[handle.id];
    if (ma_sound_init_ex(&impl_->engine, &config, &track.sound) != MA_SUCCESS) {
        log::warn("Audio: failed to load track '{}'", path.string());
        impl_->tracks.erase(handle.id);
        return {};
    }
    track.initialized = true;
    track.music = music;
    if (!music) {
        std::erase_if(impl_->tracks, [&](const auto& entry) {
            return !entry.second.music && entry.first != handle.id;
        });
    }
    if (const auto fade = fade_milliseconds(fade_in_seconds))
        ma_sound_set_fade_in_milliseconds(&track.sound, 0.0f, 1.0f, fade);
    if (ma_sound_start(&track.sound) != MA_SUCCESS) {
        impl_->tracks.erase(handle.id);
        return {};
    }
    return handle;
}

bool AudioEngine::playing(SoundHandle handle) const {
    const auto it = impl_->tracks.find(handle.id);
    return it != impl_->tracks.end() && it->second.active();
}

void AudioEngine::stop(SoundHandle handle, float fade_out_seconds) {
    const auto it = impl_->tracks.find(handle.id);
    if (it == impl_->tracks.end())
        return;
    if (const auto fade = fade_milliseconds(fade_out_seconds))
        ma_sound_stop_with_fade_in_milliseconds(&it->second.sound, fade);
    else
        impl_->tracks.erase(it);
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
    voice.filter.position = position;
    voice.filter.volume = std::clamp(volume, 0.0f, 1.0f);
    voice.enqueue(pcm);
}

void AudioEngine::stop_voice(std::uint8_t id) {
    impl_->voices.erase(id);
}

void AudioEngine::start(const std::filesystem::path& path, float volume, float pitch,
                        const glm::vec3* position, SoundKind kind, float hearing_range,
                        bool muffled) {
    if (!impl_->engine_ready || volume <= 0.0f) {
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

    ma_uint32 flags = 0;
    if (!position)
        flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
    if (position || muffled)
        flags |= MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT;
    auto instance = std::make_unique<OneShot>();
    auto& sound = instance->sound;
    if (ma_sound_init_copy(&impl_->engine, source, flags, nullptr, &sound) != MA_SUCCESS) {
        log::warn("Audio: failed to instance '{}'", key);
        return;
    }
    instance->ready = true;
    // A pitch of zero would stall the resampler indefinitely.
    if (pitch > 0.0f && pitch != 1.0f) {
        ma_sound_set_pitch(&sound, pitch);
    }
    // Filter this copy only. A suppressed local shot stays centred and
    // does not dull voice chat, the next shot or any other active sound.
    if (position || muffled) {
        auto& filter = instance->filter.emplace();
        if (!filter.attach(sound)) {
            log::warn("Audio: failed to connect occlusion filter for '{}'", key);
            return;
        }
        if (muffled) {
            volume *= 0.42f;
            filter.max_cutoff = 1650.0f;
            filter.cutoff.store(filter.max_cutoff, std::memory_order_relaxed);
        }
    }
    if (position) {
        auto& filter = *instance->filter;
        instance->positioned = true;
        filter.position = *position;
        filter.volume = volume;
        instance->kind = kind;
        instance->hearing_range = hearing_range;
        if (log::should_log(log::Level::Trace))
            instance->trace_path = key;
        ma_sound_set_position(&sound, position->x, position->y, position->z);
        ma_sound_set_attenuation_model(&sound, ma_attenuation_model_inverse);
        ma_sound_set_min_distance(&sound, kMinDistanceMeters);
        ma_sound_set_max_distance(&sound, kMaxDistanceMeters);
        ma_sound_set_rolloff(&sound, kRolloff);
    } else {
        ma_sound_set_volume(&sound, volume);
        ma_sound_start(&sound);
    }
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

void AudioEngine::update(const PhysicsWorld& world, float dt) {
    impl_->audible.clear();
    if (!playback_running(impl_->engine)) {
        impl_->playing.clear();
        impl_->voices.clear();
        impl_->tracks.clear();
        return;
    }
    const auto listener = impl_->listener_position;
    for (auto& [id, voice] : impl_->voices)
        voice.filter.update(voice.sound, world, listener, dt);

    if (impl_->groups_ready) {
        std::erase_if(impl_->tracks, [](const auto& entry) { return !entry.second.active(); });
        const bool announced = ma_sound_group_get_volume(&impl_->announcer) > 0.0f &&
                               std::ranges::any_of(impl_->tracks, [](const auto& entry) {
                                   return !entry.second.music;
                               });
        const bool chat = std::ranges::any_of(
            impl_->voices, [](const auto& entry) { return entry.second.filter.volume > 0.0f; });
        if (const auto fade = impl_->duck.update(announced, chat, dt))
            ma_sound_group_set_fade_in_milliseconds(&impl_->music, -1.0f, fade->target,
                                                    fade->milliseconds);
    }

    // Rank against this frame's ears before starting any positioned
    // samples. Expired voices and those outside their own hearing range
    // cannot displace a new call. Other effects and speech are independent.
    NearestSounds<const OneShot*> horde;
    for (const auto& instance : impl_->playing)
        if (instance->kind == SoundKind::Zombie && !ma_sound_at_end(&instance->sound))
            horde.consider(instance.get(), instance->filter->position - listener,
                           instance->hearing_range);

    const float master = ma_engine_get_volume(&impl_->engine) *
                         (1.0f - 0.8f * impl_->muffle.load(std::memory_order_relaxed));
    std::erase_if(impl_->playing, [&](const std::unique_ptr<OneShot>& instance) {
        auto& sound = instance->sound;
        if (ma_sound_at_end(&sound) ||
            (instance->kind == SoundKind::Zombie && !horde.contains(instance.get())))
            return true;
        if (!instance->positioned)
            return false;

        auto& filter = *instance->filter;
        const auto position = filter.position;
        const float distance = glm::distance(listener, position);
        if (distance > instance->hearing_range)
            return true;
        const bool first = !filter.occlusion.sampled;
        filter.update(sound, world, listener, dt);
        if (!ma_sound_is_playing(&sound))
            return true;
        const float falloff =
            ma_attenuation_inverse(distance, kMinDistanceMeters, kMaxDistanceMeters, kRolloff);
        const float gain = master * ma_sound_get_volume(&sound) * falloff;
        if (gain > 0.0f)
            impl_->audible.push_back({position, gain, instance->kind, instance->hearing_range});
        if (first && !instance->trace_path.empty()) {
            const auto forward = impl_->listener_forward;
            const auto local = listener_space(listener, forward, impl_->listener_up, position);
            log::trace(
                "Audio 3D '{}' emitter ({:.2f}, {:.2f}, {:.2f}) listener ({:.2f}, {:.2f}, {:.2f}) "
                "forward ({:.2f}, {:.2f}, {:.2f}) -> local ({:.2f}, {:.2f}, {:.2f}) {} {} {:.2f} m "
                "{} gain {:.3f} cutoff {:.0f} Hz",
                instance->trace_path, position.x, position.y, position.z, listener.x, listener.y,
                listener.z, forward.x, forward.y, forward.z, local.x, local.y, local.z,
                local.x >= 0.0f ? "right" : "left", local.z <= 0.0f ? "front" : "behind", distance,
                filter.occlusion.blocked ? "blocked" : "open", gain,
                filter.cutoff.load(std::memory_order_relaxed));
        }
        return false;
    });
}

std::span<const PlayingSound> AudioEngine::playing_sounds() const {
    return impl_->audible;
}

}  // namespace eng
