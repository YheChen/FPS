#include "engine/audio/microphone.h"

#include <SDL3/SDL.h>

#include "engine/core/log.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// SDL 3.2.16's JS recording callback calls this runtime helper by name.
EM_JS_DEPS(microphone, "$setValue");

// The SDL browser backend opens asynchronously, queues silence while waiting
// and removes tracks without stopping them on close. Guard just the request
// made during SDL_OpenAudioDeviceStream. Restore the browser API synchronously
// and stop any late grant before SDL can attach it to an already closed device.
// clang-format off
EM_JS(int, fps_prepare_mic, (), {
    const devices = navigator.mediaDevices;
    if (!devices || !devices.getUserMedia || document.hidden) return 0;
    const original = devices.getUserMedia;
    const own = Object.getOwnPropertyDescriptor(devices, 'getUserMedia');
    const mic = { cancelled: false, stream: null };
    mic.restore = () => {
        if (own) Object.defineProperty(devices, 'getUserMedia', own);
        else delete devices.getUserMedia;
    };
    mic.stop = () => {
        mic.cancelled = true;
        if (mic.stream) {
            mic.stream.getTracks().forEach(track => track.stop());
            mic.stream = null;
        }
    };
    try {
        Object.defineProperty(devices, 'getUserMedia', {
            configurable: true,
            value: async (constraints) => {
                try {
                    mic.stream = await original.call(devices, constraints);
                    if (mic.cancelled || document.hidden)
                        throw new Error('Push to talk released');
                    const context = Module.SDL3.audioContext;
                    if (context.state === 'suspended') context.resume().catch(mic.stop);
                    return mic.stream;
                } catch (error) {
                    mic.stop();
                    throw error;
                }
            }
        });
    } catch { return 0; }
    Module.__fpsMic = mic;
    // A hidden tab may not receive another animation frame for a long time.
    window.addEventListener('blur', mic.stop);
    window.addEventListener('pagehide', mic.stop);
    document.addEventListener('visibilitychange', mic.stop);
    return 1;
});

EM_JS(int, fps_mic_status, (), {
    const mic = Module.__fpsMic;
    if (mic.cancelled || document.hidden) return -1;
    if (!mic.stream) return 0;
    return mic.stream.active && Module.SDL3.audio_recording.stream ? 1 : -1;
});

EM_JS(void, fps_close_mic, (), {
    const mic = Module.__fpsMic;
    window.removeEventListener('blur', mic.stop);
    window.removeEventListener('pagehide', mic.stop);
    document.removeEventListener('visibilitychange', mic.stop);
    mic.stop();
    delete Module.__fpsMic;
});
// clang-format on
#endif

namespace eng {

Microphone::~Microphone() {
    close();
    if (initialized_)
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void Microphone::close() {
    if (!stream_)
        return;
#if defined(__EMSCRIPTEN__)
    fps_close_mic();
#endif
    SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    ready_ = false;
}

void Microphone::set_active(bool held) {
    const bool pressed = held && !held_;
    held_ = held;
    if (!held || !SDL_GetKeyboardFocus()) {
        close();
        return;
    }
    // Only try once per press, including when permission is denied.
    if (pressed) {
        if (!initialized_) {
            initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
            if (!initialized_) {
                log::warn("Microphone unavailable: {}", SDL_GetError());
                return;
            }
        }
#if defined(__EMSCRIPTEN__)
        if (!fps_prepare_mic())
            return;
#endif
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, 48000};
        stream_ =
            SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, nullptr, nullptr);
#if defined(__EMSCRIPTEN__)
        EM_ASM({ Module.__fpsMic.restore(); });
        if (!stream_)
            fps_close_mic();
#endif
        if (!stream_) {
            log::warn("Microphone open failed: {}", SDL_GetError());
            return;
        }
    }
    if (!stream_)
        return;
#if defined(__EMSCRIPTEN__)
    const int status = fps_mic_status();
    if (status < 0)
        close();
    if (status <= 0)
        return;
#endif
    if (!ready_) {
        ready_ = SDL_ResumeAudioStreamDevice(stream_);
        if (!ready_) {
            log::warn("Microphone start failed: {}", SDL_GetError());
            close();
        }
    }
}

bool Microphone::read(std::span<std::int16_t, 960> pcm) {
    if (!ready_)
        return false;
    const auto bytes = static_cast<int>(pcm.size_bytes());
    const int available = SDL_GetAudioStreamAvailable(stream_);
    // After a stalled frame drop stale speech instead of flooding the relay.
    if (available > 8 * bytes) {
        SDL_ClearAudioStream(stream_);
        return false;
    }
    return available >= bytes && SDL_GetAudioStreamData(stream_, pcm.data(), bytes) == bytes;
}

}  // namespace eng
