#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "engine/audio/microphone.h"
#include "engine/core/time.h"
#include "game/client/voice_codec.h"
#include "game/client/voice_jitter.h"
#include "game/shared/protocol.h"

namespace eng {
class AudioEngine;
struct Camera;
class PhysicsWorld;
}  // namespace eng

namespace game {
class NetClient;

// One owner per connection. No audio goes into input history or replays.
class VoiceChat {
public:
    ~VoiceChat();
    void receive(VoiceFrameMsg frame);
    void forget(std::uint8_t id);
    void set_muted(std::uint8_t id, bool value);
    bool muted(std::uint8_t id) const;
    bool talking(std::uint8_t id) const;

    // The mixer, if available, outlives the connection.
    void update(NetClient& net, eng::AudioEngine* mixer, glm::vec3 listener, bool pressed,
                bool held, float volume);
    void draw(const NetClient& net, const eng::Camera& camera, const eng::PhysicsWorld& world,
              double render_tick, std::uint8_t watching) const;

private:
    struct Speaker {
        VoiceJitter jitter;
        std::optional<VoiceDecoder> decoder;
        double active_until = 0.0;
        bool muted = false;
    };
    std::array<Speaker, kMaxPlayers> speakers_;
    eng::Clock clock_;
    eng::Microphone mic_;
    eng::AudioEngine* mixer_ = nullptr;
    std::optional<VoiceEncoder> encoder_;
    std::uint16_t sequence_ = 0;
    bool transmitting_ = false;
};
}  // namespace game
