#pragma once

#include <cstdint>
#include <span>

struct SDL_AudioStream;

namespace eng {

// Push-to-talk recording. The owner supplies the hold state every frame,
// then drains complete 20 ms, 48 kHz mono blocks. No device opens on startup.
class Microphone {
public:
    Microphone() = default;
    ~Microphone();
    Microphone(const Microphone&) = delete;
    Microphone& operator=(const Microphone&) = delete;

    void set_active(bool held);
    bool ready() const { return ready_; }
    bool read(std::span<std::int16_t, 960> pcm);

private:
    void close();
    SDL_AudioStream* stream_ = nullptr;
    bool initialized_ = false;
    bool held_ = false;
    bool ready_ = false;
};

}  // namespace eng
